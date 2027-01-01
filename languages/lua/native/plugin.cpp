#include <godotbridge/godotbridge.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>

#include <lua.hpp>
#include <lauxlib.h>

#include "runtime_bytes.h"
#include "debugger.h"
#include "source_scan.h"
#include "value.h"

namespace {

constexpr char kLanguage[] = "lua";
constexpr char kExportsField[] = "_gbExports";

struct LuaModule {
    GB_ModuleHandle handle = 0;
    std::string type_key;
    std::string source_path;
    int class_ref = LUA_NOREF;
    int instance_count = 0;
    bool released = false;
};

/* 插件私有对象，只由本适配器解引用。 */
struct LuaObject {
    LuaModule *module = nullptr;
    int instance_ref = LUA_NOREF;
};

struct LuaPlugin {
    lua_State *L = nullptr;
    GB_HostApi host{};
    int runtime_ref = LUA_NOREF;
    int new_instance_ref = LUA_NOREF;
    int find_method_ref = LUA_NOREF;
    int find_export_ref = LUA_NOREF;
    int set_value_ref = LUA_NOREF;
    int active_instance = LUA_NOREF;
    uint64_t managed_callbacks = 0;
    std::unordered_map<GB_ModuleHandle, LuaModule *> modules;
    GB_ModuleHandle next_module = 1;
    /* 当前持有的注册表引用数，用于核对释放是否配对。 */
    uint32_t registry_refs = 0;
    uint32_t instance_count = 0;
};

struct Location {
    std::string type_name;
    std::string source;
    std::string method;
};

GB_Str to_str(std::string_view text)
{
    return GB_Str{text.empty() ? "" : text.data(), static_cast<uint64_t>(text.size())};
}

std::string to_string(GB_Str text)
{
    if (text.data == nullptr) {
        return std::string();
    }
    return std::string(text.data, static_cast<size_t>(text.len));
}

void push_name(lua_State *L, GB_Str name)
{
    lua_pushlstring(L, name.data == nullptr ? "" : name.data, static_cast<size_t>(name.len));
}

/* 注册表引用只能经由这两个入口增减，便于核对释放是否配对。 */
int ref_keep(lua_State *L, LuaPlugin *plugin)
{
    ++plugin->registry_refs;
    return luaL_ref(L, LUA_REGISTRYINDEX);
}

void ref_drop(lua_State *L, LuaPlugin *plugin, int ref)
{
    if (ref == LUA_NOREF) {
        return;
    }
    --plugin->registry_refs;
    luaL_unref(L, LUA_REGISTRYINDEX, ref);
}

/* 取出栈顶的错误对象，返回附带调用栈的文本。 */
std::string describe_error(lua_State *L)
{
    std::string message;
    const int type = lua_type(L, -1);
    if (type == LUA_TSTRING || type == LUA_TNUMBER) {
        size_t len = 0;
        const char *data = lua_tolstring(L, -1, &len);
        message.assign(data, len);
    } else if (luaL_callmeta(L, -1, "__tostring")) {
        size_t len = 0;
        const char *data = lua_tolstring(L, -1, &len);
        message.assign(data, len);
    } else {
        message = std::string("error object of type ") + luaL_typename(L, -1);
    }
    lua_pop(L, 1);

    luaL_traceback(L, L, message.c_str(), 1);
    size_t len = 0;
    const char *data = lua_tolstring(L, -1, &len);
    std::string result(data, len);
    lua_pop(L, 1);
    return result;
}

/* 取出栈顶的错误消息，不带调用栈。 */
std::string take_message(lua_State *L)
{
    size_t len = 0;
    const char *data = lua_tolstring(L, -1, &len);
    std::string message = data == nullptr ? std::string("error object of type ") + luaL_typename(L, -1)
                                          : std::string(data, len);
    lua_pop(L, 1);
    return message;
}

/* 错误消息形如 "<source_path>:<line>: ..."。路径本身可能含冒号，所以先去掉路径前缀再解析。 */
int locate_line(std::string_view message, std::string_view source_path)
{
    if (source_path.empty() || message.size() <= source_path.size()) {
        return 0;
    }
    if (message.substr(0, source_path.size()) != source_path || message[source_path.size()] != ':') {
        return 0;
    }
    int line = 0;
    for (size_t i = source_path.size() + 1; i < message.size() && message[i] >= '0' && message[i] <= '9'; ++i) {
        line = line * 10 + (message[i] - '0');
    }
    return line;
}

void report(LuaPlugin *plugin, const Location &location, std::string_view message, int line)
{
    if (plugin->host.report_error == nullptr) {
        return;
    }
    GB_Diagnostic diagnostic{};
    diagnostic.language = to_str(kLanguage);
    diagnostic.type_name = to_str(location.type_name);
    diagnostic.source = to_str(location.source);
    diagnostic.method = to_str(location.method);
    diagnostic.line = line;
    diagnostic.column = 0;
    diagnostic.message = to_str(message);
    plugin->host.report_error(plugin->host.host_context, &diagnostic);
}

/* 从栈顶的运行时表中取出一个函数并保存为注册表引用。 */
GB_Status keep_runtime_function(lua_State *L, LuaPlugin *plugin, const char *name, int *out_ref)
{
    lua_getfield(L, -1, name);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return GB_ERROR_GENERIC;
    }
    *out_ref = ref_keep(L, plugin);
    return GB_OK;
}

// Return a tag and a value. Lua binds method closures without storing native object pointers.
int access_engine(lua_State *L)
{
    auto *plugin = static_cast<LuaPlugin *>(lua_touserdata(L, lua_upvalueindex(1)));
    GB_EngineRequest request{};
    request.op = static_cast<GB_EngineOp>(luaL_checkinteger(L, 1));
    GB_Value builtin{};
    size_t length = 0;
    if (lua_type(L, 2) == LUA_TSTRING) {
        request.singleton.data = lua_tolstring(L, 2, &length);
        request.singleton.len = length;
    } else if (lua_isinteger(L, 2)) {
        request.instance = static_cast<GB_InstanceHandle>(lua_tointeger(L, 2));
    } else if (lua_isuserdata(L, 2)) {
        if (gb::lua::read_value(L, 2, builtin) != GB_OK) return luaL_error(L, "invalid Variant");
        request.builtin = &builtin;
    }
    request.name.data = luaL_checklstring(L, 3, &length);
    request.name.len = length;
    GB_Value args[64]{};
    request.argc = static_cast<uint32_t>(lua_gettop(L) - 3);
    if (request.argc > 64) return luaL_error(L, "too many engine arguments");
    const std::string_view name(request.name.data, request.name.len);
    if (request.op == GB_ENGINE_CALL && (name == "connect" || name == "disconnect" || name == "is_connected")) {
        // Signal.connect(fn) and Object.connect(signal_name, fn) share the same per-instance wrapper.
        const int index = lua_isfunction(L, 4) ? 4 : 5;
        if (lua_isfunction(L, index)) {
            if (plugin->active_instance == LUA_NOREF) return luaL_error(L, "callback requires a live script instance");
            lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
            lua_getfield(L, -1, "callable");
            lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->active_instance);
            lua_pushvalue(L, index);
            lua_call(L, 2, 1);
            lua_replace(L, index);
            lua_pop(L, 1);
        }
    }
    for (uint32_t i = 0; i < request.argc; ++i) {
        if (gb::lua::read_value(L, static_cast<int>(i) + 4, args[i]) != GB_OK)
            return luaL_error(L, "unsupported argument for %s", request.name.data);
    }
    request.args = args;
    GB_Value value{};
    if (!plugin->host.engine_access) return 0;
    const auto status = plugin->host.engine_access(plugin->host.host_context, &request, &value);
    if (request.op == GB_ENGINE_CALLBACK) {
        if (status == GB_ERROR_NOT_FOUND || status == GB_ERROR_INVALID_ARGUMENT) return 0; // older Core
        if (status == GB_OK) ++plugin->managed_callbacks;
    }
    if (status == GB_ERROR_NOT_FOUND && (request.op == GB_ENGINE_GET || request.op == GB_ENGINE_GLOBAL ||
        request.op == GB_ENGINE_INDEX)) return 0;
    if (status != GB_OK) return luaL_error(L, "Godot API %s failed (status %d)", request.name.data, int(status));
    if (value.type == GB_TYPE_CLASS || value.type == GB_TYPE_UTILITY || value.type == GB_TYPE_ENUM) {
        lua_pushstring(L, value.type == GB_TYPE_CLASS ? "class" : value.type == GB_TYPE_ENUM ? "enum" : "utility");
        return 1;
    }
    if (value.type == GB_TYPE_METHOD) {
        lua_pushliteral(L, "method");
        return 1;
    }
    lua_pushliteral(L, "value");
    if (gb::lua::push_value(L, value) != GB_OK) return luaL_error(L, "unsupported engine result");
    return 2;
}

// Drain on the VM thread, never synchronously from a Godot Callable destructor.
// One-shot signals and external Callable copies can expire outside of Lua GC.
void collect_callbacks(LuaPlugin *plugin, lua_State *L)
{
    if (!plugin->managed_callbacks) return;
    GB_EngineRequest poll{};
    poll.op = GB_ENGINE_POLL_CALLBACK;
    poll.name = {"", 0};
    GB_Value cookie{};
    while (plugin->managed_callbacks && plugin->host.engine_access(plugin->host.host_context, &poll, &cookie) == GB_OK &&
           cookie.type == GB_TYPE_INT) {
        --plugin->managed_callbacks;
        lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
        lua_getfield(L, -1, "release_callback");
        lua_pushinteger(L, cookie.data.int_value);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
        lua_pop(L, 1);
    }
}

void tick(void *context)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin) collect_callbacks(plugin, plugin->L);
}

int release_variant(lua_State *L)
{
    auto *plugin = static_cast<LuaPlugin *>(lua_touserdata(L, lua_upvalueindex(1)));
    auto *slot = static_cast<uint64_t *>(luaL_testudata(L, 1, "gb.Variant"));
    if (slot && *slot && plugin->host.engine_access) {
        GB_Value value{}, unused{};
        value.type = GB_TYPE_VARIANT;
        value.data.handle = *slot;
        *slot = 0;
        GB_EngineRequest r{};
        r.op = GB_ENGINE_RELEASE;
        r.builtin = &value;
        r.name = {"", 0};
        plugin->host.engine_access(plugin->host.host_context, &r, &unused);
        collect_callbacks(plugin, L);
    }
    return 0;
}

GB_Status initialize(const GB_HostApi *host, void **out_context)
{
    if (host == nullptr || out_context == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    const auto host_end = static_cast<uint32_t>(offsetof(GB_HostApi, report_error) + sizeof(host->report_error));
    if (host->abi_major != GB_ABI_MAJOR || host->struct_size < host_end || host->report_error == nullptr) {
        return GB_ERROR_ABI_INCOMPATIBLE;
    }

    auto *plugin = new LuaPlugin();
    std::memcpy(&plugin->host, host, host_end);
    if (host->abi_minor >= 4 && host->struct_size >= offsetof(GB_HostApi, engine_access) + sizeof(host->engine_access))
        plugin->host.engine_access = host->engine_access;
    plugin->L = luaL_newstate();
    if (plugin->L == nullptr) {
        delete plugin;
        return GB_ERROR_GENERIC;
    }
    lua_State *L = plugin->L;

    /* require 由运行时通过 Godot FileAccess 提供。 */
    const luaL_Reg libraries[] = {
        {"_G", luaopen_base},         {"coroutine", luaopen_coroutine}, {"string", luaopen_string},
        {"table", luaopen_table},     {"math", luaopen_math},           {"utf8", luaopen_utf8},
    };
    for (const auto &library : libraries) {
        luaL_requiref(L, library.name, library.func, 1);
        lua_pop(L, 1);
    }

    GB_Status status = GB_ERROR_GENERIC;
    const int compiled = luaL_loadbufferx(L, reinterpret_cast<const char *>(gb_lua_runtime_bytes()),
        gb_lua_runtime_size(), "@gb_runtime.lua", "t");
    if (compiled == LUA_OK) {
        lua_pushlightuserdata(L, plugin);
        lua_pushcclosure(L, access_engine, 1);
        luaL_newmetatable(L, "gb.Variant");
        lua_pushlightuserdata(L, plugin);
        lua_pushcclosure(L, release_variant, 1);
        lua_setfield(L, -2, "__gc");
    }
    if (compiled == LUA_OK && lua_pcall(L, 2, 1, 0) == LUA_OK && lua_istable(L, -1)) {
        plugin->runtime_ref = ref_keep(L, plugin);
        lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
        status = keep_runtime_function(L, plugin, "new_instance", &plugin->new_instance_ref);
        lua_pop(L, 1);
        lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
        status = status == GB_OK ? keep_runtime_function(L, plugin, "find_method", &plugin->find_method_ref) : status;
        lua_pop(L, 1);
        lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
        status = status == GB_OK ? keep_runtime_function(L, plugin, "find_export", &plugin->find_export_ref) : status;
        lua_pop(L, 1);
        lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
        status = status == GB_OK ? keep_runtime_function(L, plugin, "set_value", &plugin->set_value_ref) : status;
        lua_pop(L, 1);
    }
    if (status != GB_OK) {
        if (plugin->runtime_ref != LUA_NOREF) {
            ref_drop(L, plugin, plugin->runtime_ref);
        }
        for (const int ref : {plugin->new_instance_ref, plugin->find_method_ref, plugin->find_export_ref,
                              plugin->set_value_ref}) {
            ref_drop(L, plugin, ref);
        }
        lua_close(L);
        delete plugin;
        return status;
    }

    gb::lua::install_debugger(L);
    *out_context = plugin;
    return GB_OK;
}

void free_module(LuaPlugin *plugin, LuaModule *module)
{
    ref_drop(plugin->L, plugin, module->class_ref);
    delete module;
}

void shutdown(void *context)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr) {
        return;
    }
    plugin->managed_callbacks = 0;
    for (auto &entry : plugin->modules) {
        free_module(plugin, entry.second);
    }
    plugin->modules.clear();
    for (const int ref : {plugin->runtime_ref, plugin->new_instance_ref, plugin->find_method_ref, plugin->find_export_ref,
                          plugin->set_value_ref}) {
        ref_drop(plugin->L, plugin, ref);
    }
    lua_close(plugin->L);
    delete plugin;
}

LuaModule *find_module(LuaPlugin *plugin, GB_ModuleHandle handle)
{
    const auto it = plugin->modules.find(handle);
    return it == plugin->modules.end() ? nullptr : it->second;
}

/* 把模块源码编译到栈顶，并绑定带有 class、export、基础库与引擎入口的独立环境。失败时栈顶是错误对象。 */
int compile_module(LuaPlugin *plugin, const GB_ModuleDesc *desc, const std::string &chunk_name)
{
    lua_State *L = plugin->L;
    const std::string source = to_string(desc->source);
    const int status = luaL_loadbufferx(L, source.data(), source.size(), chunk_name.c_str(), "t");
    if (status != LUA_OK) {
        return status;
    }

    lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->runtime_ref);
    lua_getfield(L, -1, "environment");
    lua_remove(L, -2);
    const int env_status = lua_pcall(L, 0, 1, 0);
    if (env_status != LUA_OK) return env_status;

    /* 栈：函数，环境。环境作为 chunk 的 _ENV 上值；脚本不引用全局时没有该上值，由调用方清理。 */
    lua_setupvalue(L, -2, 1);
    return LUA_OK;
}

/* 栈顶的值必须是 class() 创建的类表。 */
bool is_class_table(lua_State *L)
{
    if (!lua_istable(L, -1)) {
        return false;
    }
    lua_pushstring(L, kExportsField);
    lua_rawget(L, -2);
    const bool result = lua_istable(L, -1);
    lua_pop(L, 1);
    return result;
}

GB_Status load_module(void *context, const GB_ModuleDesc *desc, GB_ModuleHandle *out_module)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || desc == nullptr || out_module == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    lua_State *L = plugin->L;
    const int top = lua_gettop(L);
    Location location;
    location.type_name = to_string(desc->type_key);
    location.source = to_string(desc->source_path);
    const std::string chunk_name = location.source.empty() ? std::string("?") : "@" + location.source;

    if (compile_module(plugin, desc, chunk_name) != LUA_OK) {
        const std::string message = take_message(L);
        report(plugin, location, message, locate_line(message, location.source));
        lua_settop(L, top);
        return GB_ERROR_INVALID_MODULE;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const std::string message = describe_error(L);
        report(plugin, location, message, locate_line(message, location.source));
        lua_settop(L, top);
        return GB_ERROR_INVALID_MODULE;
    }
    if (!is_class_table(L)) {
        report(plugin, location, "module did not return a class created with class()", 0);
        lua_settop(L, top);
        return GB_ERROR_INVALID_MODULE;
    }

    auto *module = new LuaModule();
    module->handle = plugin->next_module++;
    module->type_key = location.type_name;
    module->source_path = location.source;
    module->class_ref = ref_keep(L, plugin);
    plugin->modules.emplace(module->handle, module);
    *out_module = module->handle;
    lua_settop(L, top);
    return GB_OK;
}

/* 仍有实例存活时拒绝释放，并标记为已释放，由最后一个实例的销毁操作完成清理。 */
GB_Status release_module(void *context, GB_ModuleHandle handle)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    LuaModule *module = find_module(plugin, handle);
    if (module == nullptr) {
        return GB_ERROR_NOT_FOUND;
    }
    if (module->instance_count != 0) {
        module->released = true;
        return GB_ERROR_INVALID_ARGUMENT;
    }
    plugin->modules.erase(handle);
    free_module(plugin, module);
    return GB_OK;
}

GB_Status create_instance(void *context, const GB_InstanceDesc *desc, void **out_object)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || desc == nullptr || out_object == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    LuaModule *module = find_module(plugin, desc->module);
    if (module == nullptr || module->released) {
        return GB_ERROR_NOT_FOUND;
    }
    lua_State *L = plugin->L;
    const int top = lua_gettop(L);

    lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->new_instance_ref);
    lua_rawgeti(L, LUA_REGISTRYINDEX, module->class_ref);
    lua_pushinteger(L, static_cast<lua_Integer>(desc->instance));
    if (lua_pcall(L, 2, 1, 0) != LUA_OK) {
        const std::string message = describe_error(L);
        report(plugin, Location{module->type_key, module->source_path, "new_instance"}, message, 0);
        lua_settop(L, top);
        return GB_ERROR_SCRIPT_EXCEPTION;
    }

    auto *object = new LuaObject();
    object->module = module;
    object->instance_ref = ref_keep(L, plugin);
    ++module->instance_count;
    ++plugin->instance_count;
    *out_object = object;
    return GB_OK;
}

void destroy_instance(void *context, void *object)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || object == nullptr) {
        return;
    }
    auto *lua_object = static_cast<LuaObject *>(object);
    LuaModule *module = lua_object->module;
    ref_drop(plugin->L, plugin, lua_object->instance_ref);
    delete lua_object;
    --plugin->instance_count;

    if (--module->instance_count == 0 && module->released) {
        plugin->modules.erase(module->handle);
        free_module(plugin, module);
    }
}

/* The editor may validate on a worker thread. Never touch the gameplay VM here. */
GB_Status scan_source(void *context, const GB_ModuleDesc *desc, GB_DeclarationVisitor visitor, void *user_data)
{
    if (context == nullptr || desc == nullptr || visitor == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    const std::string source = to_string(desc->source);
    const std::string path = to_string(desc->source_path);
    lua_State *parser = luaL_newstate();
    if (!parser) return GB_ERROR_GENERIC;
    const int status = luaL_loadbufferx(parser, source.data(), source.size(), ("@" + path).c_str(), "t");
    if (status != LUA_OK) {
        const auto message = take_message(parser);
        GB_Declaration diagnostic{};
        diagnostic.kind = GB_DECLARATION_ERROR;
        diagnostic.data.error = {to_str(message), locate_line(message, path)};
        visitor(user_data, &diagnostic);
        lua_close(parser);
        return GB_ERROR_INVALID_MODULE;
    }
    lua_close(parser);
    return gb::lua::scan_source(source.data(), source.size(), visitor, user_data);
}

/* 在栈顶压入实例所属类链上定义的方法。栈顶不是函数时返回 false 并还原栈。 */
bool push_method(lua_State *L, LuaPlugin *plugin, LuaObject *object, GB_Str name)
{
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->find_method_ref);
    lua_rawgeti(L, LUA_REGISTRYINDEX, object->instance_ref);
    push_name(L, name);
    const bool found = lua_pcall(L, 2, 1, 0) == LUA_OK && lua_isfunction(L, -1);
    if (!found) {
        lua_settop(L, top);
    }
    return found;
}

GB_Status has_method(void *context, void *object, GB_Str name)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || object == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    auto *lua_object = static_cast<LuaObject *>(object);
    const int top = lua_gettop(plugin->L);
    const bool found = push_method(plugin->L, plugin, lua_object, name);
    lua_settop(plugin->L, top);
    return found ? GB_OK : GB_ERROR_NOT_FOUND;
}

GB_Status query_stats(void *context, GB_RuntimeStats *out)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || out == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    if (out->struct_size < offsetof(GB_RuntimeStats, vm_memory_bytes) + sizeof(out->vm_memory_bytes)) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    out->active_instances = plugin->instance_count;
    out->loaded_modules = static_cast<uint32_t>(plugin->modules.size());
    out->runtime_references = plugin->registry_refs;
    out->vm_memory_bytes = static_cast<uint64_t>(lua_gc(plugin->L, LUA_GCCOUNT)) * 1024u +
                           static_cast<uint64_t>(lua_gc(plugin->L, LUA_GCCOUNTB));
    return GB_OK;
}

/* 在栈顶压入 found, default，说明类链上是否声明了该导出属性。 */
bool push_export(lua_State *L, LuaPlugin *plugin, LuaModule *module, GB_Str name)
{
    lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->find_export_ref);
    lua_rawgeti(L, LUA_REGISTRYINDEX, module->class_ref);
    push_name(L, name);
    return lua_pcall(L, 2, 2, 0) == LUA_OK;
}

// Properties and method arguments borrow their handles. Lua userdata owns a separate reference.
GB_Status push_borrowed(LuaPlugin *plugin, const GB_Value &value)
{
    GB_Value input = value;
    if (value.type == GB_TYPE_VARIANT) {
        GB_EngineRequest copy{};
        copy.op = GB_ENGINE_CLONE;
        copy.name = {"", 0};
        copy.builtin = &value;
        if (!plugin->host.engine_access ||
            plugin->host.engine_access(plugin->host.host_context, &copy, &input) != GB_OK)
            return GB_ERROR_INVALID_INSTANCE;
    }
    return gb::lua::push_value(plugin->L, input);
}

GB_Status invoke_declared(void *context, void *object, const GB_InvokeRequest *request, GB_Value *out_ret)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || object == nullptr || request == nullptr || out_ret == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    auto *lua_object = static_cast<LuaObject *>(object);
    LuaModule *module = lua_object->module;
    lua_State *L = plugin->L;
    const int top = lua_gettop(L);
    Location location{module->type_key, module->source_path, to_string(request->method)};

    /* 从实例所属的类开始查找声明层，不从其他派生类重新查找。 */
    if (!push_method(L, plugin, lua_object, request->method)) {
        return GB_ERROR_NOT_FOUND;
    }
    if (request->argc > static_cast<uint32_t>(std::numeric_limits<int>::max() - 2) ||
        !lua_checkstack(L, static_cast<int>(request->argc) + 2)) {
        lua_settop(L, top);
        return GB_ERROR_OVERFLOW;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua_object->instance_ref);
    for (uint32_t i = 0; i < request->argc; ++i) {
        const GB_Status status = push_borrowed(plugin, request->args[i]);
        if (status != GB_OK) {
            lua_settop(L, top);
            return status;
        }
    }

    // A signal may synchronously enter a different script on this same Lua state.
    const int previous = plugin->active_instance;
    plugin->active_instance = lua_object->instance_ref;
    const int call_status = lua_pcall(L, static_cast<int>(request->argc) + 1, 1, 0);
    plugin->active_instance = previous;
    if (call_status != LUA_OK) {
        const std::string message = describe_error(L);
        report(plugin, location, message, locate_line(message, location.source));
        lua_settop(L, top);
        return GB_ERROR_SCRIPT_EXCEPTION;
    }
    const GB_Status status = gb::lua::read_value(L, -1, *out_ret);
    lua_settop(L, top);
    return status;
}

GB_Status get_property(void *context, void *object, GB_Str name, GB_Value *out_value)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || object == nullptr || out_value == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    auto *lua_object = static_cast<LuaObject *>(object);
    lua_State *L = plugin->L;
    const int top = lua_gettop(L);

    /* 栈：found, default。 */
    if (!push_export(L, plugin, lua_object->module, name) || !lua_toboolean(L, -2)) {
        lua_settop(L, top);
        return GB_ERROR_NOT_FOUND;
    }
    /* 通过实例的 __index 读取，实例未写入时得到类链上的默认值。 */
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua_object->instance_ref);
    push_name(L, name);
    lua_gettable(L, -2);
    const GB_Status status = gb::lua::read_value(L, -1, *out_value);
    lua_settop(L, top);
    return status;
}

/* 整数属性拒绝小数；整数值的浮点数可以写入整数属性。 */
bool accepts_property_kind(lua_State *L, int default_index, const GB_Value &value, bool &integer_value)
{
    integer_value = false;
    switch (lua_type(L, default_index)) {
    case LUA_TNUMBER:
        if (lua_isinteger(L, default_index)) {
            if (value.type == GB_TYPE_INT) {
                integer_value = true;
                return true;
            }
            if (value.type == GB_TYPE_FLOAT) {
                const double number = value.data.float_value;
                integer_value = std::isfinite(number) && std::floor(number) == number && std::fabs(number) < 9.0e18;
                return integer_value;
            }
            return false;
        }
        return value.type == GB_TYPE_INT || value.type == GB_TYPE_FLOAT;
    case LUA_TBOOLEAN:
        return value.type == GB_TYPE_BOOL;
    case LUA_TSTRING:
        return value.type == GB_TYPE_STRING;
    case LUA_TUSERDATA:
        return value.type == GB_TYPE_VARIANT;
    case LUA_TTABLE: // Nullable Resource marker, validated by runtime.set_value.
        return value.type == GB_TYPE_VARIANT || value.type == GB_TYPE_NIL;
    default:
        return false;
    }
}

GB_Status set_property(void *context, void *object, GB_Str name, const GB_Value *value)
{
    auto *plugin = static_cast<LuaPlugin *>(context);
    if (plugin == nullptr || plugin->L == nullptr || object == nullptr || value == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    auto *lua_object = static_cast<LuaObject *>(object);
    lua_State *L = plugin->L;
    const int top = lua_gettop(L);

    /* 栈：found, default。 */
    if (!push_export(L, plugin, lua_object->module, name) || !lua_toboolean(L, -2)) {
        lua_settop(L, top);
        return GB_ERROR_NOT_FOUND;
    }
    bool integer_value = false;
    if (!accepts_property_kind(L, -1, *value, integer_value)) {
        lua_settop(L, top);
        return value->type == GB_TYPE_OBJECT ? GB_ERROR_CAPABILITY_MISSING : GB_ERROR_TYPE_MISMATCH;
    }

    /* 与脚本写入经过同一个入口，属性值只进入本实例的存储。 */
    lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->set_value_ref);
    lua_rawgeti(L, LUA_REGISTRYINDEX, lua_object->instance_ref);
    push_name(L, name);
    if (integer_value && value->type == GB_TYPE_FLOAT) {
        lua_pushinteger(L, static_cast<lua_Integer>(value->data.float_value));
    } else {
        const GB_Status status = push_borrowed(plugin, *value);
        if (status != GB_OK) {
            lua_settop(L, top);
            return status;
        }
    }
    GB_Status status = GB_OK;
    if (lua_pcall(L, 3, 0, 0) != LUA_OK) {
        report(plugin, Location{lua_object->module->type_key, lua_object->module->source_path, to_string(name)},
               describe_error(L), 0);
        status = GB_ERROR_SCRIPT_EXCEPTION;
    }
    lua_settop(L, top);
    return status;
}

} // namespace

extern "C" GB_PLUGIN_EXPORT GB_Status gb_plugin_init(const GB_HostApi *host, GB_PluginApi *out_plugin)
{
    if (host == nullptr || out_plugin == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    const auto host_end = static_cast<uint32_t>(offsetof(GB_HostApi, report_error) + sizeof(host->report_error));
    if (host->abi_major != GB_ABI_MAJOR || host->struct_size < host_end || host->report_error == nullptr) {
        return GB_ERROR_ABI_INCOMPATIBLE;
    }
    /* 基础能力到 set_property 为止；之后的可选函数按调用方容量写出。 */
    const uint32_t capacity = out_plugin->struct_size;
    const uint32_t required = static_cast<uint32_t>(offsetof(GB_PluginApi, set_property) + sizeof(GB_PluginApi::set_property));
    if (capacity < required) {
        return GB_ERROR_ABI_INCOMPATIBLE;
    }

    GB_PluginApi api{};
    api.abi_major = GB_ABI_MAJOR;
    api.abi_minor = GB_ABI_MINOR;
    api.struct_size = sizeof(GB_PluginApi);
    api.capabilities = GB_CAPABILITY_SIGNALS;
    api.initialize = initialize;
    api.shutdown = shutdown;
    api.load_module = load_module;
    api.release_module = release_module;
    api.create_instance = create_instance;
    api.destroy_instance = destroy_instance;
    api.invoke_declared = invoke_declared;
    api.get_property = get_property;
    api.set_property = set_property;
    api.tick = tick;
    api.scan_source = scan_source;
    api.has_method = has_method;
    api.query_stats = query_stats;

    const uint32_t written = capacity < sizeof(api) ? capacity : static_cast<uint32_t>(sizeof(api));
    api.struct_size = written;
    std::memcpy(out_plugin, &api, written);
    return GB_OK;
}

#include "godotbridge/core/runtime.hpp"

#include <godot_cpp/classes/engine.hpp>

#include "godotbridge/core/script_classes.hpp"
#include "godotbridge/core/script_instance.hpp"
#include "godotbridge/core/text_file.hpp"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/print_string.hpp>

#include <cmath>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gb::core {

namespace {

const char *kPluginRootSetting = "godotbridge/plugin_root";
const char *kDefaultPluginRoot = "res://addons/godot_bridge";
const char *kDefaultEntry = "gb_plugin_init";

/* JSON 解析器可能把整数保存为浮点数；只接受没有小数部分的数值。 */
bool json_integer(const godot::Variant &value, int64_t &out)
{
    if (value.get_type() == godot::Variant::INT) {
        out = static_cast<int64_t>(value);
        return true;
    }
    if (value.get_type() == godot::Variant::FLOAT) {
        const double number = static_cast<double>(value);
        if (number == std::floor(number) && number >= -9.0e18 && number <= 9.0e18) {
            out = static_cast<int64_t>(number);
            return true;
        }
    }
    return false;
}

/* 可选字段：插件写出的结构大小覆盖到该字段且指针非空时才可调用。 */
template <typename T>
bool field_present(const GB_PluginApi &api, const T &field)
{
    const auto offset = reinterpret_cast<const char *>(&field) - reinterpret_cast<const char *>(&api);
    return offset >= 0 && static_cast<size_t>(offset) + sizeof(T) <= api.struct_size && field != nullptr;
}

godot::String operating_system_key()
{
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "";
#endif
}

godot::String architecture_key()
{
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__arm64__)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#else
    return "";
#endif
}

godot::String platform_key()
{
    return operating_system_key() + "-" + architecture_key();
}

void *platform_load_library(const godot::String &absolute_path, godot::String &error)
{
#if defined(_WIN32)
    const godot::Char16String path = absolute_path.utf16();
    HMODULE module = LoadLibraryExW(reinterpret_cast<LPCWSTR>(path.get_data()), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        error = "LoadLibraryExW failed with system error " + godot::String::num_int64(static_cast<int64_t>(GetLastError()));
    }
    return static_cast<void *>(module);
#else
    const godot::CharString path = absolute_path.utf8();
    void *handle = dlopen(path.get_data(), RTLD_NOW);
    if (handle == nullptr) {
        error = "dlopen failed: " + godot::String(dlerror());
    }
    return handle;
#endif
}

void *platform_get_entry(void *library, const godot::CharString &name, godot::String &error)
{
#if defined(_WIN32)
    FARPROC proc = GetProcAddress(static_cast<HMODULE>(library), name.get_data());
    if (proc == nullptr) {
        error = "GetProcAddress failed with system error " + godot::String::num_int64(static_cast<int64_t>(GetLastError()));
    }
    return reinterpret_cast<void *>(proc);
#else
    dlerror();
    void *proc = dlsym(library, name.get_data());
    if (proc == nullptr) {
        error = "dlsym failed: " + godot::String(dlerror());
    }
    return proc;
#endif
}

void platform_free_library(void *library)
{
#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}

/* 必需的插件函数及其在函数表中的位置。 */
struct RequiredFunction {
    const char *name;
    size_t offset;
};

template <typename T>
RequiredFunction required(const char *name, const T GB_PluginApi::*field)
{
    GB_PluginApi probe{};
    const char *base = reinterpret_cast<const char *>(&probe);
    const char *address = reinterpret_cast<const char *>(&(probe.*field));
    return RequiredFunction{name, static_cast<size_t>(address - base)};
}

} // namespace

/* ---------------------------------------------------------------- 声明与诊断 */

const PropertyDecl *Declarations::find_property(const godot::String &name) const
{
    for (const PropertyDecl &property : properties) {
        if (property.name == name) {
            return &property;
        }
    }
    return nullptr;
}

const MethodDecl *Declarations::find_method(const godot::String &name) const
{
    for (const MethodDecl &method : methods) {
        if (method.name == name) {
            return &method;
        }
    }
    return nullptr;
}

godot::String Diagnostic::format() const
{
    godot::String location;
    if (!type_name.is_empty()) {
        location = type_name;
        if (!method.is_empty()) {
            location += "." + method;
        }
        location += " ";
    }
    godot::String where;
    if (!source.is_empty()) {
        where = " (" + source;
        if (line > 0) {
            where += ":" + godot::String::num_int64(line);
        }
        where += ")";
    }
    if (column > 0) {
        where += " column " + godot::String::num_int64(column);
    }
    return "[GodotBridge] " + language + " error in " + location + where + ": " + message;
}

godot::Dictionary Diagnostic::to_dictionary() const
{
    godot::Dictionary result;
    result["language"] = language;
    result["source"] = source;
    result["type_name"] = type_name;
    result["method"] = method;
    result["line"] = line;
    result["column"] = column;
    result["message"] = message;
    return result;
}

/* ---------------------------------------------------------------- LanguageRuntime */

LanguageRuntime::~LanguageRuntime()
{
    shutdown();
}

bool LanguageRuntime::load(const godot::String &manifest_path, godot::String &error)
{
    error = godot::String();
    manifest_path_ = manifest_path;

    godot::String text;
    godot::String read_error;
    if (!text_file::read(manifest_path, text, read_error)) {
        error = "Cannot read language plugin manifest '" + manifest_path + "': " + read_error;
        return false;
    }
    const godot::Variant parsed = godot::JSON::parse_string(text);
    if (parsed.get_type() != godot::Variant::DICTIONARY) {
        error = "Language plugin manifest '" + manifest_path + "' is not a JSON object.";
        return false;
    }
    const godot::Dictionary manifest = parsed;

    const auto invalid = [&](const godot::String &reason) {
        error = "Language plugin manifest '" + manifest_path + "' " + reason + ".";
        return false;
    };
    const auto read_string = [&](const char *key, godot::String &out) {
        if (!manifest.has(key)) {
            return invalid(godot::String("is missing '") + key + "'");
        }
        const godot::Variant value = manifest[key];
        if (value.get_type() != godot::Variant::STRING) {
            return invalid(godot::String("'") + key + "' must be a string");
        }
        out = value;
        return true;
    };

    if (!read_string("id", id_) || !read_string("display_name", display_name_) ||
        !read_string("script_type", script_type_) || !read_string("extension", extension_)) {
        return false;
    }

    /* 失败信息始终包含语言名称和清单路径。 */
    const auto fail = [&](const godot::String &reason) {
        if (library_ != nullptr) {
            platform_free_library(library_);
            library_ = nullptr;
        }
        error = "Language plugin '" + display_name_ + "' (" + id_ + ") from '" + manifest_path + "': " + reason;
        return false;
    };

    if (!manifest.has("abi") || manifest["abi"].get_type() != godot::Variant::DICTIONARY) {
        return invalid("is missing the 'abi' object");
    }
    const godot::Dictionary abi = manifest["abi"];
    int64_t major = 0;
    int64_t minor = 0;
    if (!abi.has("major") || !abi.has("minor") || !json_integer(abi["major"], major) || !json_integer(abi["minor"], minor)) {
        return invalid("'abi.major' and 'abi.minor' must be integers");
    }
    if (major != GB_ABI_MAJOR || minor > GB_ABI_MINOR) {
        return fail(godot::String("requires plugin ABI ") + godot::String::num_int64(major) + "." +
                    godot::String::num_int64(minor) + ", but Core provides " + godot::String::num_int64(GB_ABI_MAJOR) + "." +
                    godot::String::num_int64(GB_ABI_MINOR) + "; rebuild the plugin against the current SDK");
    }

    entry_ = manifest.has("entry") && manifest["entry"].get_type() == godot::Variant::STRING
        ? godot::String(manifest["entry"])
        : godot::String(kDefaultEntry);

    if (!manifest.has("libraries") || manifest["libraries"].get_type() != godot::Variant::DICTIONARY) {
        return invalid("is missing the 'libraries' object");
    }
    const godot::Dictionary libraries = manifest["libraries"];
    godot::String key = platform_key();
    if (!libraries.has(key)) {
        key = operating_system_key() + "-universal";
    }
    if (!libraries.has(key) || libraries[key].get_type() != godot::Variant::STRING) {
        return fail(godot::String("has no library for platform '") + platform_key() + "' (libraries.\"" +
                    platform_key() + "\" is missing)");
    }
    /* 库路径相对于清单所在目录。 */
    library_path_ = manifest_path.get_base_dir().path_join(godot::String(libraries[key]));

    if (!godot::FileAccess::file_exists(library_path_)) {
        return fail("library file '" + library_path_ + "' does not exist. Restore the language plugin to '" +
                    manifest_path.get_base_dir() + "' or remove its scripts.");
    }
    godot::ProjectSettings *settings = godot::ProjectSettings::get_singleton();
    const godot::String absolute = settings != nullptr ? settings->globalize_path(library_path_) : library_path_;
    godot::String platform_error;
    library_ = platform_load_library(absolute, platform_error);
    if (library_ == nullptr) {
        return fail("cannot load library '" + library_path_ + "': " + platform_error);
    }

    const godot::CharString entry_name = entry_.utf8();
    const auto entry = reinterpret_cast<GB_Status (*)(const GB_HostApi *, GB_PluginApi *)>(
        platform_get_entry(library_, entry_name, platform_error));
    if (entry == nullptr) {
        return fail("library '" + library_path_ + "' does not export the entry '" + entry_ + "' (" + platform_error + ")");
    }

    /* ABI 协商：按 Core 的容量写出，再核对版本、结构大小和必需函数。 */
    GB_PluginApi api{};
    api.struct_size = sizeof(api);
    /* host_api() 按值返回，插件在整个生命周期内都使用同一份宿主服务表。 */
    const GB_HostApi host = host_api();
    const GB_Status negotiated = entry(&host, &api);
    if (negotiated != GB_OK) {
        return fail(godot::String("ABI negotiation failed (") + status_name(negotiated) +
                    "); the plugin must be built against GodotBridge SDK ABI " + godot::String::num_int64(GB_ABI_MAJOR) +
                    "." + godot::String::num_int64(GB_ABI_MINOR));
    }
    if (api.abi_major != GB_ABI_MAJOR || api.abi_minor > GB_ABI_MINOR || api.abi_minor != minor || api.struct_size > sizeof(api) ||
        api.struct_size < offsetof(GB_PluginApi, set_property) + sizeof(api.set_property)) {
        return fail("reported ABI " + godot::String::num_int64(api.abi_major) + "." + godot::String::num_int64(api.abi_minor) +
                    " with a function table of unexpected size " + godot::String::num_int64(api.struct_size));
    }
    const RequiredFunction required_functions[] = {
        required("initialize", &GB_PluginApi::initialize),
        required("shutdown", &GB_PluginApi::shutdown),
        required("load_module", &GB_PluginApi::load_module),
        required("release_module", &GB_PluginApi::release_module),
        required("create_instance", &GB_PluginApi::create_instance),
        required("destroy_instance", &GB_PluginApi::destroy_instance),
        required("invoke_declared", &GB_PluginApi::invoke_declared),
        required("get_property", &GB_PluginApi::get_property),
        required("set_property", &GB_PluginApi::set_property),
    };
    for (const RequiredFunction &function : required_functions) {
        if (*reinterpret_cast<void **>(reinterpret_cast<char *>(&api) + function.offset) == nullptr) {
            return fail(godot::String("function table is missing '") + function.name + "'");
        }
    }

    last_diagnostic_ = Diagnostic{};
    void *context = nullptr;
    GB_Status initialized = api.initialize(&host, &context);
    if (initialized == GB_OK && context == nullptr) {
        initialized = GB_ERROR_GENERIC;
    }
    if (initialized != GB_OK) {
        godot::String detail = last_diagnostic_.message;
        if (detail.is_empty()) {
            detail = status_name(initialized);
        }
        return fail(godot::String("initialization failed (") + status_name(initialized) + "): " + detail);
    }

    api_ = api;
    context_ = context;
    loaded_ = true;
    return true;
}

void LanguageRuntime::stop()
{
    stopping_ = true;
}

void LanguageRuntime::shutdown()
{
    stop();
    if (!loaded_) {
        return;
    }

    /* 1. 拒绝新调用之后，销毁仍然存活的实例。正常退出时此时已经没有实例。 */
    std::vector<ScriptInstanceBase *> alive;
    instances.for_each_live([&alive](ScriptInstanceBase *instance) { alive.push_back(instance); });
    for (ScriptInstanceBase *instance : alive) {
        instance->invalidate();
    }

    /* 2. 释放模块。脚本资源可能仍被资源缓存持有，让它们忘记已经释放的模块。 */
    std::vector<BridgeScript *> scripts = scripts_;
    for (const auto &module : modules_) {
        if (!module->released) {
            api_.release_module(context_, module->handle);
        }
    }
    modules_.clear();
    for (BridgeScript *script : scripts) {
        script->forget_module();
    }

    /* 3. 关闭插件。 */
    if (context_ != nullptr) {
        api_.shutdown(context_);
        context_ = nullptr;
    }

    values_.clear();
    /* 4. 卸载动态库。 */
    if (library_ != nullptr) {
        platform_free_library(library_);
        library_ = nullptr;
    }
    api_ = GB_PluginApi{};
    loaded_ = false;
}

bool LanguageRuntime::can_scan() const
{
    return field_present(api_, api_.scan_source);
}

bool LanguageRuntime::can_has_method() const
{
    return field_present(api_, api_.has_method);
}

bool LanguageRuntime::can_query_stats() const
{
    return field_present(api_, api_.query_stats);
}

GB_Status LanguageRuntime::acquire_module(const godot::String &path, const godot::String &source,
    const godot::String &type_key, Module *&out_module, Diagnostic &out_error)
{
    out_module = nullptr;
    out_error = Diagnostic{};
    if (stopping_ || !loaded_) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    for (const auto &module : modules_) {
        if (!module->released && module->path == path && module->source == source) {
            ++module->references;
            out_module = module.get();
            return GB_OK;
        }
    }

    ValueArena arena;
    GB_ModuleDesc desc{};
    desc.type_key = arena.to_str(type_key);
    desc.source_path = arena.to_str(path);
    desc.source = arena.to_str(source);
    last_diagnostic_ = Diagnostic{};
    GB_ModuleHandle handle = 0;
    GB_Status status = api_.load_module(context_, &desc, &handle);
    if (status == GB_OK && handle == 0) {
        status = GB_ERROR_INVALID_MODULE;
    }
    if (status != GB_OK) {
        out_error = last_diagnostic_;
        if (out_error.source.is_empty()) {
            out_error.source = path;
        }
        if (out_error.language.is_empty()) {
            out_error.language = id_;
        }
        if (out_error.message.is_empty()) {
            out_error.message = status_name(status);
        }
        return status;
    }

    auto module = std::make_unique<Module>();
    module->handle = handle;
    module->path = path;
    module->source = source;
    module->type_key = type_key;
    module->references = 1;
    out_module = module.get();
    modules_.push_back(std::move(module));
    return GB_OK;
}

void LanguageRuntime::release_module(Module *module)
{
    if (module == nullptr || !loaded_ || module->released) {
        return;
    }
    if (module->references > 0) {
        --module->references;
    }
    if (module->references != 0) {
        return;
    }
    /* 实例都持有脚本的引用，引用归零时不会再有该模块的实例。 */
    const GB_Status status = api_.release_module(context_, module->handle);
    if (status != GB_OK) {
        ERR_PRINT("[GodotBridge] " + id_ + " plugin refused to release module '" + module->path + "': " +
                  status_name(status) + ".");
    }
    for (auto it = modules_.begin(); it != modules_.end(); ++it) {
        if (it->get() == module) {
            modules_.erase(it);
            break;
        }
    }
}

namespace {

/* 扫描访问器：把插件给出的声明复制到 Core 的存储中。 */
struct ScanCollector {
    Declarations *out = nullptr;
    bool saw_type = false;
};

int collect_declaration(void *user, const GB_Declaration *declaration)
{
    auto &collector = *static_cast<ScanCollector *>(user);
    const auto copy = [](GB_Str value) {
        return value.len ? godot::String::utf8(value.data, static_cast<int64_t>(value.len)) : godot::String();
    };
    auto &out = *collector.out;
    if (declaration->kind == GB_DECLARATION_ERROR) {
        out.error = copy(declaration->data.error.message);
        out.error_line = declaration->data.error.line;
        return 1;
    }
    if (declaration->kind == GB_DECLARATION_CLASS) {
        const auto &cls = declaration->data.script_class;
        out.type_name = copy(cls.type_name);
        if (cls.native_base.len) out.native_base = copy(cls.native_base);
        out.base_script = copy(cls.base_script);
        collector.saw_type = true;
        return 0;
    }
    if (declaration->kind == GB_DECLARATION_SIGNAL) {
        const auto &source = declaration->data.signal;
        auto &signal = out.signals.emplace_back();
        signal.name = copy(source.name);
        signal.line = source.line;
        signal.parameter_count = source.count;
        for (uint32_t i = 0; i < source.count; ++i) signal.parameters.push_back(copy(source.parameters[i]));
        return 0;
    }
    // ABI 0.4 and earlier supplied the class name only on properties and methods.
    if (declaration->kind != GB_DECLARATION_PROPERTY && declaration->kind != GB_DECLARATION_METHOD) {
        return 0;
    }
    const GB_Str &declared_type = declaration->kind == GB_DECLARATION_METHOD ? declaration->data.method.type_name
                                                                            : declaration->data.property.type_name;
    if (!collector.saw_type) {
        collector.out->type_name =
            godot::String::utf8(declared_type.data, static_cast<int64_t>(declared_type.len));
        collector.saw_type = true;
    }
    if (declaration->kind == GB_DECLARATION_PROPERTY) {
        const GB_PropertyDecl &source = declaration->data.property;
        PropertyDecl property;
        property.name = godot::String::utf8(source.name.data, static_cast<int64_t>(source.name.len));
        property.line = source.line;
        property.initial = ValueArena::to_variant(source.default_value);
        property.declared_type = ValueArena::variant_type(source.default_value);
        collector.out->properties.push_back(std::move(property));
        return 0;
    }
    if (declaration->kind == GB_DECLARATION_METHOD) {
        const GB_MethodDecl &source = declaration->data.method;
        MethodDecl method;
        method.name = godot::String::utf8(source.name.data, static_cast<int64_t>(source.name.len));
        method.parameter_count = source.parameter_count;
        method.line = source.line;
        collector.out->methods.push_back(std::move(method));
    }
    return 0;
}

} // namespace

GB_Status LanguageRuntime::scan_source(const godot::String &path, const godot::String &source, Declarations &out) const
{
    out = Declarations{};
    if (!loaded_ || stopping_ || !can_scan()) {
        return GB_ERROR_CAPABILITY_MISSING;
    }

    ScanCollector collector;
    collector.out = &out;
    ValueArena arena;
    GB_ModuleDesc desc{};
    desc.type_key = arena.to_str(script_path::file_stem(path));
    desc.source_path = arena.to_str(path);
    desc.source = arena.to_str(source);
    const GB_Status status = api_.scan_source(context_, &desc, collect_declaration, &collector);

    /* 同名属性以最后一次声明为准。 */
    for (size_t i = 0; i + 1 < out.properties.size();) {
        bool duplicate = false;
        for (size_t j = i + 1; j < out.properties.size(); ++j) {
            if (out.properties[i].name == out.properties[j].name) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            out.properties.erase(out.properties.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    return status;
}

GB_HostApi LanguageRuntime::host_api() const
{
    GB_HostApi host{};
    host.abi_major = GB_ABI_MAJOR;
    host.abi_minor = GB_ABI_MINOR;
    host.struct_size = sizeof(host);
    host.host_context = const_cast<LanguageRuntime *>(this);
    host.engine_access = &LanguageRuntime::engine_access;
    host.resolve_owner = &LanguageRuntime::resolve_owner;
    host.report_error = &LanguageRuntime::report_error;
    return host;
}

GB_OwnerHandle LanguageRuntime::resolve_owner(void *host_context, GB_InstanceHandle instance)
{
    auto *runtime = static_cast<LanguageRuntime *>(host_context);
    if (runtime == nullptr) {
        return 0;
    }
    ScriptInstanceBase *script_instance = runtime->instances.resolve(instance);
    return script_instance != nullptr && script_instance->live() ? static_cast<uint64_t>(script_instance->owner_id()) : 0;
}

void LanguageRuntime::report_error(void *host_context, const GB_Diagnostic *diagnostic)
{
    auto *runtime = static_cast<LanguageRuntime *>(host_context);
    if (runtime != nullptr && diagnostic != nullptr) {
        runtime->note_diagnostic(*diagnostic);
    }
}

void LanguageRuntime::note_diagnostic(const GB_Diagnostic &diagnostic)
{
    const auto copy = [](GB_Str text) {
        return godot::String::utf8(text.data, static_cast<int64_t>(text.len));
    };
    last_diagnostic_ = Diagnostic{};
    last_diagnostic_.language = copy(diagnostic.language);
    last_diagnostic_.source = copy(diagnostic.source);
    last_diagnostic_.type_name = copy(diagnostic.type_name);
    last_diagnostic_.method = copy(diagnostic.method);
    last_diagnostic_.message = copy(diagnostic.message);
    last_diagnostic_.line = diagnostic.line;
    last_diagnostic_.column = diagnostic.column;
    ++error_count_;
    ERR_PRINT(last_diagnostic_.format());
    PluginManager::get().note_diagnostic(id_, last_diagnostic_);
}

GB_Status LanguageRuntime::invoke(void *object, const GB_InvokeRequest &request, GB_Value &out_ret) const
{
    if (stopping_ || !loaded_) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    return api_.invoke_declared(context_, object, &request, &out_ret);
}

GB_Status LanguageRuntime::get_property(void *object, const godot::String &name, GB_Value &out) const
{
    if (stopping_ || !loaded_) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    ValueArena arena;
    return api_.get_property(context_, object, arena.to_str(name), &out);
}

GB_Status LanguageRuntime::set_property(void *object, const godot::String &name, const GB_Value &value) const
{
    if (stopping_ || !loaded_) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    ValueArena arena;
    return api_.set_property(context_, object, arena.to_str(name), &value);
}

GB_Status LanguageRuntime::has_method(void *object, const godot::String &name) const
{
    if (stopping_ || !loaded_) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    if (!can_has_method()) {
        return GB_ERROR_CAPABILITY_MISSING;
    }
    ValueArena arena;
    return api_.has_method(context_, object, arena.to_str(name));
}

void LanguageRuntime::tick()
{
    if (stopping_ || !loaded_) return;
    std::erase_if(wrapped_connections_, [&](GB_InstanceHandle handle) {
        auto *instance = static_cast<BridgeScriptInstance *>(instances.resolve(handle));
        return !instance || !instance->live() || !instance->prune_wrapped_connections();
    });
    if (field_present(api_, api_.tick)) api_.tick(context_);
}

uint64_t LanguageRuntime::module_references() const
{
    uint64_t total = 0;
    for (const auto &module : modules_) {
        if (!module->released) {
            total += static_cast<uint64_t>(module->references);
        }
    }
    return total;
}

GB_Status LanguageRuntime::create_plugin_object(GB_InstanceHandle instance, Module *module, godot::ObjectID owner,
    void *&out_object)
{
    out_object = nullptr;
    if (stopping_ || !loaded_ || module == nullptr || module->released) {
        return GB_ERROR_INVALID_INSTANCE;
    }
    GB_InstanceDesc desc{};
    desc.module = module->handle;
    desc.instance = instance;
    desc.owner = static_cast<GB_OwnerHandle>(static_cast<uint64_t>(owner));
    last_diagnostic_ = Diagnostic{};
    void *object = nullptr;
    const GB_Status status = api_.create_instance(context_, &desc, &object);
    if (status == GB_OK && object == nullptr) {
        return GB_ERROR_GENERIC;
    }
    out_object = object;
    return status;
}

void LanguageRuntime::destroy_plugin_object(void *object)
{
    if (object != nullptr && loaded_) {
        api_.destroy_instance(context_, object);
    }
}

void *LanguageRuntime::language_ptr() const
{
    return language_object_ != nullptr ? language_object_->_owner : nullptr;
}

void LanguageRuntime::set_language_object(godot::ScriptLanguageExtension *language)
{
    language_object_ = language;
}

void LanguageRuntime::set_resource_handlers(const godot::Ref<godot::ResourceFormatLoader> &loader,
    const godot::Ref<godot::ResourceFormatSaver> &saver)
{
    loader_ = loader;
    saver_ = saver;
}

void LanguageRuntime::unregister_script(BridgeScript *script)
{
    for (auto it = scripts_.begin(); it != scripts_.end(); ++it) {
        if (*it == script) {
            scripts_.erase(it);
            return;
        }
    }
}

bool LanguageRuntime::matches_slot(const godot::String &slot_script_type, const godot::String &slot_extension) const
{
    return script_type_ == slot_script_type && extension_ == slot_extension;
}

godot::Dictionary LanguageRuntime::describe() const
{
    godot::Dictionary result;
    result["id"] = id_;
    result["display_name"] = display_name_;
    result["script_type"] = script_type_;
    result["extension"] = extension_;
    result["variant_handles"] = static_cast<int64_t>(values_.size());
    result["loaded"] = loaded_;
    result["stopping"] = stopping_;
    result["manifest_path"] = manifest_path_;
    result["library_path"] = library_path_;
    result["error_count"] = error_count_;
    return result;
}

godot::Dictionary LanguageRuntime::get_stats() const
{
    godot::Dictionary result;
    result["language"] = id_;
    result["variant_handles"] = static_cast<int64_t>(values_.size());
    result["instances"] = live_instances_;
    result["script_instances"] = static_cast<uint64_t>(instances.live_count());
    uint64_t connections = 0;
    instances.for_each_live([&](ScriptInstanceBase *instance) {
        connections += static_cast<BridgeScriptInstance *>(instance)->connection_count();
    });
    result["callback_connections"] = connections;
    result["pending_tasks"] = pending_tasks_;
    result["modules"] = static_cast<uint64_t>(modules_.size());
    result["module_references"] = module_references();
    result["errors"] = error_count_;
    if (can_query_stats()) {
        GB_RuntimeStats stats{};
        stats.struct_size = sizeof(stats);
        if (api_.query_stats(context_, &stats) == GB_OK) {
            result["plugin_instances"] = stats.active_instances;
            result["plugin_modules"] = stats.loaded_modules;
            result["runtime_references"] = stats.runtime_references;
            result["vm_memory_bytes"] = stats.vm_memory_bytes;
        }
    }
    return result;
}

/* ---------------------------------------------------------------- PluginManager */

PluginManager &PluginManager::get()
{
    /* 进程退出时不销毁：仍可能存活的脚本实例和脚本资源持有运行时指针。
     * 运行时对象在 shutdown 中已经释放了全部插件资源，这里保留的只是空的壳。 */
    static PluginManager *manager = new PluginManager();
    return *manager;
}

namespace {

godot::String supported_language_ids()
{
    godot::String supported;
    for (const LanguageSlot *slot : language_slots()) {
        if (!supported.is_empty()) {
            supported += ", ";
        }
        supported += slot->id;
    }
    return supported;
}

/* 读取项目设置 godotbridge/plugin_root，默认 res://addons/godot_bridge，总是以 / 结尾。 */
godot::String plugin_root()
{
    godot::ProjectSettings *settings = godot::ProjectSettings::get_singleton();
    godot::String root = kDefaultPluginRoot;
    if (settings != nullptr && settings->has_setting(kPluginRootSetting) &&
        settings->get_setting(kPluginRootSetting).get_type() == godot::Variant::STRING) {
        root = godot::String(settings->get_setting(kPluginRootSetting));
    }
    if (!root.ends_with("/")) {
        root += "/";
    }
    return root;
}

} // namespace

void PluginManager::startup()
{
    if (started_) {
        return;
    }
    started_ = true;
    last_error_ = godot::String();
    last_diagnostic_ = Diagnostic{};

    /* 1. 每种语言先向 Godot 登记语言对象、加载器和保存器。插件缺失时它们保持未绑定状态，
     * 脚本资源仍然可以被识别和保存。注册冲突只影响这一种语言。 */
    for (LanguageRegistration &registration : language_registrations()) {
        godot::String error;
        if (!register_language_objects(registration, error)) {
            note_error(error);
            ERR_PRINT("[GodotBridge] " + error);
        }
    }

    /* 2. 扫描插件清单并加载运行时。 */
    const godot::String languages_dir = plugin_root() + "languages";
    const godot::Ref<godot::DirAccess> dir = godot::DirAccess::open(languages_dir);
    if (dir.is_null()) {
        const godot::String message = "No language plugins found: '" + languages_dir +
                                      "' does not exist. Install a language plugin under this directory; Core and other "
                                      "Godot features keep working.";
        note_error(message);
        godot::print_line("[GodotBridge] " + message);
        return;
    }

    godot::PackedStringArray manifests;
    dir->list_dir_begin();
    for (godot::String name = dir->get_next(); !name.is_empty(); name = dir->get_next()) {
        if (!dir->current_is_dir() || name.begins_with(".")) {
            continue;
        }
        const godot::String manifest = languages_dir.path_join(name).path_join("plugin.json");
        if (dir->file_exists(manifest)) {
            manifests.append(manifest);
        }
    }
    dir->list_dir_end();
    manifests.sort();
    if (manifests.is_empty()) {
        const godot::String message = "No language plugins found: there is no languages/<id>/plugin.json under '" +
                                      languages_dir + "'. Core and other Godot features keep working.";
        note_error(message);
        godot::print_line("[GodotBridge] " + message);
        return;
    }

    for (int i = 0; i < manifests.size(); ++i) {
        auto runtime = std::make_unique<LanguageRuntime>();
        godot::String error;
        if (!runtime->load(manifests[i], error)) {
            note_error(error);
            ERR_PRINT("[GodotBridge] " + error + " Scripts written for this language cannot run; Core and other languages "
                      "keep working.");
            continue;
        }

        const godot::String id = runtime->id();
        const LanguageSlot *slot = find_language_slot(id);
        LanguageRegistration *registration = find_registration(id);
        if (find_by_id(id) != nullptr) {
            error = "Language plugin '" + manifests[i] + "' declares id '" + id +
                    "', which another plugin manifest already provides; it was skipped.";
        } else if (slot == nullptr) {
            error = "Language plugin '" + runtime->display_name() + "' from '" + manifests[i] + "' has id '" + id +
                    "', but Core has no script class for it (supported ids: " + supported_language_ids() +
                    "). Rebuild Core with this language registered.";
        } else if (!runtime->matches_slot(slot->script_type, slot->extension)) {
            error = "Language plugin '" + runtime->display_name() + "' from '" + manifests[i] + "' declares script_type '" +
                    runtime->script_type() + "' and extension '" + runtime->extension() + "', but Core registered '" +
                    slot->script_type + "' and '" + slot->extension + "'.";
        } else if (registration == nullptr || !registration->registered) {
            error = "Language plugin '" + runtime->display_name() + "' from '" + manifests[i] +
                    "' was loaded, but its script language could not be registered with Godot; see the earlier "
                    "GodotBridge message.";
        } else {
            bind_language_runtime(*registration, runtime.get());
            runtimes_.push_back(std::move(runtime));
            continue;
        }
        note_error(error);
        ERR_PRINT("[GodotBridge] " + error + " Scripts written for this language cannot run; Core and other languages keep "
                  "working.");
    }
}

void PluginManager::shutdown()
{
    if (!started_) {
        return;
    }
    started_ = false;

    /* 1. 拒绝新的调用和脚本加载，并撤销向 Godot 的注册。撤销语言时引擎会移除节点上的脚本实例，
     *    这些实例在运行时仍然可用时销毁。 */
    for (auto it = runtimes_.rbegin(); it != runtimes_.rend(); ++it) {
        (*it)->stop();
    }
    for (LanguageRegistration &registration : language_registrations()) {
        if (registration.registered) {
            unregister_language_objects(registration);
        }
    }

    /* 2. 销毁实例、释放模块、关闭插件并卸载动态库，然后让脚本资源与运行时脱离。 */
    for (auto it = runtimes_.rbegin(); it != runtimes_.rend(); ++it) {
        const std::vector<BridgeScript *> scripts = (*it)->scripts();
        (*it)->shutdown();
        for (BridgeScript *script : scripts) {
            script->unbind_language();
        }
    }
    /* 运行时对象本身保留到进程结束，见 get()。 */
}

LanguageRuntime *PluginManager::find_by_script_type(const godot::String &script_type) const
{
    for (const auto &runtime : runtimes_) {
        if (runtime->script_type() == script_type) {
            return runtime.get();
        }
    }
    return nullptr;
}

LanguageRuntime *PluginManager::find_by_id(const godot::String &id) const
{
    for (const auto &runtime : runtimes_) {
        if (runtime->id() == id) {
            return runtime.get();
        }
    }
    return nullptr;
}

godot::Array PluginManager::describe_languages() const
{
    godot::Array result;
    for (const auto &runtime : runtimes_) {
        result.push_back(runtime->describe());
    }
    return result;
}

godot::Dictionary PluginManager::get_stats() const
{
    godot::Dictionary result;
    godot::Dictionary languages;
    uint64_t instances = 0;
    uint64_t script_instances = 0;
    uint64_t modules = 0;
    uint64_t module_references = 0;
    uint64_t callbacks = 0;
    uint64_t pending = 0;
    uint64_t errors = 0;
    for (const auto &runtime : runtimes_) {
        const godot::Dictionary stats = runtime->get_stats();
        languages[runtime->id()] = stats;
        instances += static_cast<uint64_t>(stats["instances"]);
        script_instances += static_cast<uint64_t>(stats["script_instances"]);
        modules += static_cast<uint64_t>(stats["modules"]);
        module_references += static_cast<uint64_t>(stats["module_references"]);
        callbacks += static_cast<uint64_t>(stats["callback_connections"]);
        pending += static_cast<uint64_t>(stats["pending_tasks"]);
        errors += static_cast<uint64_t>(stats["errors"]);
    }
    result["languages"] = languages;
    result["instances"] = instances;
    result["script_instances"] = script_instances;
    result["modules"] = modules;
    result["module_references"] = module_references;
    result["callback_connections"] = callbacks;
    result["pending_tasks"] = pending;
    result["errors"] = errors;
    return result;
}

godot::Dictionary PluginManager::get_last_error() const
{
    godot::Dictionary result;
    result["message"] = last_error_;
    result["diagnostic"] = last_diagnostic_.to_dictionary();
    return result;
}

void PluginManager::note_diagnostic(const godot::String &language_id, const Diagnostic &diagnostic)
{
    last_diagnostic_ = diagnostic;
    if (last_diagnostic_.language.is_empty()) {
        last_diagnostic_.language = language_id;
    }
    last_error_ = last_diagnostic_.format();
}

void PluginManager::note_error(const godot::String &message)
{
    last_error_ = message;
}

} // namespace gb::core

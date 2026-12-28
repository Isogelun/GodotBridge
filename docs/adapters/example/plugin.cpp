// 教学模块只有一种角色类型。真实插件应按源码或编译产物建立模块。
#include <godotbridge/godotbridge.h>
#include <cstddef>
#include <cstring>
#include <new>
#include <string_view>

namespace {
struct Context {
    bool loaded = false;
    unsigned live = 0;
};
struct Character { int64_t health = 100; };

bool named(GB_Str s, std::string_view expected) {
    return s.data && s.len == expected.size() && !std::memcmp(s.data, expected.data(), expected.size());
}

GB_Status initialize(const GB_HostApi *, void **out) {
    if (!out) return GB_ERROR_INVALID_ARGUMENT;
    *out = new (std::nothrow) Context;
    return *out ? GB_OK : GB_ERROR_GENERIC;
}

void shutdown(void *ctx) { delete static_cast<Context *>(ctx); }

GB_Status load(void *ctx, const GB_ModuleDesc *desc, GB_ModuleHandle *out) {
    if (!ctx || !desc || !out) return GB_ERROR_INVALID_ARGUMENT;
    auto &c = *static_cast<Context *>(ctx);
    if (c.loaded || !named(desc->type_key, "Character")) return GB_ERROR_INVALID_MODULE;
    c.loaded = true;
    *out = 1;
    return GB_OK;
}

GB_Status release(void *ctx, GB_ModuleHandle id) {
    if (!ctx) return GB_ERROR_INVALID_ARGUMENT;
    auto &c = *static_cast<Context *>(ctx);
    if (id != 1 || !c.loaded) return GB_ERROR_INVALID_MODULE;
    if (c.live) return GB_ERROR_GENERIC;
    c.loaded = false;
    return GB_OK;
}

GB_Status create(void *ctx, const GB_InstanceDesc *desc, void **out) {
    if (!ctx || !desc || !desc->owner || !desc->instance || !out) return GB_ERROR_INVALID_ARGUMENT;
    auto &c = *static_cast<Context *>(ctx);
    if (!c.loaded || desc->module != 1) return GB_ERROR_INVALID_MODULE;
    *out = new (std::nothrow) Character;
    if (!*out) return GB_ERROR_GENERIC;
    ++c.live;
    return GB_OK;
}

void destroy(void *ctx, void *obj) {
    if (ctx && obj) {
        delete static_cast<Character *>(obj);
        --static_cast<Context *>(ctx)->live;
    }
}

GB_Status get(void *, void *obj, GB_Str key, GB_Value *out) {
    if (!obj || !out) return GB_ERROR_INVALID_ARGUMENT;
    if (!named(key, "health")) return GB_ERROR_NOT_FOUND;
    *out = {};
    out->type = GB_TYPE_INT;
    out->data.int_value = static_cast<Character *>(obj)->health;
    return GB_OK;
}

GB_Status set(void *, void *obj, GB_Str key, const GB_Value *v) {
    if (!obj || !v) return GB_ERROR_INVALID_ARGUMENT;
    if (!named(key, "health")) return GB_ERROR_NOT_FOUND;
    if (v->type != GB_TYPE_INT) return GB_ERROR_TYPE_MISMATCH;
    if (v->data.int_value < 0) return GB_ERROR_INVALID_ARGUMENT;
    static_cast<Character *>(obj)->health = v->data.int_value;
    return GB_OK;
}

GB_Status invoke(void *, void *obj, const GB_InvokeRequest *r, GB_Value *out) {
    if (!obj || !r || !out) return GB_ERROR_INVALID_ARGUMENT;
    if (!named(r->method, "receive_hit")) return GB_ERROR_NOT_FOUND;
    if (r->argc != 1 || !r->args) return GB_ERROR_INVALID_ARGUMENT;
    if (r->args->type != GB_TYPE_INT) return GB_ERROR_TYPE_MISMATCH;
    const auto damage = r->args->data.int_value;
    if (damage < 0) return GB_ERROR_INVALID_ARGUMENT;
    auto &hp = static_cast<Character *>(obj)->health;
    hp = damage >= hp ? 0 : hp - damage;
    *out = {};
    out->type = GB_TYPE_VOID;
    return GB_OK;
}
}

extern "C" GB_PLUGIN_EXPORT GB_Status gb_plugin_init(const GB_HostApi *host, GB_PluginApi *out) {
    if (!host || !out) return GB_ERROR_INVALID_ARGUMENT;
    // 本练习有意只接受完整的同版本表。Lua 实现另有短表兼容示例。
    if (host->abi_major != GB_ABI_MAJOR || host->abi_minor != GB_ABI_MINOR ||
        host->struct_size < sizeof(GB_HostApi) || out->struct_size < sizeof(GB_PluginApi))
        return GB_ERROR_ABI_INCOMPATIBLE;
    GB_PluginApi api{};
    api.abi_major = GB_ABI_MAJOR;
    api.abi_minor = GB_ABI_MINOR;
    api.struct_size = sizeof(api);
    api.initialize = initialize;
    api.shutdown = shutdown;
    api.load_module = load;
    api.release_module = release;
    api.create_instance = create;
    api.destroy_instance = destroy;
    api.invoke_declared = invoke;
    api.get_property = get;
    api.set_property = set;
    *out = api;
    return GB_OK;
}

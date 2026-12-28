#include <godotbridge/godotbridge.h>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    GB_HostApi host{};
    host.abi_major = GB_ABI_MAJOR;
    host.abi_minor = GB_ABI_MINOR;
    host.struct_size = sizeof(host);
    GB_PluginApi api{};
    api.struct_size = sizeof(api);
    ++host.abi_major;
    CHECK(gb_plugin_init(&host, &api) == GB_ERROR_ABI_INCOMPATIBLE);
    CHECK(!api.initialize);
    --host.abi_major;
    CHECK(gb_plugin_init(&host, &api) == GB_OK);
    void *ctx = nullptr;
    CHECK(api.initialize(&host, &ctx) == GB_OK && ctx);
    GB_ModuleDesc m{};
    m.type_key = {"Character", 9};
    GB_ModuleHandle module = 0;
    CHECK(api.load_module(ctx, &m, &module) == GB_OK && module);
    GB_InstanceDesc first{module, 1, 101}, second{module, 2, 102};
    void *a = nullptr, *b = nullptr;
    CHECK(api.create_instance(ctx, &first, &a) == GB_OK && a);
    CHECK(api.create_instance(ctx, &second, &b) == GB_OK && b && a != b);
    CHECK(api.release_module(ctx, module) != GB_OK);
    GB_Str key{"health", 6};
    GB_Value arg{}, result{};
    GB_InvokeRequest hit{{"receive_hit", 11}, 1, &arg};
    CHECK(api.invoke_declared(ctx, a, &hit, &result) == GB_ERROR_TYPE_MISMATCH);
    CHECK(api.get_property(ctx, a, key, &result) == GB_OK && result.data.int_value == 100);
    arg.type = GB_TYPE_INT;
    arg.data.int_value = 50;
    CHECK(api.invoke_declared(ctx, a, &hit, &result) == GB_OK && result.type == GB_TYPE_VOID);
    CHECK(api.get_property(ctx, a, key, &result) == GB_OK && result.data.int_value == 50);
    CHECK(api.get_property(ctx, b, key, &result) == GB_OK && result.data.int_value == 100);
    arg.data.int_value = 73;
    CHECK(api.set_property(ctx, b, key, &arg) == GB_OK);
    CHECK(api.get_property(ctx, b, key, &result) == GB_OK && result.data.int_value == 73);
    api.destroy_instance(ctx, b);
    api.destroy_instance(ctx, a);
    CHECK(api.release_module(ctx, module) == GB_OK);
    api.shutdown(ctx);
    std::puts("ADAPTER_CONTRACT_PASS");
    return 0;
}

// 假宿主：不启动 Godot，只通过 C ABI 加载 gb_lang_lua.dll。
// 验证 docs/delivery.md 基础用例中可以在进程内确认的部分，以及 ABI 协商。
#include <windows.h>

#include <godotbridge/godotbridge.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using InitFn = GB_Status (*)(const GB_HostApi *, GB_PluginApi *);

int g_failures = 0;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            ++g_failures; \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        } \
    } while (false)

struct Diagnostic {
    std::string language;
    std::string source;
    std::string type_name;
    std::string method;
    std::string message;
    int line = 0;
};

Diagnostic g_last;

struct ScannedProperty {
    std::string type_name;
    std::string name;
    GB_Value value{};
    /* 字符串默认值的副本；value.data.string 指向这里。 */
    std::string text;
    int line = 0;
};

struct ScannedMethod {
    std::string type_name;
    std::string name;
    int parameters = -1;
    int line = 0;
};

struct Scanned {
    std::string type;
    int error_line = 0;
    std::vector<ScannedProperty> properties;
    std::vector<ScannedMethod> methods;
};

int collect_declaration(void *user, const GB_Declaration *declaration)
{
    auto &out = *static_cast<Scanned *>(user);
    if (declaration->kind == GB_DECLARATION_CLASS) {
        const auto &name = declaration->data.script_class.type_name;
        out.type.assign(name.data, name.len);
    } else if (declaration->kind == GB_DECLARATION_ERROR) {
        out.error_line = declaration->data.error.line;
    }
    if (declaration->kind == GB_DECLARATION_PROPERTY) {
        const GB_PropertyDecl &p = declaration->data.property;
        ScannedProperty property;
        property.type_name.assign(p.type_name.data, static_cast<size_t>(p.type_name.len));
        property.name.assign(p.name.data, static_cast<size_t>(p.name.len));
        property.value = p.default_value;
        /* 声明中的字符串只在回调期间有效，必须在这里复制。 */
        if (property.value.type == GB_TYPE_STRING) {
            property.text.assign(p.default_value.data.string.data, static_cast<size_t>(p.default_value.data.string.len));
            property.value.data.string.len = property.text.size();
            property.value.data.string.data = nullptr;
        }
        property.line = p.line;
        out.properties.push_back(property);
    } else if (declaration->kind == GB_DECLARATION_METHOD) {
        const GB_MethodDecl &m = declaration->data.method;
        ScannedMethod method;
        method.type_name.assign(m.type_name.data, static_cast<size_t>(m.type_name.len));
        method.name.assign(m.name.data, static_cast<size_t>(m.name.len));
        method.parameters = m.parameter_count;
        method.line = m.line;
        out.methods.push_back(method);
    }
    return 0;
}

const ScannedProperty *find_property(const Scanned &scanned, const char *name)
{
    const ScannedProperty *result = nullptr;
    for (const ScannedProperty &property : scanned.properties) {
        if (property.name == name) {
            result = &property;
        }
    }
    return result;
}

const ScannedMethod *find_scanned_method(const Scanned &scanned, const char *name)
{
    for (const ScannedMethod &method : scanned.methods) {
        if (method.name == name) {
            return &method;
        }
    }
    return nullptr;
}

GB_OwnerHandle resolve_owner(void *, GB_InstanceHandle instance)
{
    return instance == 1 ? 1001 : 0;
}

void report_error(void *, const GB_Diagnostic *diagnostic)
{
    g_last = Diagnostic{};
    g_last.language.assign(diagnostic->language.data, static_cast<size_t>(diagnostic->language.len));
    g_last.source.assign(diagnostic->source.data, static_cast<size_t>(diagnostic->source.len));
    g_last.type_name.assign(diagnostic->type_name.data, static_cast<size_t>(diagnostic->type_name.len));
    g_last.method.assign(diagnostic->method.data, static_cast<size_t>(diagnostic->method.len));
    g_last.message.assign(diagnostic->message.data, static_cast<size_t>(diagnostic->message.len));
    g_last.line = diagnostic->line;
}

std::string read_file(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool ends_with(const std::string &text, const std::string &suffix)
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

GB_Str str(const std::string &text)
{
    return GB_Str{text.c_str(), text.size()};
}

GB_Value make_int(int64_t number)
{
    GB_Value value{};
    value.type = GB_TYPE_INT;
    value.data.int_value = number;
    return value;
}

GB_Value make_float(double number)
{
    GB_Value value{};
    value.type = GB_TYPE_FLOAT;
    value.data.float_value = number;
    return value;
}

/* text 必须指向在调用期间一直有效的存储，例如字符串字面量。 */
GB_Value make_string(const char *text)
{
    GB_Value value{};
    value.type = GB_TYPE_STRING;
    value.data.string = GB_Str{text, std::strlen(text)};
    return value;
}

GB_Value make_object()
{
    GB_Value value{};
    value.type = GB_TYPE_OBJECT;
    value.data.object = 1001;
    return value;
}

GB_ModuleHandle load(const GB_PluginApi &api, void *context, const std::string &directory, const std::string &file)
{
    g_last = Diagnostic{};
    /* 输入字符串只在调用期间借用，必须存活到 load_module 返回。 */
    const std::string type_key = "game." + file.substr(0, file.size() - 4);
    const std::string source_path = "res://scripts/" + file;
    const std::string source = read_file(directory + "/" + file);
    GB_ModuleDesc desc{};
    desc.type_key = str(type_key);
    desc.source_path = str(source_path);
    desc.source = str(source);
    GB_ModuleHandle module = 0;
    const GB_Status status = api.load_module(context, &desc, &module);
    if (status != GB_OK) {
        std::printf("load_module %s failed with status %d: %s:%d %s\n", file.c_str(), static_cast<int>(status),
                    g_last.source.c_str(), g_last.line, g_last.message.c_str());
    }
    return status == GB_OK ? module : 0;
}

GB_Status invoke(const GB_PluginApi &api, void *context, void *object, const char *method, GB_Value *args, uint32_t argc, GB_Value &ret)
{
    GB_InvokeRequest request{};
    request.method = GB_Str{method, std::strlen(method)};
    request.args = args;
    request.argc = argc;
    ret = GB_Value{};
    return api.invoke_declared(context, object, &request, &ret);
}

GB_Status invoke_int(const GB_PluginApi &api, void *context, void *object, const char *method, int64_t number, GB_Value &ret)
{
    GB_Value arg = make_int(number);
    return invoke(api, context, object, method, &arg, 1, ret);
}

GB_Status get_int(const GB_PluginApi &api, void *context, void *object, const char *name, int64_t &out)
{
    GB_Value value{};
    const GB_Status status = api.get_property(context, object, GB_Str{name, std::strlen(name)}, &value);
    if (status == GB_OK && value.type == GB_TYPE_INT) {
        out = value.data.int_value;
    }
    return status;
}

GB_RuntimeStats stats(const GB_PluginApi &api, void *context)
{
    GB_RuntimeStats out{};
    out.struct_size = sizeof(out);
    CHECK(api.query_stats != nullptr && api.query_stats(context, &out) == GB_OK);
    return out;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 4) {
        std::printf("usage: gb_test_lua_host <gb_lang_lua.dll> <fixtures> <examples>\n");
        return 2;
    }
    const std::string fixtures = argv[2];
    const std::string examples = argv[3];

    HMODULE library = LoadLibraryA(argv[1]);
    CHECK(library != nullptr);
    if (library == nullptr) {
        return 1;
    }
    const auto init = reinterpret_cast<InitFn>(GetProcAddress(library, "gb_plugin_init"));
    CHECK(init != nullptr);

    GB_HostApi host{};
    host.abi_major = GB_ABI_MAJOR;
    host.abi_minor = GB_ABI_MINOR;
    host.struct_size = sizeof(host);
    host.resolve_owner = resolve_owner;
    host.report_error = report_error;

    /* ABI 协商：容量不足、主版本不符、缺少必需的宿主入口都应被拒绝，且不写出任何内容。 */
    {
        GB_PluginApi api{};
        api.struct_size = offsetof(GB_PluginApi, capabilities);
        CHECK(init(&host, &api) == GB_ERROR_ABI_INCOMPATIBLE);
        CHECK(api.initialize == nullptr);

        GB_HostApi other_major = host;
        other_major.abi_major = GB_ABI_MAJOR + 1;
        GB_PluginApi other{};
        other.struct_size = sizeof(other);
        CHECK(init(&other_major, &other) == GB_ERROR_ABI_INCOMPATIBLE);

        GB_HostApi short_table = host;
        short_table.struct_size = offsetof(GB_HostApi, report_error);
        CHECK(init(&short_table, &other) == GB_ERROR_ABI_INCOMPATIBLE);

        GB_HostApi no_report = host;
        no_report.report_error = nullptr;
        CHECK(init(&no_report, &other) == GB_ERROR_ABI_INCOMPATIBLE);
    }

    GB_PluginApi api{};
    api.struct_size = sizeof(api);
    CHECK(init(&host, &api) == GB_OK);
    CHECK(api.abi_major == GB_ABI_MAJOR);
    CHECK(api.abi_minor == GB_ABI_MINOR);
    CHECK(api.struct_size == sizeof(GB_PluginApi));
    CHECK(api.capabilities == GB_CAPABILITY_SIGNALS);
    CHECK(api.initialize != nullptr && api.shutdown != nullptr);
    CHECK(api.load_module != nullptr && api.release_module != nullptr);
    CHECK(api.create_instance != nullptr && api.destroy_instance != nullptr);
    CHECK(api.invoke_declared != nullptr && api.get_property != nullptr && api.set_property != nullptr);
    CHECK(api.tick != nullptr);
    CHECK(api.scan_source != nullptr && api.has_method != nullptr && api.query_stats != nullptr);

    /* 只认识 ABI 0.1 表的宿主：按其容量写出，可选函数不会被写入。 */
    {
        GB_PluginApi old_host{};
        std::memset(&old_host, 0x5A, sizeof(old_host));
        old_host.struct_size = static_cast<uint32_t>(offsetof(GB_PluginApi, tick) + sizeof(GB_PluginApi::tick));
        CHECK(init(&host, &old_host) == GB_OK);
        CHECK(old_host.struct_size == offsetof(GB_PluginApi, tick) + sizeof(GB_PluginApi::tick));
        CHECK(old_host.abi_major == GB_ABI_MAJOR && old_host.abi_minor == GB_ABI_MINOR);
        CHECK(old_host.invoke_declared != nullptr);
        /* 容量之外的字节保持宿主原来的内容。 */
        CHECK(old_host.scan_source == reinterpret_cast<decltype(old_host.scan_source)>(0x5A5A5A5A5A5A5A5Aull));
        CHECK(old_host.has_method == reinterpret_cast<decltype(old_host.has_method)>(0x5A5A5A5A5A5A5A5Aull));

        GB_PluginApi too_small{};
        too_small.struct_size = static_cast<uint32_t>(offsetof(GB_PluginApi, get_property));
        CHECK(init(&host, &too_small) == GB_ERROR_ABI_INCOMPATIBLE);
    }

    void *context = nullptr;
    CHECK(api.initialize(&host, &context) == GB_OK);
    CHECK(context != nullptr);
    {
        GB_HostApi no_report = host;
        no_report.report_error = nullptr;
        void *other = nullptr;
        CHECK(api.initialize(&no_report, &other) == GB_ERROR_ABI_INCOMPATIBLE);
        CHECK(other == nullptr);
    }

    const GB_RuntimeStats baseline = stats(api, context);
    CHECK(baseline.active_instances == 0 && baseline.loaded_modules == 0 && baseline.runtime_references > 0);

    /* 静态扫描：不执行脚本也能读取 export 和方法声明，注释、字符串和嵌套块中的伪声明被忽略。 */
    {
        Scanned scanned;
        /* 输入字符串只在调用期间借用，必须存活到 scan_source 返回。 */
        const std::string scan_text = read_file(fixtures + "/static_scan.lua");
        GB_ModuleDesc desc{};
        desc.type_key = GB_Str{"Scanned", 7};
        desc.source_path = GB_Str{"res://scripts/static_scan.lua", 28};
        desc.source = str(scan_text);
        CHECK(api.scan_source(context, &desc, collect_declaration, &scanned) == GB_OK);
        CHECK(scanned.properties.size() == 9);
        CHECK(scanned.methods.size() == 2);
        for (const ScannedProperty &property : scanned.properties) {
            CHECK(property.type_name == "Scanned");
        }
        const ScannedProperty *health = find_property(scanned, "health");
        CHECK(health != nullptr && health->value.type == GB_TYPE_INT && health->value.data.int_value == 100 && health->line == 7);
        /* 同名属性以最后一次声明为准。 */
        const ScannedProperty *title = find_property(scanned, "title");
        CHECK(title != nullptr && title->value.type == GB_TYPE_STRING);
        CHECK(title != nullptr && title->value.data.string.len == 3 && title->text == "a\nb");
        const ScannedProperty *ratio = find_property(scanned, "ratio");
        CHECK(ratio != nullptr && ratio->value.type == GB_TYPE_FLOAT && ratio->value.data.float_value == 2.5);
        const ScannedProperty *enabled = find_property(scanned, "enabled");
        CHECK(enabled != nullptr && enabled->value.type == GB_TYPE_BOOL && enabled->value.data.bool_value == 1);
        const ScannedProperty *negative = find_property(scanned, "negative");
        CHECK(negative != nullptr && negative->value.type == GB_TYPE_INT && negative->value.data.int_value == -3);
        const ScannedProperty *negfloat = find_property(scanned, "negfloat");
        CHECK(negfloat != nullptr && negfloat->value.type == GB_TYPE_FLOAT && negfloat->value.data.float_value == -1.5);
        const ScannedProperty *escaped = find_property(scanned, "escaped");
        CHECK(escaped != nullptr && escaped->value.type == GB_TYPE_STRING);
        CHECK(escaped != nullptr && escaped->value.data.string.len == 12);
        CHECK(escaped != nullptr && escaped->text == std::string("q\"uote!\xe4\xb8\xad\0z", 12));
        CHECK(find_property(scanned, "computed") == nullptr);
        CHECK(find_property(scanned, "hidden") == nullptr);
        CHECK(find_property(scanned, "fake") == nullptr && find_property(scanned, "fake2") == nullptr && find_property(scanned, "fake3") == nullptr);
        const ScannedMethod *receive_hit = find_scanned_method(scanned, "receive_hit");
        CHECK(receive_hit != nullptr && receive_hit->parameters == 2 && receive_hit->line == 17);
        const ScannedMethod *safe = find_scanned_method(scanned, "safe");
        CHECK(safe != nullptr && safe->parameters == 0);
        CHECK(find_scanned_method(scanned, "helper") == nullptr);

        /* 新建脚本的模板同时报告类和方法，方法声明也携带类型名。 */
        GB_ModuleDesc templated = desc;
        templated.type_key = GB_Str{"new_script", 10};
        templated.source_path = GB_Str{"res://new_script.lua", 20};
        const std::string template_text = "local new_script = class(\"new_script\")\n\nfunction new_script:_ready()\nend\n\nreturn new_script\n";
        templated.source = str(template_text);
        Scanned templated_scanned;
        CHECK(api.scan_source(context, &templated, collect_declaration, &templated_scanned) == GB_OK);
        CHECK(templated_scanned.type == "new_script");
        CHECK(templated_scanned.properties.size() == 0 && templated_scanned.methods.size() == 1);
        CHECK(templated_scanned.methods.size() == 1 && templated_scanned.methods[0].type_name == "new_script");
        CHECK(templated_scanned.methods.size() == 1 && templated_scanned.methods[0].name == "_ready" &&
              templated_scanned.methods[0].parameters == 0);

        const std::string empty = "local Empty = class('Empty')\nreturn Empty";
        desc.source = str(empty);
        Scanned no_members;
        CHECK(api.scan_source(context, &desc, collect_declaration, &no_members) == GB_OK);
        CHECK(no_members.type == "Empty" && no_members.methods.empty() && no_members.properties.empty());
        const std::string malformed = "local Bad = class('Bad')\nfunction Bad:hit()\n self.hp = self.hp -\nend\nreturn Bad";
        desc.source = str(malformed);
        Scanned bad;
        CHECK(api.scan_source(context, &desc, collect_declaration, &bad) == GB_ERROR_INVALID_MODULE);
        CHECK(bad.error_line == 4 && bad.type.empty());
        const std::string side_effect = "error('must not execute')\nreturn {}";
        desc.source = str(side_effect);
        CHECK(api.scan_source(context, &desc, collect_declaration, &bad) == GB_OK);
        CHECK(bad.type.empty());

        GB_ModuleDesc unterminated = desc;
        unterminated.source = GB_Str{"local x = \"unterminated", 24};
        CHECK(api.scan_source(context, &unterminated, collect_declaration, &scanned) == GB_ERROR_INVALID_MODULE);
    }

    /* 默认值与实例隔离：两个节点挂同一脚本，修改一个不影响另一个。 */
    const GB_ModuleHandle character = load(api, context, examples, "Character.lua");
    CHECK(character != 0);
    GB_InstanceDesc desc{};
    desc.module = character;
    desc.instance = 1;
    desc.owner = 1001;
    void *a = nullptr;
    CHECK(api.create_instance(context, &desc, &a) == GB_OK);
    CHECK(a != nullptr);
    desc.instance = 2;
    desc.owner = 1002;
    void *b = nullptr;
    CHECK(api.create_instance(context, &desc, &b) == GB_OK);
    CHECK(b != nullptr);

    int64_t health = 0;
    GB_Value value{};
    GB_Value ret{};
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 100);
    CHECK(get_int(api, context, b, "health", health) == GB_OK);
    CHECK(health == 100);
    CHECK(api.get_property(context, a, GB_Str{"title", 5}, &value) == GB_OK);
    CHECK(value.type == GB_TYPE_STRING && std::string(value.data.string.data, value.data.string.len) == "unnamed");

    value = make_int(80);
    CHECK(api.set_property(context, a, GB_Str{"health", 6}, &value) == GB_OK);
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 80);
    CHECK(get_int(api, context, b, "health", health) == GB_OK);
    CHECK(health == 100);

    /* 方法调用：通过公开名调用，修改的是本实例的属性。 */
    CHECK(invoke_int(api, context, a, "receive_hit", 50, ret) == GB_OK);
    CHECK(ret.type == GB_TYPE_VOID);
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 30);
    CHECK(get_int(api, context, b, "health", health) == GB_OK);
    CHECK(health == 100);

    CHECK(invoke(api, context, a, "describe", nullptr, 0, ret) == GB_OK);
    CHECK(ret.type == GB_TYPE_STRING && std::string(ret.data.string.data, ret.data.string.len) == "unnamed:30");

    /* 方法查询不执行脚本：普通方法可找到，导出属性和未知名字不算方法。 */
    CHECK(api.has_method(context, a, GB_Str{"receive_hit", 11}) == GB_OK);
    CHECK(api.has_method(context, a, GB_Str{"describe", 8}) == GB_OK);
    CHECK(api.has_method(context, a, GB_Str{"health", 6}) == GB_ERROR_NOT_FOUND);
    CHECK(api.has_method(context, a, GB_Str{"no_such_method", 14}) == GB_ERROR_NOT_FOUND);
    CHECK(api.has_method(context, a, GB_Str{"_ready", 6}) == GB_ERROR_NOT_FOUND);
    {
        GB_RuntimeStats current = stats(api, context);
        CHECK(current.active_instances == 2 && current.loaded_modules == 1);
        CHECK(current.runtime_references > baseline.runtime_references);
    }

    /* 非法调用返回可定位的错误，属性保持原值。
       方法参数尚无声明类型可用，类型检查发生在属性写入处：整数属性拒绝字符串和小数。 */
    g_last = Diagnostic{};
    GB_Value bad = make_string("fifty");
    CHECK(invoke(api, context, a, "receive_hit", &bad, 1, ret) == GB_ERROR_SCRIPT_EXCEPTION);
    CHECK(g_last.method == "receive_hit");
    CHECK(g_last.line == 14);
    g_last = Diagnostic{};
    bad = make_float(1.5);
    CHECK(invoke(api, context, a, "receive_hit", &bad, 1, ret) == GB_ERROR_SCRIPT_EXCEPTION);
    CHECK(g_last.line == 14);
    CHECK(g_last.message.find("expects an integer") != std::string::npos);
    bad = make_float(10.0);
    CHECK(invoke(api, context, a, "receive_hit", &bad, 1, ret) == GB_ERROR_SCRIPT_EXCEPTION);
    bad = make_object();
    CHECK(invoke(api, context, a, "receive_hit", &bad, 1, ret) == GB_ERROR_CAPABILITY_MISSING);
    CHECK(invoke_int(api, context, a, "no_such_method", 1, ret) == GB_ERROR_NOT_FOUND);
    CHECK(invoke(api, context, a, "health", nullptr, 0, ret) == GB_ERROR_NOT_FOUND);
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 30);

    /* 属性写入按 export 默认值的种类检查。宿主写入的整数值浮点数可以存入整数属性。 */
    value = make_string("abc");
    CHECK(api.set_property(context, a, GB_Str{"health", 6}, &value) == GB_ERROR_TYPE_MISMATCH);
    value = make_float(2.5);
    CHECK(api.set_property(context, a, GB_Str{"health", 6}, &value) == GB_ERROR_TYPE_MISMATCH);
    value = make_object();
    CHECK(api.set_property(context, a, GB_Str{"health", 6}, &value) == GB_ERROR_CAPABILITY_MISSING);
    value = make_int(1);
    CHECK(api.set_property(context, a, GB_Str{"unknown", 7}, &value) == GB_ERROR_NOT_FOUND);
    CHECK(api.get_property(context, a, GB_Str{"unknown", 7}, &value) == GB_ERROR_NOT_FOUND);
    value = make_float(5.0);
    CHECK(api.set_property(context, a, GB_Str{"health", 6}, &value) == GB_OK);
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 5);

    /* 字符串按 UTF-8 字节长度往返，包含中文和内嵌零字符。 */
    const std::string title = std::string("骑士\0Knight", 13);
    value = GB_Value{};
    value.type = GB_TYPE_STRING;
    value.data.string = GB_Str{title.c_str(), title.size()};
    CHECK(api.set_property(context, a, GB_Str{"title", 5}, &value) == GB_OK);
    CHECK(api.get_property(context, a, GB_Str{"title", 5}, &value) == GB_OK);
    CHECK(value.type == GB_TYPE_STRING && value.data.string.len == title.size());
    CHECK(value.type == GB_TYPE_STRING && std::memcmp(value.data.string.data, title.data(), title.size()) == 0);

    /* 脚本异常：错误可定位，适配器之后仍可使用。 */
    const GB_ModuleHandle boomer = load(api, context, fixtures, "raises_error.lua");
    CHECK(boomer != 0);
    desc.module = boomer;
    desc.instance = 3;
    void *c = nullptr;
    CHECK(api.create_instance(context, &desc, &c) == GB_OK);
    g_last = Diagnostic{};
    CHECK(invoke(api, context, c, "explode", nullptr, 0, ret) == GB_ERROR_SCRIPT_EXCEPTION);
    CHECK(g_last.language == "lua");
    CHECK(ends_with(g_last.source, "raises_error.lua"));
    CHECK(g_last.type_name == "game.raises_error");
    CHECK(g_last.method == "explode");
    CHECK(g_last.line == 4);
    CHECK(g_last.message.find("boom") != std::string::npos);
    CHECK(invoke(api, context, c, "safe", nullptr, 0, ret) == GB_OK);
    CHECK(ret.type == GB_TYPE_STRING && std::string(ret.data.string.data, ret.data.string.len) == "safe");

    /* 模块加载失败：语法错误和非类模块都带诊断被拒绝。 */
    g_last = Diagnostic{};
    CHECK(load(api, context, fixtures, "broken_syntax.lua") == 0);
    CHECK(ends_with(g_last.source, "broken_syntax.lua"));
    CHECK(g_last.line >= 1);
    g_last = Diagnostic{};
    CHECK(load(api, context, fixtures, "not_a_class.lua") == 0);
    CHECK(g_last.message.find("class()") != std::string::npos);
    {
        GB_ModuleDesc empty{};
        empty.type_key = GB_Str{"game.Empty", 11};
        empty.source_path = GB_Str{"res://scripts/Empty.lua", 23};
        empty.source = GB_Str{"", 0};
        GB_ModuleHandle module = 0;
        CHECK(api.load_module(context, &empty, &module) == GB_ERROR_INVALID_MODULE);
        CHECK(module == 0);
    }

    /* 未知模块不能创建实例。 */
    desc.module = 999;
    void *missing = nullptr;
    CHECK(api.create_instance(context, &desc, &missing) == GB_ERROR_NOT_FOUND);
    CHECK(missing == nullptr);

    /* 释放顺序：仍有实例时拒绝释放，最后一个实例销毁后模块才被清理。 */
    CHECK(api.release_module(context, character) == GB_ERROR_INVALID_ARGUMENT);
    desc.module = character;
    CHECK(api.create_instance(context, &desc, &missing) == GB_ERROR_NOT_FOUND);
    CHECK(invoke_int(api, context, a, "receive_hit", 5, ret) == GB_OK);
    api.destroy_instance(context, b);
    CHECK(get_int(api, context, a, "health", health) == GB_OK);
    CHECK(health == 0);
    api.destroy_instance(context, a);
    api.destroy_instance(context, c);
    CHECK(api.release_module(context, character) == GB_ERROR_NOT_FOUND);
    CHECK(api.release_module(context, boomer) == GB_OK);

    /* 反复创建并销毁 100 次，之后新实例行为正确。 */
    const GB_ModuleHandle again = load(api, context, examples, "Character.lua");
    CHECK(again != 0);
    desc.module = again;
    desc.instance = 1;
    for (int i = 0; i < 100; ++i) {
        void *object = nullptr;
        CHECK(api.create_instance(context, &desc, &object) == GB_OK);
        CHECK(invoke_int(api, context, object, "receive_hit", 1, ret) == GB_OK);
        api.destroy_instance(context, object);
    }
    void *fresh = nullptr;
    CHECK(api.create_instance(context, &desc, &fresh) == GB_OK);
    CHECK(get_int(api, context, fresh, "health", health) == GB_OK);
    CHECK(health == 100);
    api.destroy_instance(context, fresh);
    CHECK(api.release_module(context, again) == GB_OK);

    /* 全部释放后，实例数、模块数和注册表引用数都回到初始化基线。 */
    {
        const GB_RuntimeStats current = stats(api, context);
        CHECK(current.active_instances == 0);
        CHECK(current.loaded_modules == 0);
        CHECK(current.runtime_references == baseline.runtime_references);
        GB_RuntimeStats short_stats{};
        short_stats.struct_size = offsetof(GB_RuntimeStats, vm_memory_bytes);
        CHECK(api.query_stats(context, &short_stats) == GB_ERROR_INVALID_ARGUMENT);
    }

    api.shutdown(context);
    api.shutdown(nullptr);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}

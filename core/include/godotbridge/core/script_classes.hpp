#pragma once

#include "runtime.hpp"
#include "script_instance.hpp"

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/classes/resource_format_saver.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/script_language_extension.hpp>
#include <godot_cpp/classes/script_extension.hpp>

#include <godot_cpp/variant/typed_array.hpp>

#include <vector>

/*
 * Godot 直接接触的 Core 类型。所有逻辑都写在以 LanguageRuntime 为参数的通用类里，
 * 每种语言只需要用 GB_LANGUAGE 宏声明一个脚本子类，提供编译期的类名。
 *
 * 语言对象、加载器和保存器在 Core 启动时就会注册，不论语言插件是否加载成功。
 * 插件缺失时它们保持"未绑定"状态：脚本资源仍然可以识别和保存，并在加载时给出明确错误，
 * 这样编辑器打开场景时不会丢失脚本引用。
 */

namespace gb::core {

struct LanguageSlot;

/*
 * 脚本资源。一份脚本对应一份源码和一组静态声明；运行时模块按需加载，由所有实例共享。
 */
class BridgeScript : public godot::ScriptExtension {
    GDCLASS(BridgeScript, godot::ScriptExtension)

private:
    static void _bind_methods() {}

public:
    BridgeScript();
    ~BridgeScript() override;

    /* 由加载器或语言的 _create_script 调用。runtime 为空表示该语言的插件没有加载。 */
    void bind_language(LanguageRuntime *runtime, const LanguageSlot *slot, const godot::String &path);
    /* 运行时关闭前调用：实例全部失效，脚本此后表现得像插件缺失。 */
    void unbind_language();

    /* 读取源码并扫描公开声明。失败时返回 false，原因写入 error 并保存在脚本中。 */
    bool set_source(const godot::String &source, godot::String &error);

    LanguageRuntime *language() const { return runtime_; }
    const LanguageSlot *slot() const { return slot_; }
    const godot::String &script_path() const { return path_; }
    const Declarations &declarations() const { return declarations_; }
    const godot::String &source_code() const { return source_code_; }
    bool valid() const { return valid_; }
    const godot::String &load_error() const { return load_error_; }
    const PropertyDecl *find_property(const godot::StringName &name) const;
    const MethodDecl *find_method(const godot::StringName &name) const;

    /* 取得或加载运行时模块。模块引用由本脚本持有，在脚本析构或重新加载时释放。 */
    GB_Status acquire_module(Module *&out_module, Diagnostic &out_error) const;
    void release_module(Module *module) const;
    /* 运行时已经释放了模块，脚本只清除记录，不再调用插件。 */
    void forget_module() const;

    /* 创建编辑器占位实例；不创建语言对象，也不执行脚本。 */
    void *create_placeholder(godot::Object *owner) const;

    /* 让所有运行时实例失效。模块释放或运行时关闭之前调用。 */
    void invalidate_instances() const;
    /* 重新扫描声明之后，让仍然存在的实例刷新属性和方法列表。 */
    void refresh_instances() const;

    /* 脚本实例会登记自己，用于 _instance_has 和模块释放。 */
    void register_instance(ScriptInstanceBase *instance) const;
    void unregister_instance(ScriptInstanceBase *instance) const;
    bool has_instance_for(godot::ObjectID owner) const;

    /* --- ScriptExtension 虚函数 --- */
    virtual bool _editor_can_reload_from_file() override;
    virtual void _placeholder_erased(void *p_placeholder) override;
    virtual bool _can_instantiate() const override;
    virtual godot::Ref<godot::Script> _get_base_script() const override;
    virtual godot::StringName _get_global_name() const override;
    virtual bool _inherits_script(const godot::Ref<godot::Script> &p_script) const override;
    virtual godot::StringName _get_instance_base_type() const override;
    virtual void *_instance_create(godot::Object *p_for_object) const override;
    virtual void *_placeholder_instance_create(godot::Object *p_for_object) const override;
    virtual bool _has_source_code() const override;
    virtual godot::String _get_source_code() const override;
    virtual void _set_source_code(const godot::String &p_code) override;
    virtual godot::Error _reload(bool p_keep_state) override;
    virtual godot::StringName _get_doc_class_name() const override;
    virtual godot::TypedArray<godot::Dictionary> _get_documentation() const override;
    virtual godot::String _get_class_icon_path() const override;
    virtual bool _has_method(const godot::StringName &p_method) const override;
    virtual bool _has_static_method(const godot::StringName &p_method) const override;
    virtual godot::Variant _get_script_method_argument_count(const godot::StringName &p_method) const override;
    virtual godot::Dictionary _get_method_info(const godot::StringName &p_method) const override;
    virtual bool _is_tool() const override;
    virtual bool _is_valid() const override;
    virtual bool _is_abstract() const override;
    virtual godot::ScriptLanguage *_get_language() const override;
    virtual bool _has_script_signal(const godot::StringName &p_signal) const override;
    virtual godot::TypedArray<godot::Dictionary> _get_script_signal_list() const override;
    virtual bool _has_property_default_value(const godot::StringName &p_property) const override;
    virtual godot::Variant _get_property_default_value(const godot::StringName &p_property) const override;
    virtual void _update_exports() override;
    virtual godot::TypedArray<godot::Dictionary> _get_script_method_list() const override;
    virtual godot::TypedArray<godot::Dictionary> _get_script_property_list() const override;
    virtual int32_t _get_member_line(const godot::StringName &p_member) const override;
    virtual godot::Dictionary _get_constants() const override;
    virtual godot::TypedArray<godot::StringName> _get_members() const override;
    virtual bool _is_placeholder_fallback_enabled() const override;
    virtual godot::Variant _get_rpc_config() const override;
    virtual bool _instance_has(godot::Object *p_object) const override;

private:
    /* 插件缺失时写入 load_error_ 的说明。 */
    godot::String unavailable_message() const;
    LanguageRuntime *runtime_ = nullptr;
    const LanguageSlot *slot_ = nullptr;
    godot::String path_;
    godot::String source_code_;
    mutable godot::String load_error_;
    Declarations declarations_;
    godot::Ref<godot::Script> base_script_;
    mutable Module *module_ = nullptr; /* 运行时模块，可能已释放 */
    bool valid_ = false;
    mutable std::vector<ScriptInstanceBase *> instances_;
};

/*
 * 脚本语言实例。每种语言一个对象，注册到 Engine 后由 Core 持有引用。
 * 插件缺失时 runtime_ 为空，语言仍然存在，用于识别脚本资源和报告错误。
 */
class BridgeLanguage : public godot::ScriptLanguageExtension {
    GDCLASS(BridgeLanguage, godot::ScriptLanguageExtension)

private:
    static void _bind_methods() {}

public:
    void bind(const LanguageSlot *slot, LanguageRuntime *runtime);
    const LanguageSlot *slot() const { return slot_; }
    LanguageRuntime *runtime() const { return runtime_; }

    virtual godot::String _get_name() const override;
    /* Godot 4.8 在注册语言时调用 _init，在关闭时调用 _finish；godot-cpp 要求二者必须被覆盖。 */
    virtual void _init() override;
    virtual void _finish() override;
    virtual godot::String _get_type() const override;
    virtual godot::String _get_extension() const override;
    virtual godot::PackedStringArray _get_recognized_extensions() const override;
    virtual godot::PackedStringArray _get_reserved_words() const override;
    virtual bool _is_control_flow_keyword(const godot::String &p_keyword) const override;
    virtual godot::PackedStringArray _get_comment_delimiters() const override;
    virtual godot::PackedStringArray _get_string_delimiters() const override;
    virtual godot::Ref<godot::Script> _make_template(const godot::String &p_template, const godot::String &p_class_name,
        const godot::String &p_base_class_name) const override;
    virtual godot::TypedArray<godot::Dictionary> _get_built_in_templates(const godot::StringName &p_object) const override;
    virtual bool _is_using_templates() override;
    virtual godot::Dictionary _validate(const godot::String &p_script, const godot::String &p_path, bool p_validate_functions,
        bool p_validate_errors, bool p_validate_warnings, bool p_validate_safe_lines) const override;
    virtual godot::String _validate_path(const godot::String &p_path) const override;
    virtual godot::Object *_create_script() const override;
    virtual bool _has_named_classes() const override;
    virtual bool _supports_builtin_mode() const override;
    virtual bool _supports_documentation() const override;
    virtual bool _can_inherit_from_file() const override;
    virtual int32_t _find_function(const godot::String &p_function, const godot::String &p_code) const override;
    virtual godot::String _make_function(const godot::String &p_class_name, const godot::String &p_function_name,
        const godot::PackedStringArray &p_function_args) const override;
    virtual bool _can_make_function() const override;
    virtual godot::Error _open_in_external_editor(const godot::Ref<godot::Script> &p_script, int32_t p_line,
        int32_t p_column) override;
    virtual bool _overrides_external_editor() override;
    virtual godot::ScriptLanguage::ScriptNameCasing _preferred_file_name_casing() const override;
    virtual godot::Dictionary _complete_code(const godot::String &p_code, const godot::String &p_path,
        godot::Object *p_owner) const override;
    virtual godot::Dictionary _lookup_code(const godot::String &p_code, const godot::String &p_symbol,
        const godot::String &p_path, godot::Object *p_owner) const override;
    virtual godot::String _auto_indent_code(const godot::String &p_code, int32_t p_from_line,
        int32_t p_to_line) const override;
    virtual void _add_global_constant(const godot::StringName &p_name, const godot::Variant &p_value) override;
    virtual void _add_named_global_constant(const godot::StringName &p_name, const godot::Variant &p_value) override;
    virtual void _remove_named_global_constant(const godot::StringName &p_name) override;
    virtual void _thread_enter() override;
    virtual void _thread_exit() override;
    virtual godot::String _debug_get_error() const override;
    virtual int32_t _debug_get_stack_level_count() const override;
    virtual int32_t _debug_get_stack_level_line(int32_t p_level) const override;
    virtual godot::String _debug_get_stack_level_function(int32_t p_level) const override;
    virtual godot::String _debug_get_stack_level_source(int32_t p_level) const override;
    virtual godot::Dictionary _debug_get_stack_level_locals(int32_t p_level, int32_t p_max_subitems,
        int32_t p_max_depth) override;
    virtual godot::Dictionary _debug_get_stack_level_members(int32_t p_level, int32_t p_max_subitems,
        int32_t p_max_depth) override;
    virtual void *_debug_get_stack_level_instance(int32_t p_level) override;
    virtual godot::Dictionary _debug_get_globals(int32_t p_max_subitems, int32_t p_max_depth) override;
    virtual godot::String _debug_parse_stack_level_expression(int32_t p_level, const godot::String &p_expression,
        int32_t p_max_subitems, int32_t p_max_depth) override;
    virtual godot::TypedArray<godot::Dictionary> _debug_get_current_stack_info() override;
    virtual void _reload_all_scripts() override;
    virtual void _reload_scripts(const godot::Array &p_scripts, bool p_soft_reload) override;
    virtual void _reload_tool_script(const godot::Ref<godot::Script> &p_script, bool p_soft_reload) override;
    virtual godot::TypedArray<godot::Dictionary> _get_public_functions() const override;
    virtual godot::Dictionary _get_public_constants() const override;
    virtual godot::TypedArray<godot::Dictionary> _get_public_annotations() const override;
    virtual void _profiling_start() override;
    virtual void _profiling_stop() override;
    virtual void _profiling_set_save_native_calls(bool p_enable) override;
    virtual int32_t _profiling_get_accumulated_data(godot::ScriptLanguageExtensionProfilingInfo *p_info_array,
        int32_t p_info_max) override;
    virtual int32_t _profiling_get_frame_data(godot::ScriptLanguageExtensionProfilingInfo *p_info_array,
        int32_t p_info_max) override;
    virtual void _frame() override;
    virtual bool _handles_global_class_type(const godot::String &p_type) const override;
    virtual godot::Dictionary _get_global_class_name(const godot::String &p_path) const override;

private:
    const LanguageSlot *slot_ = nullptr;
    LanguageRuntime *runtime_ = nullptr;
};

/* 脚本资源的加载器，只处理本语言扩展名且位于约定脚本目录的文件。 */
class BridgeScriptLoader : public godot::ResourceFormatLoader {
    GDCLASS(BridgeScriptLoader, godot::ResourceFormatLoader)

private:
    static void _bind_methods() {}

public:
    void bind(const LanguageSlot *slot, LanguageRuntime *runtime);
    const LanguageSlot *slot() const { return slot_; }
    LanguageRuntime *runtime() const { return runtime_; }

    virtual godot::PackedStringArray _get_recognized_extensions() const override;
    virtual bool _recognize_path(const godot::String &p_path, const godot::StringName &p_type) const override;
    virtual bool _handles_type(const godot::StringName &p_type) const override;
    virtual godot::String _get_resource_type(const godot::String &p_path) const override;
    virtual bool _exists(const godot::String &p_path) const override;
    virtual godot::PackedStringArray _get_classes_used(const godot::String &p_path) const override;
    virtual godot::Variant _load(const godot::String &p_path, const godot::String &p_original_path, bool p_use_sub_threads,
        int32_t p_cache_mode) const override;

    /* 读取源码并创建脚本资源。加载器、_reload 和 BridgeCore 共用。 */
    godot::Ref<BridgeScript> load_script(const godot::String &path, godot::String &error) const;

private:
    const LanguageSlot *slot_ = nullptr;
    LanguageRuntime *runtime_ = nullptr;
};

/* 脚本资源的保存器，把源码文本写回文件。 */
class BridgeScriptSaver : public godot::ResourceFormatSaver {
    GDCLASS(BridgeScriptSaver, godot::ResourceFormatSaver)

private:
    static void _bind_methods() {}

public:
    void bind(const LanguageSlot *slot, LanguageRuntime *runtime);

    virtual godot::Error _save(const godot::Ref<godot::Resource> &p_resource, const godot::String &p_path,
        uint32_t p_flags) override;
    virtual bool _recognize(const godot::Ref<godot::Resource> &p_resource) const override;
    virtual godot::PackedStringArray _get_recognized_extensions(const godot::Ref<godot::Resource> &p_resource) const override;

private:
    const LanguageSlot *slot_ = nullptr;
    LanguageRuntime *runtime_ = nullptr;
};

/*
 * 一种语言在 Core 中的编译期描述。语言插件只能使用这里登记的语言 id，
 * 插件清单中的 script_type 必须与脚本类名一致，这样脚本资源的类名在编译期确定，
 * 而运行期行为全部由 LanguageRuntime 提供。结构中只有静态存储期的纯数据，
 * 不能包含任何 Godot 类型，因为它在引擎初始化之前就存在。
 */
struct LanguageSlot {
    const char *id;
    const char *display_name;
    const char *script_type; /* 同时是注册到 ClassDB 的脚本类名 */
    const char *extension; /* 不带点 */
    void (*register_script_class)();
    godot::Ref<godot::Script> (*create_script)(LanguageRuntime *runtime, const godot::String &path);
};

/* 登记的全部语言。元素指向编译期槽位，地址在进程内保持不变。 */
const std::vector<const LanguageSlot *> &language_slots();
const LanguageSlot *find_language_slot(const godot::String &id);

/*
 * 一种语言向 Godot 注册的对象。Core 启动时为每个槽位创建，插件加载后把运行时绑定进来。
 */
struct LanguageRegistration {
    const LanguageSlot *slot = nullptr;
    /* ScriptLanguage 是普通 Object，不是 RefCounted；由 Core 创建并在撤销注册后删除。 */
    BridgeLanguage *language = nullptr;
    godot::Ref<BridgeScriptLoader> loader;
    godot::Ref<BridgeScriptSaver> saver;
    bool registered = false;
    bool failed = false;
};

std::vector<LanguageRegistration> &language_registrations();
LanguageRegistration *find_registration(const godot::String &id);

/* 向 ClassDB 登记通用类和每种语言的脚本类。在 Core 初始化时调用一次。 */
void register_language_classes();

/* 创建语言、加载器和保存器并注册到 Engine、ResourceLoader、ResourceSaver。
 * 任一步失败都会撤销之前完成的注册，返回 false 并把原因写入 error。 */
bool register_language_objects(LanguageRegistration &registration, godot::String &error);
/* 插件加载成功后，让语言对象和加载器开始使用该运行时。 */
void bind_language_runtime(LanguageRegistration &registration, LanguageRuntime *runtime);
void unbind_language_runtime(LanguageRegistration &registration);
void unregister_language_objects(LanguageRegistration &registration);

namespace detail {
/* GB_LANGUAGE 使用：向 ClassDB 登记一种语言的脚本类。 */
template <typename T>
void register_script_class()
{
    godot::ClassDB::register_class<T>();
}
} // namespace detail

} // namespace gb::core

/*
 * 声明一种语言的脚本类和槽位。新语言只需在 core/src/script/language_slots.inc 中增加一行：
 *   GB_LANGUAGE(BridgeLuaScript, "lua", "Bridge Lua", "lua")
 * 参数依次是脚本类名（同时是插件清单中的 script_type）、语言 id、显示名和主扩展名。
 * 槽位只包含常量数据和函数指针，静态初始化不依赖 Godot。
 */
#define GB_LANGUAGE(ScriptClass, language_id, display, file_extension)                                                 \
    class ScriptClass : public ::gb::core::BridgeScript {                                                              \
        GDCLASS(ScriptClass, ::gb::core::BridgeScript)                                                                 \
    private:                                                                                                           \
        static void _bind_methods() {}                                                                                 \
    };                                                                                                                 \
    static const ::gb::core::LanguageSlot &ScriptClass##_slot();                                                           \
    static ::godot::Ref<::godot::Script> ScriptClass##_create(::gb::core::LanguageRuntime *runtime,                     \
                                                             const ::godot::String &path)                               \
    {                                                                                                                  \
        ::godot::Ref<ScriptClass> script;                                                                              \
        script.instantiate();                                                                                          \
        script->bind_language(runtime, &ScriptClass##_slot(), path);                                                   \
        return script;                                                                                                 \
    }                                                                                                                  \
    static const ::gb::core::LanguageSlot ScriptClass##_slot_data = {                                                  \
        language_id, display, #ScriptClass, file_extension,                                                            \
        &::gb::core::detail::register_script_class<ScriptClass>,                                                       \
        &ScriptClass##_create,                                                                                         \
    };                                                                                                                 \
    static const ::gb::core::LanguageSlot &ScriptClass##_slot() { return ScriptClass##_slot_data; }

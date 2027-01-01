#include "godotbridge/core/script_classes.hpp"

#include "godotbridge/core/script_instance.hpp"
#include "godotbridge/core/text_file.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>

namespace gb::core {

namespace detail {
/* 语言槽位：每种语言的脚本类、创建函数和槽位结构都在这里声明。 */
#include "language_slots.inc"
} // namespace detail

namespace {

/* 只包含指针，静态初始化不依赖 Godot。 */
#undef GB_LANGUAGE
#define GB_LANGUAGE(ScriptClass, language_id, display, file_extension) &::gb::core::detail::ScriptClass##_slot(),
const LanguageSlot *const kSlotPointers[] = {
#include "language_slots.inc"
};

godot::Dictionary variant_info_dictionary(godot::Variant::Type type)
{
    godot::Dictionary info;
    info["name"] = godot::String();
    info["type"] = static_cast<int64_t>(type);
    info["class_name"] = godot::StringName();
    info["hint"] = static_cast<int64_t>(godot::PROPERTY_HINT_NONE);
    info["hint_string"] = godot::String();
    info["usage"] = static_cast<int64_t>(godot::PROPERTY_USAGE_DEFAULT);
    return info;
}

godot::Dictionary property_dictionary(const PropertyDecl &property)
{
    godot::Dictionary info = variant_info_dictionary(static_cast<godot::Variant::Type>(property.type()));
    info["name"] = property.name;
    if (property.type() == GDEXTENSION_VARIANT_TYPE_OBJECT) {
        info["class_name"] = godot::StringName("Resource");
        info["hint"] = int64_t(godot::PROPERTY_HINT_RESOURCE_TYPE);
        info["hint_string"] = "Resource";
    }
    info["usage"] = static_cast<int64_t>(godot::PROPERTY_USAGE_DEFAULT | godot::PROPERTY_USAGE_SCRIPT_VARIABLE);
    return info;
}

godot::Dictionary method_dictionary(const MethodDecl &method)
{
    godot::Dictionary info;
    info["name"] = method.name;
    godot::Array arguments;
    for (int i = 0; i < method.parameter_count; ++i) {
        godot::Dictionary argument = variant_info_dictionary(godot::Variant::NIL);
        argument["name"] = method.parameters.empty() ? "arg" + godot::String::num_int64(i) : method.parameters[i];
        argument["usage"] = int64_t(godot::PROPERTY_USAGE_DEFAULT | godot::PROPERTY_USAGE_NIL_IS_VARIANT);
        arguments.push_back(argument);
    }
    info["args"] = arguments;
    info["default_args"] = godot::Array();
    info["return"] = variant_info_dictionary(godot::Variant::NIL);
    info["flags"] = static_cast<int64_t>(godot::METHOD_FLAG_NORMAL);
    info["id"] = static_cast<int64_t>(0);
    return info;
}

godot::String quoted(const godot::String &text)
{
    return "'" + text + "'";
}

/* 新建脚本的默认模板。_CLASS_ 由 _make_template 替换；_BASE_ 和 _TS_ 是引擎模板通用的占位符。 */
const char *const kDefaultTemplate = "local _CLASS_ = class(\"_CLASS_\")\n\nfunction _CLASS_:_ready()\nend\n\nreturn _CLASS_\n";

/*
 * 新建脚本的类名来自文件名，而 Lua 变量名只能由 ASCII 字母、数字和下划线组成，且不能是关键字。
 * 这里把文件名转换成可以作为类变量的标识符，保证生成的脚本可以被扫描和加载。
 */
godot::String template_identifier(const godot::String &class_name)
{
    godot::String identifier;
    for (int64_t i = 0; i < class_name.length(); ++i) {
        const char32_t c = class_name[i];
        const bool letter = (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z');
        const bool digit = c >= U'0' && c <= U'9';
        /* 数字只能出现在标识符中间，文件名开头的数字替换成下划线。 */
        const bool allowed = letter || c == U'_' || (digit && !identifier.is_empty());
        identifier += allowed ? c : U'_';
    }
    if (identifier.is_empty()) {
        identifier = "NewScript";
    }
    static const char *const kKeywords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function",
        "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    for (const char *keyword : kKeywords) {
        if (identifier == godot::String(keyword)) {
            identifier += "_";
            break;
        }
    }
    return identifier;
}

/* 当前语言对象；即使插件缺失也返回槽位登记的对象，避免引擎访问空的语言指针。 */
BridgeLanguage *language_for(const LanguageSlot *slot)
{
    if (slot == nullptr) {
        return nullptr;
    }
    LanguageRegistration *registration = find_registration(godot::String(slot->id));
    return registration != nullptr ? registration->language : nullptr;
}

} // namespace

/* ---------------------------------------------------------------- 语言槽位 */

const std::vector<const LanguageSlot *> &language_slots()
{
    static const std::vector<const LanguageSlot *> slots = [] {
        std::vector<const LanguageSlot *> result;
        for (const LanguageSlot *slot : kSlotPointers) {
            result.push_back(slot);
        }
        return result;
    }();
    return slots;
}

const LanguageSlot *find_language_slot(const godot::String &id)
{
    for (const LanguageSlot *slot : language_slots()) {
        if (id == godot::String(slot->id)) {
            return slot;
        }
    }
    return nullptr;
}

std::vector<LanguageRegistration> &language_registrations()
{
    /* The entries contain godot::Ref values. Keep the container itself alive
     * past DLL static destruction, while shutdown clears the refs while Godot
     * is still alive. */
    static auto *registrations = new std::vector<LanguageRegistration>();
    if (registrations->size() != language_slots().size()) {
        registrations->clear();
        for (const LanguageSlot *slot : language_slots()) {
            registrations->push_back(LanguageRegistration{slot});
        }
    }
    return *registrations;
}

LanguageRegistration *find_registration(const godot::String &id)
{
    for (LanguageRegistration &registration : language_registrations()) {
        if (registration.slot != nullptr && id == godot::String(registration.slot->id)) {
            return &registration;
        }
    }
    return nullptr;
}

void register_language_classes()
{
    godot::ClassDB::register_class<BridgeScript>();
    godot::ClassDB::register_class<BridgeLanguage>();
    godot::ClassDB::register_class<BridgeScriptLoader>();
    godot::ClassDB::register_class<BridgeScriptSaver>();
    for (const LanguageSlot *slot : language_slots()) {
        slot->register_script_class();
    }
}

bool register_language_objects(LanguageRegistration &registration, godot::String &error)
{
    error = godot::String();
    if (registration.registered) {
        return true;
    }
    const LanguageSlot *slot = registration.slot;
    if (slot == nullptr) {
        error = "Language registration has no slot.";
        return false;
    }

    BridgeLanguage *language = memnew(BridgeLanguage);
    language->bind(slot, nullptr);
    godot::Ref<BridgeScriptLoader> loader;
    loader.instantiate();
    loader->bind(slot, nullptr);
    godot::Ref<BridgeScriptSaver> saver;
    saver.instantiate();
    saver->bind(slot, nullptr);

    /* 4.8 的注册会检查重复的语言名、类型和扩展名，冲突时返回 ERR_ALREADY_EXISTS 且不注册。 */
    const godot::Error result = godot::Engine::get_singleton()->register_script_language(language);
    if (result != godot::OK) {
        memdelete(language);
        error = "Cannot register script language '" + godot::String(slot->display_name) + "' (type '" +
                godot::String(slot->script_type) + "', extension ." + godot::String(slot->extension) +
                "): another script language already uses this name, type or extension (error " +
                godot::String::num_int64(static_cast<int64_t>(result)) +
                "). Scripts of this language are disabled until the conflict is resolved; Core and other languages keep "
                "working.";
        registration.failed = true;
        return false;
    }

    godot::ResourceLoader::get_singleton()->add_resource_format_loader(loader);
    godot::ResourceSaver::get_singleton()->add_resource_format_saver(saver);

    registration.language = language;
    registration.loader = loader;
    registration.saver = saver;
    registration.registered = true;
    registration.failed = false;
    return true;
}

void bind_language_runtime(LanguageRegistration &registration, LanguageRuntime *runtime)
{
    if (!registration.registered || registration.slot == nullptr) {
        return;
    }
    registration.language->bind(registration.slot, runtime);
    registration.loader->bind(registration.slot, runtime);
    registration.saver->bind(registration.slot, runtime);
    if (runtime != nullptr) {
        runtime->set_language_object(registration.language);
        runtime->set_resource_handlers(registration.loader, registration.saver);
    }
}

void unbind_language_runtime(LanguageRegistration &registration)
{
    bind_language_runtime(registration, nullptr);
}

void unregister_language_objects(LanguageRegistration &registration)
{
    if (!registration.registered) {
        return;
    }
    if (registration.loader.is_valid()) {
        godot::ResourceLoader::get_singleton()->remove_resource_format_loader(registration.loader);
    }
    if (registration.saver.is_valid()) {
        godot::ResourceSaver::get_singleton()->remove_resource_format_saver(registration.saver);
    }
    if (registration.language != nullptr) {
        godot::Engine::get_singleton()->unregister_script_language(registration.language);
        if (LanguageRuntime *runtime = registration.language->runtime()) {
            runtime->set_language_object(nullptr);
            runtime->set_resource_handlers({}, {});
        }
        /* 引擎不再引用该语言对象之后才删除它。 */
        memdelete(registration.language);
    }
    registration.language = nullptr;
    registration.loader = godot::Ref<BridgeScriptLoader>();
    registration.saver = godot::Ref<BridgeScriptSaver>();
    registration.registered = false;
}

/* ---------------------------------------------------------------- BridgeScript */

BridgeScript::BridgeScript() = default;

BridgeScript::~BridgeScript()
{
    /* 正常情况下实例先于脚本销毁；这里保证脚本析构时不会留下插件对象。 */
    invalidate_instances();
    if (runtime_ != nullptr) {
        if (module_ != nullptr) {
            runtime_->release_module(module_);
        }
        runtime_->unregister_script(this);
        runtime_ = nullptr;
    }
    module_ = nullptr;
}

void BridgeScript::bind_language(LanguageRuntime *runtime, const LanguageSlot *slot, const godot::String &path)
{
    runtime_ = runtime;
    slot_ = slot;
    path_ = path;
    if (runtime_ != nullptr) {
        runtime_->register_script(this);
    }
}

void BridgeScript::unbind_language()
{
    invalidate_instances();
    /* 模块由运行时释放，脚本只清除记录。 */
    module_ = nullptr;
    if (runtime_ != nullptr) {
        runtime_->unregister_script(this);
    }
    runtime_ = nullptr;
    if (valid_) {
        valid_ = false;
        load_error_ = unavailable_message();
    }
}

godot::String BridgeScript::unavailable_message() const
{
    const godot::String display = slot_ != nullptr ? godot::String(slot_->display_name) : godot::String("unknown");
    const godot::String id = slot_ != nullptr ? godot::String(slot_->id) : godot::String("?");
    return "Language plugin '" + display + "' (" + id + ") is not loaded, so " + quoted(path_) +
           " cannot be compiled. Check the GodotBridge startup messages for the missing file.";
}

bool BridgeScript::set_source(const godot::String &source, godot::String &error)
{
    source_code_ = source;
    load_error_ = godot::String();
    declarations_ = Declarations{};
    base_script_.unref();
    valid_ = false;

    if (runtime_ == nullptr) {
        error = unavailable_message();
        load_error_ = error;
        return false;
    }

    Declarations scanned;
    const GB_Status status = runtime_->scan_source(path_, source, scanned);
    if (status == GB_ERROR_CAPABILITY_MISSING) {
        /* 插件不支持静态扫描：运行时实例仍然可用，只是编辑器无法显示导出属性。 */
        declarations_.type_name = script_path::file_stem(path_);
        valid_ = true;
        return true;
    }
    if (status != GB_OK) {
        error = scanned.error.is_empty() ? godot::String(status_name(status)) : scanned.error;
        load_error_ = error;
        return false;
    }
    if (!scanned.base_script.is_empty()) {
        godot::String path = scanned.base_script;
        if (!path.begins_with("res://")) path = "res://" + path.replace(".", "/") + "." + runtime_->extension();
        if (path == path_ || path.contains("..") || path.contains("\\") ||
            path.get_extension() != runtime_->extension()) {
            error = load_error_ = "Invalid base script " + quoted(path);
            return false;
        }
        godot::Ref<BridgeScript> base = godot::ResourceLoader::get_singleton()->load(path);
        if (base.is_null() || !base->valid() || base->declarations().type_name.is_empty() ||
            base.ptr() == this || base->_inherits_script(godot::Ref<godot::Script>(this))) {
            error = load_error_ = "Invalid or cyclic base script " + quoted(path);
            return false;
        }
        base_script_ = base;
        const auto &parent = base->declarations();
        scanned.native_base = parent.native_base;
        const auto inherit = [](auto &members, const auto &base_members) {
            for (const auto &entry : base_members) {
                if (std::none_of(members.begin(), members.end(), [&](const auto &m) { return m.name == entry.name; }))
                    members.push_back(entry);
            }
        };
        inherit(scanned.properties, parent.properties);
        inherit(scanned.methods, parent.methods);
        inherit(scanned.signals, parent.signals);
    }
    if (scanned.native_base != "Node" && !godot::ClassDB::is_parent_class(scanned.native_base, "Node")) {
        error = load_error_ = "Expected a native Node base, got " + quoted(scanned.native_base);
        return false;
    }
    declarations_ = std::move(scanned);
    valid_ = true;
    return true;
}

const PropertyDecl *BridgeScript::find_property(const godot::StringName &name) const
{
    return declarations_.find_property(godot::String(name));
}

const MethodDecl *BridgeScript::find_method(const godot::StringName &name) const
{
    return declarations_.find_method(godot::String(name));
}

GB_Status BridgeScript::acquire_module(Module *&out_module, Diagnostic &out_error) const
{
    out_module = nullptr;
    out_error = Diagnostic{};
    if (runtime_ == nullptr) {
        out_error.source = path_;
        out_error.message = unavailable_message();
        return GB_ERROR_CAPABILITY_MISSING;
    }
    if (module_ != nullptr) {
        if (!module_->released) {
            out_module = module_;
            return GB_OK;
        }
        module_ = nullptr;
    }

    Module *module = nullptr;
    const GB_Status status = runtime_->acquire_module(path_, source_code_, declarations_.type_name, module, out_error);
    if (status != GB_OK) {
        return status;
    }
    module_ = module;
    out_module = module;
    return GB_OK;
}

void BridgeScript::release_module(Module *module) const
{
    if (module == nullptr || module != module_) {
        return;
    }
    module_ = nullptr;
    if (runtime_ != nullptr) {
        runtime_->release_module(module);
    }
}

void BridgeScript::forget_module() const
{
    module_ = nullptr;
}

void *BridgeScript::create_placeholder(godot::Object *owner) const
{
    return BridgePlaceholderInstance::create(runtime_, godot::Ref<BridgeScript>(const_cast<BridgeScript *>(this)), owner);
}

void BridgeScript::invalidate_instances() const
{
    /* invalidate 会把自己从列表中移除，因此在副本上遍历。 */
    const std::vector<ScriptInstanceBase *> alive = instances_;
    for (ScriptInstanceBase *instance : alive) {
        instance->invalidate();
    }
    instances_.clear();
}

void BridgeScript::refresh_instances() const
{
    for (ScriptInstanceBase *instance : instances_) {
        instance->refresh_declarations();
    }
}

void BridgeScript::register_instance(ScriptInstanceBase *instance) const
{
    if (instance != nullptr && std::find(instances_.begin(), instances_.end(), instance) == instances_.end()) {
        instances_.push_back(instance);
    }
}

void BridgeScript::unregister_instance(ScriptInstanceBase *instance) const
{
    instances_.erase(std::remove(instances_.begin(), instances_.end(), instance), instances_.end());
}

bool BridgeScript::has_instance_for(godot::ObjectID owner) const
{
    for (const ScriptInstanceBase *instance : instances_) {
        if (instance->owner_id() == owner) {
            return true;
        }
    }
    return false;
}

/* --- ScriptExtension 虚函数 --- */

bool BridgeScript::_editor_can_reload_from_file()
{
    return true;
}

void BridgeScript::_placeholder_erased(void * /*p_placeholder*/) {}

bool BridgeScript::_can_instantiate() const
{
    if (!valid_ || runtime_ == nullptr || declarations_.type_name.is_empty()) {
        return false;
    }
    /* 普通脚本在编辑器中不运行游戏逻辑，编辑器会改为创建占位实例。 */
    return !godot::Engine::get_singleton()->is_editor_hint();
}

godot::Ref<godot::Script> BridgeScript::_get_base_script() const
{
    return base_script_;
}

godot::StringName BridgeScript::_get_global_name() const
{
    return godot::StringName();
}

bool BridgeScript::_inherits_script(const godot::Ref<godot::Script> &p_script) const
{
    for (auto base = base_script_; base.is_valid(); base = base->get_base_script()) {
        if (base == p_script) return true;
    }
    return false;
}

godot::StringName BridgeScript::_get_instance_base_type() const
{
    return declarations_.native_base;
}

void *BridgeScript::_instance_create(godot::Object *p_for_object) const
{
    godot::String error;
    void *instance = BridgeScriptInstance::create(runtime_, godot::Ref<BridgeScript>(const_cast<BridgeScript *>(this)),
        p_for_object, error);
    if (instance == nullptr) {
        load_error_ = error;
    }
    return instance;
}

void *BridgeScript::_placeholder_instance_create(godot::Object *p_for_object) const
{
    return create_placeholder(p_for_object);
}

bool BridgeScript::_has_source_code() const
{
    return !source_code_.is_empty();
}

godot::String BridgeScript::_get_source_code() const
{
    return source_code_;
}

void BridgeScript::_set_source_code(const godot::String &p_code)
{
    source_code_ = p_code;
}

godot::Error BridgeScript::_reload(bool /*p_keep_state*/)
{
    /* 源码变化后旧模块不再使用：先让使用它的实例失效，再释放模块。运行中的脚本需要重新挂载。 */
    const bool source_changed = module_ != nullptr && module_->source != source_code_;
    godot::String error;
    if (!set_source(source_code_, error)) {
        ERR_PRINT("[GodotBridge] " + error);
        return godot::FAILED;
    }
    if (source_changed) {
        invalidate_instances();
        release_module(module_);
    }
    refresh_instances();
    return godot::OK;
}

godot::StringName BridgeScript::_get_doc_class_name() const
{
    return godot::StringName();
}

godot::TypedArray<godot::Dictionary> BridgeScript::_get_documentation() const
{
    return {};
}

godot::String BridgeScript::_get_class_icon_path() const
{
    return godot::String();
}

bool BridgeScript::_has_method(const godot::StringName &p_method) const
{
    return find_method(p_method) != nullptr;
}

bool BridgeScript::_has_static_method(const godot::StringName & /*p_method*/) const
{
    return false;
}

godot::Variant BridgeScript::_get_script_method_argument_count(const godot::StringName &p_method) const
{
    const MethodDecl *decl = find_method(p_method);
    if (decl == nullptr || decl->parameter_count < 0) {
        return godot::Variant(static_cast<int64_t>(-1));
    }
    return godot::Variant(static_cast<int64_t>(decl->parameter_count));
}

godot::Dictionary BridgeScript::_get_method_info(const godot::StringName &p_method) const
{
    const MethodDecl *decl = find_method(p_method);
    return decl != nullptr ? method_dictionary(*decl) : godot::Dictionary();
}

bool BridgeScript::_is_tool() const
{
    return false;
}

bool BridgeScript::_is_valid() const
{
    return valid_;
}

bool BridgeScript::_is_abstract() const
{
    return false;
}

godot::ScriptLanguage *BridgeScript::_get_language() const
{
    if (runtime_ != nullptr && runtime_->language_object() != nullptr) {
        return static_cast<godot::ScriptLanguage *>(runtime_->language_object());
    }
    return static_cast<godot::ScriptLanguage *>(language_for(slot_));
}

bool BridgeScript::_has_script_signal(const godot::StringName &p_signal) const
{
    return std::any_of(declarations_.signals.begin(), declarations_.signals.end(),
        [&](const auto &signal) { return signal.name == godot::String(p_signal); });
}

godot::TypedArray<godot::Dictionary> BridgeScript::_get_script_signal_list() const
{
    godot::TypedArray<godot::Dictionary> result;
    for (const auto &signal : declarations_.signals) result.push_back(method_dictionary(signal));
    return result;
}

bool BridgeScript::_has_property_default_value(const godot::StringName &p_property) const
{
    return find_property(p_property) != nullptr;
}

godot::Variant BridgeScript::_get_property_default_value(const godot::StringName &p_property) const
{
    const PropertyDecl *decl = find_property(p_property);
    return decl != nullptr ? decl->default_variant() : godot::Variant();
}

void BridgeScript::_update_exports()
{
    refresh_instances();
}

godot::TypedArray<godot::Dictionary> BridgeScript::_get_script_method_list() const
{
    godot::TypedArray<godot::Dictionary> result;
    for (const MethodDecl &method : declarations_.methods) {
        result.push_back(method_dictionary(method));
    }
    return result;
}

godot::TypedArray<godot::Dictionary> BridgeScript::_get_script_property_list() const
{
    godot::TypedArray<godot::Dictionary> result;
    for (const PropertyDecl &property : declarations_.properties) {
        result.push_back(property_dictionary(property));
    }
    return result;
}

int32_t BridgeScript::_get_member_line(const godot::StringName &p_member) const
{
    for (const auto &signal : declarations_.signals) {
        if (signal.name == godot::String(p_member)) return signal.line;
    }
    const PropertyDecl *property = find_property(p_member);
    if (property != nullptr) {
        return property->line;
    }
    const MethodDecl *method = find_method(p_member);
    return method != nullptr ? method->line : -1;
}

godot::Dictionary BridgeScript::_get_constants() const
{
    return godot::Dictionary();
}

godot::TypedArray<godot::StringName> BridgeScript::_get_members() const
{
    return godot::TypedArray<godot::StringName>();
}

bool BridgeScript::_is_placeholder_fallback_enabled() const
{
    return false;
}

godot::Variant BridgeScript::_get_rpc_config() const
{
    return godot::Variant();
}

bool BridgeScript::_instance_has(godot::Object *p_object) const
{
    return p_object != nullptr && has_instance_for(godot::ObjectID(p_object->get_instance_id()));
}

/* ---------------------------------------------------------------- BridgeLanguage */

void BridgeLanguage::bind(const LanguageSlot *slot, LanguageRuntime *runtime)
{
    slot_ = slot;
    runtime_ = runtime;
}

godot::String BridgeLanguage::_get_name() const
{
    return slot_ != nullptr ? godot::String(slot_->display_name) : godot::String("Bridge");
}

void BridgeLanguage::_init()
{
    /* 注册由 Core 在 startup 中完成，这里没有额外初始化。 */
}

void BridgeLanguage::_finish()
{
}

godot::String BridgeLanguage::_get_type() const
{
    return slot_ != nullptr ? godot::String(slot_->script_type) : godot::String();
}

godot::String BridgeLanguage::_get_extension() const
{
    return slot_ != nullptr ? godot::String(slot_->extension) : godot::String();
}

godot::PackedStringArray BridgeLanguage::_get_recognized_extensions() const
{
    godot::PackedStringArray extensions;
    if (slot_ != nullptr) {
        extensions.append(godot::String(slot_->extension));
    }
    return extensions;
}

godot::PackedStringArray BridgeLanguage::_get_reserved_words() const
{
    /* 语法细节由语言插件决定，Core 不内置任何语言的语法。 */
    return godot::PackedStringArray();
}

bool BridgeLanguage::_is_control_flow_keyword(const godot::String & /*p_keyword*/) const
{
    return false;
}

godot::PackedStringArray BridgeLanguage::_get_comment_delimiters() const
{
    return godot::PackedStringArray();
}

godot::PackedStringArray BridgeLanguage::_get_string_delimiters() const
{
    return godot::PackedStringArray();
}

godot::Ref<godot::Script> BridgeLanguage::_make_template(const godot::String &p_template,
    const godot::String &p_class_name, const godot::String &p_base_class_name) const
{
    /*
     * 引擎在返回之后直接使用脚本（set_path、保存、打开编辑器），不检查空值，所以这里始终返回脚本。
     * p_template 是 _get_built_in_templates 给出的内容或用户的模板文件；关闭“使用模板”时引擎传入空字符串。
     * 扫描失败时返回带加载错误的脚本：文件仍然会被写出来，错误显示在编辑器中，而不是让编辑器崩溃。
     */
    if (slot_ == nullptr) {
        ERR_PRINT("[GodotBridge] Cannot create a script template: the language has no slot.");
        return godot::Ref<godot::Script>();
    }
    godot::String text = p_template.strip_edges().is_empty() ? godot::String(kDefaultTemplate) : p_template;
    text = text.replace("_TS_", godot::String())
               .replace("_BASE_", p_base_class_name)
               .replace("_CLASS_", template_identifier(p_class_name));
    godot::Ref<godot::Script> script = slot_->create_script(runtime_, godot::String());
    BridgeScript *bridge_script = godot::Object::cast_to<BridgeScript>(script.ptr());
    if (bridge_script != nullptr) {
        godot::String error;
        if (!bridge_script->set_source(text, error)) {
            ERR_PRINT("[GodotBridge] The script created from a template cannot be loaded: " + error);
        }
    }
    return script;
}

godot::TypedArray<godot::Dictionary> BridgeLanguage::_get_built_in_templates(const godot::StringName &p_object) const
{
    godot::TypedArray<godot::Dictionary> templates;
    /*
     * 引擎按基类的继承链逐个询问模板。Bridge 脚本的实例基类总是 Node，所以只为 Node 提供一份，
     * 避免 Node2D、Control 等每个祖先类都重复列出同一个模板。
     */
    if (slot_ == nullptr || p_object != godot::StringName("Node")) {
        return templates;
    }
    godot::Dictionary entry;
    entry["inherit"] = godot::String("Node");
    entry["name"] = godot::String("Lua Node");
    entry["description"] = godot::String("Lua script with a _ready function");
    entry["content"] = godot::String(kDefaultTemplate);
    entry["id"] = static_cast<int64_t>(0);
    entry["origin"] = static_cast<int64_t>(0); /* ScriptLanguage::TEMPLATE_BUILT_IN */
    templates.push_back(entry);
    return templates;
}

bool BridgeLanguage::_is_using_templates()
{
    return slot_ != nullptr;
}

godot::Dictionary BridgeLanguage::_validate(const godot::String &p_script, const godot::String &p_path,
    bool /*p_validate_functions*/, bool /*p_validate_errors*/, bool /*p_validate_warnings*/,
    bool /*p_validate_safe_lines*/) const
{
    godot::Dictionary result;
    godot::Array errors;
    bool valid = true;
    /* 只扫描源码文本，不执行脚本。 */
    if (runtime_ == nullptr) {
        godot::Dictionary error;
        error["line"] = static_cast<int64_t>(0);
        error["column"] = static_cast<int64_t>(0);
        error["message"] = "Language plugin for " + quoted(p_path) + " is not loaded.";
        errors.push_back(error);
        valid = false;
    } else {
        Declarations declarations;
        const GB_Status status = runtime_->scan_source(p_path, p_script, declarations);
        if (status != GB_OK && status != GB_ERROR_CAPABILITY_MISSING) {
            godot::Dictionary error;
            error["line"] = static_cast<int64_t>(declarations.error_line);
            error["column"] = int64_t(0);
            error["message"] = declarations.error.is_empty() ? godot::String(status_name(status)) : declarations.error;
            errors.push_back(error);
            valid = false;
        }
    }
    result["valid"] = valid;
    result["errors"] = errors;
    result["warnings"] = godot::Array();
    result["functions"] = godot::Array();
    return result;
}

godot::String BridgeLanguage::_validate_path(const godot::String &p_path) const
{
    godot::String reason;
    if (slot_ != nullptr) {
        script_path::is_script(p_path, godot::String(slot_->extension), reason);
    }
    return reason;
}

godot::Object *BridgeLanguage::_create_script() const
{
    if (slot_ == nullptr) {
        return nullptr;
    }
    /*
     * 引擎按 memnew 的约定接管返回的对象：引用计数为 0，由调用方的 Ref 建立第一个引用。
     * godot-cpp 对 Object* 返回值只传递指针而不转移引用，所以这里把脚本从局部 Ref 中交出来；
     * 否则局部 Ref 析构时对象已经释放，引擎拿到的是悬垂指针。
     */
    godot::Ref<godot::Script> script = slot_->create_script(runtime_, godot::String());
    godot::Object *object = script.ptr();
    if (object != nullptr) {
        script->unreference();
    }
    return object;
}

bool BridgeLanguage::_has_named_classes() const
{
    return false;
}

bool BridgeLanguage::_supports_builtin_mode() const
{
    return false;
}

bool BridgeLanguage::_supports_documentation() const
{
    return false;
}

bool BridgeLanguage::_can_inherit_from_file() const
{
    return false;
}

int32_t BridgeLanguage::_find_function(const godot::String & /*p_function*/, const godot::String & /*p_code*/) const
{
    return -1;
}

godot::String BridgeLanguage::_make_function(const godot::String & /*p_class_name*/,
    const godot::String & /*p_function_name*/, const godot::PackedStringArray & /*p_function_args*/) const
{
    return {};
}

bool BridgeLanguage::_can_make_function() const
{
    return false;
}

godot::Error BridgeLanguage::_open_in_external_editor(const godot::Ref<godot::Script> & /*p_script*/, int32_t /*p_line*/,
    int32_t /*p_column*/)
{
    /* Core 不知道用户的外部编辑器，交给编辑器的默认行为。 */
    return godot::ERR_UNAVAILABLE;
}

bool BridgeLanguage::_overrides_external_editor()
{
    return false;
}

godot::ScriptLanguage::ScriptNameCasing BridgeLanguage::_preferred_file_name_casing() const
{
    return godot::ScriptLanguage::SCRIPT_NAME_CASING_SNAKE_CASE;
}

godot::Dictionary BridgeLanguage::_complete_code(const godot::String & /*p_code*/, const godot::String & /*p_path*/,
    godot::Object * /*p_owner*/) const
{
    return {};
}

godot::Dictionary BridgeLanguage::_lookup_code(const godot::String & /*p_code*/, const godot::String & /*p_symbol*/,
    const godot::String & /*p_path*/, godot::Object * /*p_owner*/) const
{
    /* Godot 4.8 即使查找失败也会检查 type。 */
    godot::Dictionary result;
    result["result"] = godot::ERR_UNAVAILABLE;
    result["type"] = LOOKUP_RESULT_SCRIPT_LOCATION;
    return result;
}

godot::String BridgeLanguage::_auto_indent_code(const godot::String &p_code, int32_t /*p_from_line*/,
    int32_t /*p_to_line*/) const
{
    return p_code;
}

void BridgeLanguage::_add_global_constant(const godot::StringName & /*p_name*/, const godot::Variant & /*p_value*/) {}

void BridgeLanguage::_add_named_global_constant(const godot::StringName & /*p_name*/, const godot::Variant & /*p_value*/) {}

void BridgeLanguage::_remove_named_global_constant(const godot::StringName & /*p_name*/) {}

/* 线程钩子不访问插件，当前运行时仅在主线程执行脚本。 */
void BridgeLanguage::_thread_enter() {}

void BridgeLanguage::_thread_exit() {}

/* 插件 ABI 暂未提供调试栈和表达式求值。 */
godot::String BridgeLanguage::_debug_get_error() const
{
    return {};
}

int32_t BridgeLanguage::_debug_get_stack_level_count() const
{
    return 0;
}

int32_t BridgeLanguage::_debug_get_stack_level_line(int32_t /*p_level*/) const
{
    return 0;
}

godot::String BridgeLanguage::_debug_get_stack_level_function(int32_t /*p_level*/) const
{
    return {};
}

godot::String BridgeLanguage::_debug_get_stack_level_source(int32_t /*p_level*/) const
{
    return {};
}

godot::Dictionary BridgeLanguage::_debug_get_stack_level_locals(int32_t /*p_level*/, int32_t /*p_max_subitems*/,
    int32_t /*p_max_depth*/)
{
    return {};
}

godot::Dictionary BridgeLanguage::_debug_get_stack_level_members(int32_t /*p_level*/, int32_t /*p_max_subitems*/,
    int32_t /*p_max_depth*/)
{
    return {};
}

void *BridgeLanguage::_debug_get_stack_level_instance(int32_t /*p_level*/)
{
    return nullptr;
}

godot::Dictionary BridgeLanguage::_debug_get_globals(int32_t /*p_max_subitems*/, int32_t /*p_max_depth*/)
{
    return {};
}

godot::String BridgeLanguage::_debug_parse_stack_level_expression(int32_t /*p_level*/,
    const godot::String & /*p_expression*/, int32_t /*p_max_subitems*/, int32_t /*p_max_depth*/)
{
    return {};
}

godot::TypedArray<godot::Dictionary> BridgeLanguage::_debug_get_current_stack_info()
{
    return {};
}

void BridgeLanguage::_reload_all_scripts()
{
    if (runtime_ == nullptr) {
        return;
    }
    /* 重载可能改变脚本的引用关系，先固定本轮要处理的资源。 */
    godot::Array scripts;
    for (BridgeScript *script : runtime_->scripts()) {
        scripts.push_back(script);
    }
    _reload_scripts(scripts, true);
}

void BridgeLanguage::_reload_scripts(const godot::Array &p_scripts, bool p_soft_reload)
{
    for (int64_t i = 0; i < p_scripts.size(); ++i) {
        const godot::Ref<godot::Script> script = p_scripts[i];
        _reload_tool_script(script, p_soft_reload);
    }
}

void BridgeLanguage::_reload_tool_script(const godot::Ref<godot::Script> &p_script, bool p_soft_reload)
{
    const auto *script = godot::Object::cast_to<BridgeScript>(p_script.ptr());
    if (script != nullptr && slot_ != nullptr && script->slot() == slot_ && script->language() != nullptr) {
        p_script->reload(p_soft_reload);
    }
}

godot::TypedArray<godot::Dictionary> BridgeLanguage::_get_public_functions() const
{
    return {};
}

godot::Dictionary BridgeLanguage::_get_public_constants() const
{
    return {};
}

godot::TypedArray<godot::Dictionary> BridgeLanguage::_get_public_annotations() const
{
    return {};
}

/* 未采集性能数据时，两个读取接口都返回零条记录。 */
void BridgeLanguage::_profiling_start() {}

void BridgeLanguage::_profiling_stop() {}

void BridgeLanguage::_profiling_set_save_native_calls(bool /*p_enable*/) {}

int32_t BridgeLanguage::_profiling_get_accumulated_data(godot::ScriptLanguageExtensionProfilingInfo * /*p_info_array*/,
    int32_t /*p_info_max*/)
{
    return 0;
}

int32_t BridgeLanguage::_profiling_get_frame_data(godot::ScriptLanguageExtensionProfilingInfo * /*p_info_array*/,
    int32_t /*p_info_max*/)
{
    return 0;
}

void BridgeLanguage::_frame()
{
    /* 每帧由 Godot 的 ScriptServer 调用一次，Core 不自行驱动插件。 */
    if (runtime_ != nullptr) {
        runtime_->tick();
    }
}

bool BridgeLanguage::_handles_global_class_type(const godot::String & /*p_type*/) const
{
    return false;
}

godot::Dictionary BridgeLanguage::_get_global_class_name(const godot::String & /*p_path*/) const
{
    godot::Dictionary result;
    result["is_global"] = false;
    return result;
}

/* ---------------------------------------------------------------- BridgeScriptLoader */

void BridgeScriptLoader::bind(const LanguageSlot *slot, LanguageRuntime *runtime)
{
    slot_ = slot;
    runtime_ = runtime;
}

godot::PackedStringArray BridgeScriptLoader::_get_recognized_extensions() const
{
    godot::PackedStringArray extensions;
    if (slot_ != nullptr) {
        extensions.append(godot::String(slot_->extension));
    }
    return extensions;
}

bool BridgeScriptLoader::_recognize_path(const godot::String &p_path, const godot::StringName &p_type) const
{
    if (slot_ == nullptr) {
        return false;
    }
    const bool type_matches = p_type == godot::StringName() || p_type == godot::StringName("Script") ||
                              p_type == godot::StringName(slot_->script_type);
    if (!type_matches) {
        return false;
    }
    godot::String reason;
    return script_path::is_script(p_path, godot::String(slot_->extension), reason);
}

bool BridgeScriptLoader::_handles_type(const godot::StringName &p_type) const
{
    return p_type == godot::StringName("Script") || (slot_ != nullptr && p_type == godot::StringName(slot_->script_type));
}

godot::String BridgeScriptLoader::_get_resource_type(const godot::String &p_path) const
{
    return _recognize_path(p_path, godot::StringName()) && slot_ != nullptr ? godot::String(slot_->script_type)
                                                                            : godot::String();
}

bool BridgeScriptLoader::_exists(const godot::String &p_path) const
{
    return _recognize_path(p_path, godot::StringName()) && godot::FileAccess::file_exists(p_path);
}

godot::PackedStringArray BridgeScriptLoader::_get_classes_used(const godot::String &p_path) const
{
    godot::PackedStringArray classes;
    if (_recognize_path(p_path, godot::StringName()) && slot_ != nullptr) {
        classes.append(godot::String(slot_->script_type));
    }
    return classes;
}

godot::Variant BridgeScriptLoader::_load(const godot::String &p_path, const godot::String & /*p_original_path*/,
    bool /*p_use_sub_threads*/, int32_t p_cache_mode) const
{
    godot::String error;
    godot::Ref<BridgeScript> script = load_script(p_path, error);
    if (script.is_null()) {
        ERR_PRINT("[GodotBridge] Cannot load script " + quoted(p_path) + ": " + error);
        return godot::Variant();
    }
    if (!script->valid()) {
        /* 插件缺失时仍然返回脚本资源，让场景保留脚本引用；错误已经打印。 */
        ERR_PRINT("[GodotBridge] " + error);
        return godot::Variant(script.ptr());
    }

    if (p_cache_mode == CACHE_MODE_REPLACE) {
        /* 编辑器检测到文件被外部修改：更新缓存中的脚本资源，而不是创建新对象。 */
        const godot::Ref<godot::Resource> cached = godot::ResourceLoader::get_singleton()->get_cached_ref(p_path);
        BridgeScript *existing = godot::Object::cast_to<BridgeScript>(cached.ptr());
        if (existing != nullptr && existing != script.ptr()) {
            existing->_set_source_code(script->get_source_code());
            existing->_reload(true);
            return godot::Variant(existing);
        }
    }
    return godot::Variant(script.ptr());
}

godot::Ref<BridgeScript> BridgeScriptLoader::load_script(const godot::String &path, godot::String &error) const
{
    error = godot::String();
    if (slot_ == nullptr) {
        error = "The loader is not bound to a language.";
        return godot::Ref<BridgeScript>();
    }
    godot::String reason;
    if (!script_path::is_script(path, godot::String(slot_->extension), reason)) {
        error = quoted(path) + " is not a " + godot::String(slot_->display_name) + " script: " + reason;
        return godot::Ref<BridgeScript>();
    }
    godot::String source;
    if (!text_file::read(path, source, error)) {
        return godot::Ref<BridgeScript>();
    }

    const godot::Ref<godot::Script> resource = slot_->create_script(runtime_, path);
    BridgeScript *script = godot::Object::cast_to<BridgeScript>(resource.ptr());
    if (script == nullptr) {
        error = "Cannot create a script resource of type '" + godot::String(slot_->script_type) + "'.";
        return godot::Ref<BridgeScript>();
    }
    if (!script->set_source(source, error)) {
        if (runtime_ == nullptr) {
            /* 插件缺失：返回无效的脚本资源，由调用方决定如何报告。 */
            return godot::Ref<BridgeScript>(script);
        }
        return godot::Ref<BridgeScript>();
    }
    return godot::Ref<BridgeScript>(script);
}

/* ---------------------------------------------------------------- BridgeScriptSaver */

void BridgeScriptSaver::bind(const LanguageSlot *slot, LanguageRuntime *runtime)
{
    slot_ = slot;
    runtime_ = runtime;
}

godot::Error BridgeScriptSaver::_save(const godot::Ref<godot::Resource> &p_resource, const godot::String &p_path,
    uint32_t /*p_flags*/)
{
    const BridgeScript *script = godot::Object::cast_to<BridgeScript>(p_resource.ptr());
    if (script == nullptr || slot_ == nullptr) {
        return godot::ERR_INVALID_PARAMETER;
    }
    godot::String error;
    if (!script_path::is_script(p_path, godot::String(slot_->extension), error)) {
        ERR_PRINT("[GodotBridge] Cannot save script " + quoted(p_path) + ": " + error);
        return godot::ERR_FILE_BAD_PATH;
    }
    if (!text_file::write(p_path, script->source_code(), error)) {
        ERR_PRINT("[GodotBridge] " + error);
        return godot::ERR_FILE_CANT_WRITE;
    }
    return godot::OK;
}

bool BridgeScriptSaver::_recognize(const godot::Ref<godot::Resource> &p_resource) const
{
    const BridgeScript *script = godot::Object::cast_to<BridgeScript>(p_resource.ptr());
    return script != nullptr && slot_ != nullptr && script->slot() == slot_;
}

godot::PackedStringArray BridgeScriptSaver::_get_recognized_extensions(const godot::Ref<godot::Resource> & /*p_resource*/) const
{
    godot::PackedStringArray extensions;
    if (slot_ != nullptr) {
        extensions.append(godot::String(slot_->extension));
    }
    return extensions;
}

} // namespace gb::core

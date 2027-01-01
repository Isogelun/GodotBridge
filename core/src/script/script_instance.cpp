#include "godotbridge/core/script_instance.hpp"

#include "godotbridge/core/script_classes.hpp"

#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/core/gdextension_interface_loader.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <vector>

namespace gb::core {

namespace {

class InstanceCallable final : public godot::CallableCustom {
    std::weak_ptr<GB_InstanceHandle> generation_;
    godot::ObjectID owner_;
    godot::StringName method_;
    std::weak_ptr<CallbackReleases> releases_;
    int64_t cookie_;

    static bool equal(const CallableCustom *left, const CallableCustom *right)
    {
        auto &a = *static_cast<const InstanceCallable *>(left);
        auto &b = *static_cast<const InstanceCallable *>(right);
        return !a.generation_.owner_before(b.generation_) && !b.generation_.owner_before(a.generation_) &&
               a.method_ == b.method_;
    }
    static bool less(const CallableCustom *left, const CallableCustom *right)
    {
        auto &a = *static_cast<const InstanceCallable *>(left);
        auto &b = *static_cast<const InstanceCallable *>(right);
        if (a.generation_.owner_before(b.generation_)) return true;
        if (b.generation_.owner_before(a.generation_)) return false;
        return a.method_ < b.method_;
    }

public:
    InstanceCallable(const std::weak_ptr<GB_InstanceHandle> &generation, godot::ObjectID owner,
        const godot::StringName &method, std::weak_ptr<CallbackReleases> releases, int64_t cookie) :
        generation_(generation), owner_(owner), method_(method), releases_(std::move(releases)), cookie_(cookie) {}

    ~InstanceCallable() override
    {
        if (cookie_ == 0) return;
        if (auto queue = releases_.lock()) {
            std::lock_guard lock(queue->mutex);
            queue->pending.push_back(cookie_);
        }
    }

    // The tracking list needs an equal key for disconnect, not an owning copy.
    // Preserve the original generation even if a stale Callable is reconnected.
    godot::Callable connection_key() const
    {
        return godot::Callable(memnew(InstanceCallable(generation_, owner_, method_, {}, 0)));
    }

    godot::ObjectID get_object() const override { return owner_; }
    godot::String get_as_text() const override { return godot::String(method_); }
    uint32_t hash() const override
    {
        return static_cast<uint32_t>(method_.hash()) ^ static_cast<uint32_t>(uint64_t(owner_));
    }
    CompareEqualFunc get_compare_equal_func() const override { return equal; }
    CompareLessFunc get_compare_less_func() const override { return less; }
    void call(const godot::Variant **args, int count, godot::Variant &ret, GDExtensionCallError &error) const override
    {
        error = {};
        ret = godot::Variant();
        // Godot reports an error for invalid queued targets before dispatch. A live
        // node with an expired script accepts the call and safely does nothing.
        if (!godot::Thread::is_main_thread() || generation_.expired() || !is_valid()) return;
        godot::Variant target(godot::ObjectDB::get_instance(owner_));
        target.callp(method_, args, count, ret, error);
    }
};

godot::String quoted(const godot::String &text)
{
    return "'" + text + "'";
}

/* class_name 和 hint_string 由调用方的缓存持有。 */
GDExtensionPropertyInfo make_property_info(GDExtensionVariantType type, godot::StringName *name,
    PropertyInfoStrings &strings, uint32_t usage)
{
    GDExtensionPropertyInfo info{};
    info.type = type;
    info.name = reinterpret_cast<GDExtensionStringNamePtr>(name);
    info.class_name = reinterpret_cast<GDExtensionStringNamePtr>(&strings.class_name);
    info.hint = godot::PROPERTY_HINT_NONE;
    info.hint_string = reinterpret_cast<GDExtensionStringPtr>(&strings.hint_string);
    info.usage = usage;
    return info;
}

} // namespace

/* ---------------------------------------------------------------- 列表缓存 */

void PropertyListCache::build(const Declarations &declarations)
{
    clear();
    /* 先保留容量，之后 push_back 不会重新分配，数组中的指针保持有效。 */
    names_.reserve(declarations.properties.size());
    infos_.reserve(declarations.properties.size());
    for (const PropertyDecl &property : declarations.properties) {
        names_.push_back(godot::StringName(property.name));
        const bool resource = property.type() == GDEXTENSION_VARIANT_TYPE_OBJECT;
        infos_.push_back(make_property_info(property.type(), &names_.back(), resource ? resource_strings_ : strings_,
            godot::PROPERTY_USAGE_DEFAULT | godot::PROPERTY_USAGE_SCRIPT_VARIABLE));
        if (resource) infos_.back().hint = godot::PROPERTY_HINT_RESOURCE_TYPE;
    }
}

void PropertyListCache::clear()
{
    infos_.clear();
    names_.clear();
}

void MethodListCache::build(const Declarations &declarations)
{
    clear();
    size_t total_arguments = 0;
    for (const MethodDecl &method : declarations.methods) {
        total_arguments += static_cast<size_t>(method.parameter_count > 0 ? method.parameter_count : 0);
    }
    names_.reserve(declarations.methods.size() + total_arguments);
    infos_.reserve(declarations.methods.size());
    arguments_.reserve(total_arguments);

    for (const MethodDecl &method : declarations.methods) {
        names_.push_back(godot::StringName(method.name));
        GDExtensionMethodInfo info{};
        info.name = reinterpret_cast<GDExtensionStringNamePtr>(&names_.back());
        info.return_value = make_property_info(GDEXTENSION_VARIANT_TYPE_NIL, &strings_.class_name, strings_,
            godot::PROPERTY_USAGE_DEFAULT);
        info.flags = GDEXTENSION_METHOD_FLAG_NORMAL;
        info.id = 0;
        info.default_argument_count = 0;
        info.default_arguments = nullptr;
        const size_t first = arguments_.size();
        for (int i = 0; i < method.parameter_count; ++i) {
            names_.push_back(godot::StringName("arg" + godot::String::num_int64(i)));
            arguments_.push_back(make_property_info(GDEXTENSION_VARIANT_TYPE_NIL, &names_.back(), strings_,
                godot::PROPERTY_USAGE_DEFAULT));
        }
        info.argument_count = static_cast<uint32_t>(arguments_.size() - first);
        info.arguments = arguments_.data() + first;
        infos_.push_back(info);
    }
}

void MethodListCache::clear()
{
    infos_.clear();
    arguments_.clear();
    names_.clear();
}

/* ---------------------------------------------------------------- ScriptInstanceBase */

ScriptInstanceBase::ScriptInstanceBase(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script,
    godot::Object *owner, bool placeholder) :
    runtime_(runtime),
    script_(script),
    owner_id_(owner != nullptr ? godot::ObjectID(owner->get_instance_id()) : godot::ObjectID()),
    placeholder_(placeholder)
{
    if (script_.is_valid()) {
        properties_.build(script_->declarations());
        methods_.build(script_->declarations());
    }
}

ScriptInstanceBase::~ScriptInstanceBase()
{
    invalidate();
}

void ScriptInstanceBase::invalidate()
{
    live_ = false;
    if (handle_ != InstanceTable::kInvalid && runtime_ != nullptr) {
        runtime_->instances.release(handle_);
        handle_ = InstanceTable::kInvalid;
        runtime_->instance_destroyed();
    }
    if (script_.is_valid()) {
        script_->unregister_instance(this);
    }
}

void ScriptInstanceBase::refresh_declarations()
{
    if (script_.is_valid()) {
        properties_.build(script_->declarations());
        methods_.build(script_->declarations());
    } else {
        properties_.clear();
        methods_.clear();
    }
}

const Declarations &ScriptInstanceBase::declarations() const
{
    static const Declarations kEmpty;
    return script_.is_valid() ? script_->declarations() : kEmpty;
}

godot::Object *ScriptInstanceBase::owner() const
{
    if (owner_id_ == godot::ObjectID()) {
        return nullptr;
    }
    return godot::ObjectDB::get_instance(static_cast<uint64_t>(owner_id_));
}

void *ScriptInstanceBase::owner_ptr() const
{
    godot::Object *object = owner();
    return object != nullptr ? object->_owner : nullptr;
}

/* ---------------------------------------------------------------- BridgeScriptInstance */

BridgeScriptInstance::BridgeScriptInstance(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script,
    godot::Object *owner) :
    ScriptInstanceBase(runtime, script, owner, false)
{
    /* 只有运行时实例占用实例表槽位并计入活动实例数。 */
    if (runtime_ != nullptr) {
        handle_ = runtime_->instances.allocate(this);
        generation_ = std::make_shared<GB_InstanceHandle>(handle_);
        runtime_->instance_created();
    }
}

void *BridgeScriptInstance::create(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner,
    godot::String &error)
{
    const auto fail = [&](const godot::String &message) {
        error = message;
        ERR_PRINT("[GodotBridge] " + message);
        return static_cast<void *>(nullptr);
    };
    if (script.is_null()) {
        return fail("Cannot create a script instance without a script resource.");
    }
    if (runtime == nullptr || !runtime->loaded() || runtime->stopping()) {
        return fail("Cannot attach " + quoted(script->script_path()) + ": language plugin " +
                    quoted(script->slot() != nullptr ? godot::String(script->slot()->display_name) : godot::String("?")) +
                    " is not loaded.");
    }
    if (owner == nullptr) {
        return fail("Cannot attach " + quoted(script->script_path()) + " to a null object.");
    }
    if (!script->valid() || script->declarations().type_name.is_empty() ||
        !owner->is_class(script->_get_instance_base_type())) {
        return fail("Cannot attach " + quoted(script->script_path()) + " to an object of type " + quoted(owner->get_class()) +
                    "; expected a script class extending " + script->declarations().native_base + ".");
    }

    auto *instance = new BridgeScriptInstance(runtime, script, owner);
    if (!instance->finish(error)) {
        delete instance;
        return static_cast<void *>(nullptr);
    }
    const GDExtensionScriptInstancePtr pointer =
        godot::gdextension_interface::script_instance_create3(&info(), instance);
    if (pointer == nullptr) {
        delete instance;
        return fail("Godot refused to create a script instance for " + quoted(script->script_path()) + ".");
    }
    return pointer;
}

godot::String BridgeScriptInstance::owner_name() const
{
    godot::Object *object = owner();
    return object != nullptr ? object->get_class() : godot::String("a destroyed object");
}

bool BridgeScriptInstance::finish(godot::String &error)
{
    Module *module = nullptr;
    Diagnostic diagnostic;
    const GB_Status status = script_->acquire_module(module, diagnostic);
    if (status != GB_OK || module == nullptr) {
        const godot::String reason = diagnostic.message.is_empty()
            ? godot::String("cannot load the script module: ") + status_name(status)
            : diagnostic.format();
        error = "Cannot attach " + quoted(script_->script_path()) + " to " + quoted(owner_name()) + ": " + reason;
        ERR_PRINT("[GodotBridge] " + error);
        return false;
    }

    void *object = nullptr;
    const GB_Status created = runtime_->create_plugin_object(handle_, module, owner_id_, object);
    if (created != GB_OK || object == nullptr) {
        const Diagnostic &last = runtime_->last_diagnostic();
        const godot::String reason = last.message.is_empty()
            ? godot::String("the language plugin could not create the instance: ") + status_name(created)
            : last.format();
        error = "Cannot create an instance of " + quoted(script_->script_path()) + " for " + quoted(owner_name()) + ": " +
                reason;
        ERR_PRINT("[GodotBridge] " + error);
        return false;
    }

    plugin_object_ = object;
    live_ = true;
    script_->register_instance(this);
    has_notification_method_ = has_method("_notification");
    return true;
}

BridgeScriptInstance::~BridgeScriptInstance()
{
    /* 基类析构时不会分派到派生类的 invalidate，必须先释放插件实例。 */
    invalidate();
}

BridgeScriptInstance *BridgeScriptInstance::attached_to(godot::Object *owner)
{
    if (!owner) return nullptr;
    for (const auto &runtime : PluginManager::get().runtimes()) {
        if (!runtime->language_ptr() || runtime->stopping()) continue;
        auto *instance = static_cast<ScriptInstanceBase *>(
            godot::gdextension_interface::object_get_script_instance(owner->_owner, runtime->language_ptr()));
        if (instance && instance->live() && !instance->is_placeholder())
            return static_cast<BridgeScriptInstance *>(instance);
    }
    return nullptr;
}

godot::Callable BridgeScriptInstance::callable(const godot::StringName &method,
    std::weak_ptr<CallbackReleases> releases, int64_t cookie) const
{
    return godot::Callable(memnew(InstanceCallable(generation_, owner_id_, method, std::move(releases), cookie)));
}

bool BridgeScriptInstance::Connection::connected() const
{
    auto *source = signal.get_object();
    return source && source->has_signal(signal.get_name()) && signal.is_connected(callback);
}

size_t BridgeScriptInstance::connection_count()
{
    std::erase_if(connections_, [](const Connection &entry) { return !entry.connected(); });
    return connections_.size();
}

void BridgeScriptInstance::track_connection(const godot::Signal &source, const godot::Callable &callback)
{
    connection_count();
    for (const auto &entry : connections_) {
        if (entry.signal == source && entry.callback == callback) return;
    }
    auto *custom = dynamic_cast<InstanceCallable *>(callback.get_custom());
    const bool wrapped = !custom && callback.is_custom();
    connections_.push_back({source, custom ? custom->connection_key() : callback, wrapped});
    if (wrapped) runtime_->watch_wrapped_connections(handle_);
}

bool BridgeScriptInstance::prune_wrapped_connections()
{
    // Godot's bind/unbind wrappers do not expose the inner Callable. Retain the
    // exact key only while connected, including when disconnected outside Lua.
    bool remaining = false;
    std::erase_if(connections_, [&](const Connection &entry) {
        if (!entry.wrapped) return false;
        if (!entry.connected()) return true;
        remaining = true;
        return false;
    });
    return remaining;
}

void BridgeScriptInstance::invalidate()
{
    if (live_) {
        live_ = false;
        generation_.reset();
        for (auto &entry : connections_) {
            // CONNECT_REFERENCE_COUNTED may have registered the same pair multiple times.
            while (entry.connected()) entry.signal.disconnect(entry.callback);
        }
        connections_.clear();
        /* 实例失效即销毁插件对象；运行时关闭时也先销毁实例，之后插件才 shutdown。 */
        if (plugin_object_ != nullptr && runtime_ != nullptr && runtime_->loaded()) {
            runtime_->destroy_plugin_object(plugin_object_);
        }
        plugin_object_ = nullptr;
    }
    ScriptInstanceBase::invalidate();
}

bool BridgeScriptInstance::set(const godot::StringName &name, const godot::Variant &value)
{
    if (!live_) {
        return false;
    }
    ValueArena arena;
    GB_Value converted{};
    if (runtime_->encode(value, converted, arena) != GB_OK) {
        return false;
    }
    const auto status = runtime_->set_property(plugin_object_, godot::String(name), converted);
    if (converted.type == GB_TYPE_VARIANT) runtime_->drop(converted.data.handle);
    return status == GB_OK;
}

bool BridgeScriptInstance::get(const godot::StringName &name, godot::Variant &out) const
{
    if (!live_) {
        return false;
    }
    GB_Value value{};
    if (runtime_->get_property(plugin_object_, godot::String(name), value) != GB_OK) {
        return false;
    }
    return runtime_->decode(value, out) == GB_OK;
}

bool BridgeScriptInstance::has_method(const godot::StringName &name) const
{
    return live_ && runtime_->has_method(plugin_object_, godot::String(name)) == GB_OK;
}

GDExtensionCallError BridgeScriptInstance::call(const godot::StringName &method, int argc, const godot::Variant *const *args,
    godot::Variant &ret)
{
    GDExtensionCallError error{};
    error.error = GDEXTENSION_CALL_OK;
    ret = godot::Variant();
    if (!live_) {
        to_call_error(GB_ERROR_INVALID_INSTANCE, -1, error);
        return error;
    }

    if (runtime_->can_has_method() && !has_method(method)) {
        error.error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
        return error;
    }
    ValueArena arena;
    std::vector<GB_Value> values(static_cast<size_t>(argc > 0 ? argc : 0));
    for (int i = 0; i < argc; ++i) {
        const GB_Status status = runtime_->encode(*args[i], values[static_cast<size_t>(i)], arena);
        if (status != GB_OK) {
            for (const auto &arg : values) if (arg.type == GB_TYPE_VARIANT) runtime_->drop(arg.data.handle);
            // Godot 先尝试脚本，再调用原生方法。原生参数可能超出当前语言的转换范围。
            if (runtime_->has_method(plugin_object_, godot::String(method)) == GB_ERROR_NOT_FOUND) {
                error.error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
                return error;
            }
            to_call_error(status, i, error);
            return error;
        }
    }

    GB_InvokeRequest request{};
    request.method = arena.to_str(godot::String(method));
    request.argc = static_cast<uint32_t>(argc > 0 ? argc : 0);
    request.args = values.data();
    GB_Value result{};
    LanguageRuntime *runtime = runtime_;
    const GB_Status status = runtime->invoke(plugin_object_, request, result);
    for (const auto &arg : values) if (arg.type == GB_TYPE_VARIANT) runtime->drop(arg.data.handle);
    if (status != GB_OK) {
        /* Godot 会直接尝试可选回调。未找到方法时交给引擎处理，脚本异常已由插件报告。 */
        if (status != GB_ERROR_NOT_FOUND && status != GB_ERROR_SCRIPT_EXCEPTION) {
            godot::String argument;
            if (status == GB_ERROR_TYPE_MISMATCH || status == GB_ERROR_CAPABILITY_MISSING) {
                argument = " with an argument of an unsupported type";
            }
            ERR_PRINT("[GodotBridge] " + runtime_->id() + ": cannot call " + quoted(godot::String(method)) + " on " +
                      quoted(script_->declarations().type_name) + " (" + script_->script_path() + ")" + argument + ": " +
                      status_name(status) + ".");
        }
        to_call_error(status, status == GB_ERROR_TYPE_MISMATCH && argc > 0 ? 0 : -1, error);
        return error;
    }
    to_call_error(runtime->decode(result, ret), -1, error);
    return error;
}

void BridgeScriptInstance::notification(int what)
{
    if (!live_ || !has_notification_method_) {
        return;
    }
    godot::Variant argument(what);
    const godot::Variant *args[1] = {&argument};
    godot::Variant result;
    call("_notification", 1, args, result);
}

bool BridgeScriptInstance::to_string(godot::String &out)
{
    if (!live_ || !has_method("_to_string")) {
        return false;
    }
    godot::Variant result;
    call("_to_string", 0, nullptr, result);
    if (result.get_type() != godot::Variant::STRING) {
        return false;
    }
    out = result;
    return true;
}

const GDExtensionScriptInstanceInfo3 &BridgeScriptInstance::info()
{
    static const GDExtensionScriptInstanceInfo3 kInfo = [] {
        GDExtensionScriptInstanceInfo3 info{};
        InstanceThunks<BridgeScriptInstance>::fill(info);
        return info;
    }();
    return kInfo;
}

/* ---------------------------------------------------------------- BridgePlaceholderInstance */

BridgePlaceholderInstance::BridgePlaceholderInstance(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script,
    godot::Object *owner) :
    ScriptInstanceBase(runtime, script, owner, true)
{
    live_ = true;
    if (script_.is_valid()) {
        script_->register_instance(this);
    }
}

void *BridgePlaceholderInstance::create(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script,
    godot::Object *owner)
{
    if (script.is_null()) {
        return nullptr;
    }
    auto *instance = new BridgePlaceholderInstance(runtime, script, owner);
    const GDExtensionScriptInstancePtr pointer =
        godot::gdextension_interface::script_instance_create3(&info(), instance);
    if (pointer == nullptr) {
        delete instance;
        return nullptr;
    }
    return pointer;
}

bool BridgePlaceholderInstance::set(const godot::StringName &name, const godot::Variant &value)
{
    const PropertyDecl *decl = declarations().find_property(godot::String(name));
    if (decl == nullptr) {
        return false;
    }
    /* 与默认值相同时不保存，这样场景只记录被修改过的实例属性。 */
    if (decl->default_variant() == value) {
        values_.erase(name);
    } else {
        values_[name] = value;
    }
    return true;
}

bool BridgePlaceholderInstance::get(const godot::StringName &name, godot::Variant &out) const
{
    if (values_.has(name)) {
        out = values_[name];
        return true;
    }
    const PropertyDecl *decl = declarations().find_property(godot::String(name));
    if (decl == nullptr) {
        return false;
    }
    out = decl->default_variant();
    if (out.get_type() == godot::Variant::ARRAY || out.get_type() == godot::Variant::DICTIONARY)
        values_[name] = out;
    return true;
}

const GDExtensionScriptInstanceInfo3 &BridgePlaceholderInstance::info()
{
    static const GDExtensionScriptInstanceInfo3 kInfo = [] {
        GDExtensionScriptInstanceInfo3 info{};
        InstanceThunks<BridgePlaceholderInstance>::fill(info);
        return info;
    }();
    return kInfo;
}

} // namespace gb::core

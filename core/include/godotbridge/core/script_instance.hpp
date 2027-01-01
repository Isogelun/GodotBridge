#pragma once

#include "runtime.hpp"
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/signal.hpp>

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/core/object_id.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <type_traits>
#include <vector>

/*
 * 脚本实例通过 GDExtensionScriptInstanceInfo3 回调接收 Godot 的属性访问、方法调用和通知。
 * 两种实例共用同一套回调入口：
 *   - BridgeScriptInstance        运行时实例，每个 Godot 对象对应一个插件私有对象。
 *   - BridgePlaceholderInstance   编辑器占位实例，只保存属性值，不创建语言对象也不执行脚本。
 * runtime_ 在语言插件缺失时为空，此时只有占位实例可以存在。
 */

namespace godot {
class Script;
} // namespace godot

namespace gb::core {

class BridgeScript;

/* GDExtensionPropertyInfo 的 class_name 和 hint_string 必须指向有效对象。存储放在缓存里，随实例在引擎
 * 存活期间析构；不能用静态或全局的 godot 对象，它们要到引擎关闭之后才析构，析构时会再次调用引擎。 */
struct PropertyInfoStrings {
    godot::StringName class_name;
    godot::String hint_string;
};

/* 属性列表的 C 数组及其字符串存储。构建后不再修改，数组中的指针保持有效。 */
class PropertyListCache {
public:
    void build(const Declarations &declarations);
    void clear();
    const GDExtensionPropertyInfo *data() const { return infos_.data(); }
    uint32_t count() const { return static_cast<uint32_t>(infos_.size()); }

private:
    std::vector<GDExtensionPropertyInfo> infos_;
    PropertyInfoStrings resource_strings_{"Resource", "Resource"};
    std::vector<godot::StringName> names_;
    PropertyInfoStrings strings_;
};

/* 方法列表的 C 数组及其存储。参数类型均为 Variant，脚本语言没有静态参数类型。 */
class MethodListCache {
public:
    void build(const Declarations &declarations);
    void clear();
    const GDExtensionMethodInfo *data() const { return infos_.data(); }
    uint32_t count() const { return static_cast<uint32_t>(infos_.size()); }

private:
    std::vector<GDExtensionMethodInfo> infos_;
    std::vector<GDExtensionPropertyInfo> arguments_;
    std::vector<godot::StringName> names_;
    PropertyInfoStrings strings_;
};

/* 实例回调的公共部分。 */
class ScriptInstanceBase {
public:
    ScriptInstanceBase(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner,
        bool placeholder);
    virtual ~ScriptInstanceBase();

    /* 实例句柄，占位实例和插件缺失时为 0。 */
    GB_InstanceHandle handle() const { return handle_; }
    bool live() const { return live_; }
    bool is_placeholder() const { return placeholder_; }
    BridgeScript *script() const { return script_.ptr(); }
    const godot::Ref<BridgeScript> &script_ref() const { return script_; }
    const Declarations &declarations() const;
    LanguageRuntime *runtime() const { return runtime_; }
    godot::ObjectID owner_id() const { return owner_id_; }
    /* owner 已释放时返回 nullptr。 */
    godot::Object *owner() const;
    void *owner_ptr() const;

    /* 使实例失效。之后所有回调都返回失败，不再访问插件对象。可重复调用。 */
    virtual void invalidate();

    /* 脚本重新扫描公开声明之后重建属性和方法列表。 */
    void refresh_declarations();

    const PropertyListCache &properties() const { return properties_; }
    const MethodListCache &methods() const { return methods_; }

protected:
    LanguageRuntime *runtime_;
    godot::Ref<BridgeScript> script_;
    godot::ObjectID owner_id_;
    GB_InstanceHandle handle_ = InstanceTable::kInvalid;
    bool live_ = false;
    bool placeholder_ = false;

private:
    PropertyListCache properties_;
    MethodListCache methods_;
};

/* 运行时实例。 */
class BridgeScriptInstance : public ScriptInstanceBase {
public:
    /* 创建失败时返回 nullptr，原因写入 error。 */
    static void *create(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner,
        godot::String &error);
    static const GDExtensionScriptInstanceInfo3 &info();

    ~BridgeScriptInstance() override;
    static BridgeScriptInstance *attached_to(godot::Object *owner);
    void invalidate() override;
    godot::Callable callable(const godot::StringName &method,
        std::weak_ptr<CallbackReleases> releases = {}, int64_t cookie = 0) const;
    void track_connection(const godot::Signal &source, const godot::Callable &callback);
    size_t connection_count();
    bool prune_wrapped_connections();

    bool set(const godot::StringName &name, const godot::Variant &value);
    bool get(const godot::StringName &name, godot::Variant &out) const;
    bool has_method(const godot::StringName &name) const;
    bool to_string(godot::String &out);
    /* 执行方法。失败时返回的状态码已转换为 CallError，并已打印诊断。 */
    GDExtensionCallError call(const godot::StringName &method, int argc, const godot::Variant *const *args,
        godot::Variant &ret);
    void notification(int what);

private:
    BridgeScriptInstance(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner);
    bool finish(godot::String &error); /* 加载模块并创建插件对象 */
    godot::String owner_name() const;  /* 错误信息中使用的 owner 类名 */

    void *plugin_object_ = nullptr;
    struct Connection {
        godot::Signal signal;
        godot::Callable callback;
        bool wrapped;
        bool connected() const;
    };
    std::vector<Connection> connections_;
    // Deferred calls can outlive both the instance and its language runtime.
    std::shared_ptr<GB_InstanceHandle> generation_;
    bool has_notification_method_ = false;
};

/* 编辑器占位实例。 */
class BridgePlaceholderInstance : public ScriptInstanceBase {
public:
    static void *create(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner);
    static const GDExtensionScriptInstanceInfo3 &info();

    bool set(const godot::StringName &name, const godot::Variant &value);
    bool get(const godot::StringName &name, godot::Variant &out) const;

private:
    BridgePlaceholderInstance(LanguageRuntime *runtime, const godot::Ref<BridgeScript> &script, godot::Object *owner);

    mutable godot::Dictionary values_;
};

/* ScriptInstanceInfo3 回调的统一入口，T 为具体实例类型。 */
template <typename T>
struct InstanceThunks {
    static GDExtensionBool set(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr name,
        GDExtensionConstVariantPtr value)
    {
        auto *self = static_cast<T *>(instance);
        return self->live() && self->set(*reinterpret_cast<const godot::StringName *>(name),
                             *reinterpret_cast<const godot::Variant *>(value))
            ? 1
            : 0;
    }

    static GDExtensionBool get(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr name,
        GDExtensionVariantPtr ret)
    {
        auto *self = static_cast<T *>(instance);
        godot::Variant value;
        if (!self->live() || !self->get(*reinterpret_cast<const godot::StringName *>(name), value)) {
            return 0;
        }
        *reinterpret_cast<godot::Variant *>(ret) = value;
        return 1;
    }

    static const GDExtensionPropertyInfo *get_property_list(GDExtensionScriptInstanceDataPtr instance, uint32_t *count)
    {
        auto *self = static_cast<T *>(instance);
        *count = self->properties().count();
        return self->properties().data();
    }

    static void free_property_list(GDExtensionScriptInstanceDataPtr, const GDExtensionPropertyInfo *, uint32_t)
    {
        /* 列表由实例持有，随实例释放。 */
    }

    static GDExtensionBool property_can_revert(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr name)
    {
        auto *self = static_cast<T *>(instance);
        return self->live() && self->declarations().find_property(*reinterpret_cast<const godot::StringName *>(name)) != nullptr
            ? 1
            : 0;
    }

    static GDExtensionBool property_get_revert(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr name,
        GDExtensionVariantPtr ret)
    {
        auto *self = static_cast<T *>(instance);
        const PropertyDecl *decl = self->live()
            ? self->declarations().find_property(*reinterpret_cast<const godot::StringName *>(name))
            : nullptr;
        if (decl == nullptr) {
            return 0;
        }
        *reinterpret_cast<godot::Variant *>(ret) = decl->default_variant();
        return 1;
    }

    /* 把实例当前的属性值交给引擎，用于在运行期间保存场景。只包含导出属性。 */
    static void get_property_state(GDExtensionScriptInstanceDataPtr instance,
        GDExtensionScriptInstancePropertyStateAdd add, void *userdata)
    {
        auto *self = static_cast<T *>(instance);
        if (!self->live()) {
            return;
        }
        for (const PropertyDecl &property : self->declarations().properties) {
            const godot::StringName name(property.name);
            godot::Variant value;
            if (self->get(name, value)) {
                add(reinterpret_cast<GDExtensionConstStringNamePtr>(&name),
                    reinterpret_cast<GDExtensionConstVariantPtr>(&value), userdata);
            }
        }
    }

    static GDExtensionObjectPtr get_owner(GDExtensionScriptInstanceDataPtr instance)
    {
        return static_cast<GDExtensionObjectPtr>(static_cast<T *>(instance)->owner_ptr());
    }

    static const GDExtensionMethodInfo *get_method_list(GDExtensionScriptInstanceDataPtr instance, uint32_t *count)
    {
        auto *self = static_cast<T *>(instance);
        *count = self->methods().count();
        return self->methods().data();
    }

    static void free_method_list(GDExtensionScriptInstanceDataPtr, const GDExtensionMethodInfo *, uint32_t) {}

    static GDExtensionVariantType get_property_type(GDExtensionScriptInstanceDataPtr instance,
        GDExtensionConstStringNamePtr name, GDExtensionBool *is_valid)
    {
        auto *self = static_cast<T *>(instance);
        const PropertyDecl *decl = self->live()
            ? self->declarations().find_property(*reinterpret_cast<const godot::StringName *>(name))
            : nullptr;
        *is_valid = decl != nullptr;
        return decl != nullptr ? decl->type() : GDEXTENSION_VARIANT_TYPE_NIL;
    }

    static GDExtensionBool validate_property(GDExtensionScriptInstanceDataPtr, GDExtensionPropertyInfo *)
    {
        return 0;
    }

    static GDExtensionBool has_method(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr name)
    {
        auto *self = static_cast<T *>(instance);
        if constexpr (std::is_same_v<T, BridgeScriptInstance>) {
            return self->live() && self->has_method(*reinterpret_cast<const godot::StringName *>(name)) ? 1 : 0;
        } else {
            /* 占位实例不执行脚本，因此也不声明任何可调用的方法。 */
            return 0;
        }
    }

    static GDExtensionInt get_method_argument_count(GDExtensionScriptInstanceDataPtr instance,
        GDExtensionConstStringNamePtr name, GDExtensionBool *is_valid)
    {
        auto *self = static_cast<T *>(instance);
        const MethodDecl *decl = self->live()
            ? self->declarations().find_method(*reinterpret_cast<const godot::StringName *>(name))
            : nullptr;
        *is_valid = decl != nullptr;
        return decl != nullptr && decl->parameter_count >= 0 ? decl->parameter_count : -1;
    }

    static void call(GDExtensionScriptInstanceDataPtr instance, GDExtensionConstStringNamePtr method,
        const GDExtensionConstVariantPtr *args, GDExtensionInt argc, GDExtensionVariantPtr ret, GDExtensionCallError *error)
    {
        auto *self = static_cast<T *>(instance);
        godot::Variant result;
        if constexpr (std::is_same_v<T, BridgeScriptInstance>) {
            *error = self->call(*reinterpret_cast<const godot::StringName *>(method), static_cast<int>(argc),
                reinterpret_cast<const godot::Variant *const *>(args), result);
        } else {
            /* 占位实例从不执行脚本。 */
            error->error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
            error->argument = 0;
            error->expected = 0;
        }
        if (ret != nullptr) {
            *reinterpret_cast<godot::Variant *>(ret) = result;
        }
    }

    static void notification(GDExtensionScriptInstanceDataPtr instance, int32_t what, GDExtensionBool /*reversed*/)
    {
        if constexpr (std::is_same_v<T, BridgeScriptInstance>) {
            static_cast<T *>(instance)->notification(what);
        }
    }

    static void to_string(GDExtensionScriptInstanceDataPtr instance, GDExtensionBool *is_valid, GDExtensionStringPtr out)
    {
        *is_valid = 0;
        if constexpr (std::is_same_v<T, BridgeScriptInstance>) {
            godot::String text;
            if (static_cast<T *>(instance)->to_string(text)) {
                *reinterpret_cast<godot::String *>(out) = text;
                *is_valid = 1;
            }
        }
    }

    static GDExtensionObjectPtr get_script(GDExtensionScriptInstanceDataPtr instance)
    {
        auto *self = static_cast<T *>(instance);
        return self->script() != nullptr ? reinterpret_cast<GDExtensionObjectPtr>(self->script()->_owner) : nullptr;
    }

    static GDExtensionBool is_placeholder(GDExtensionScriptInstanceDataPtr instance)
    {
        return static_cast<T *>(instance)->is_placeholder() ? 1 : 0;
    }

    static GDExtensionScriptLanguagePtr get_language(GDExtensionScriptInstanceDataPtr instance)
    {
        LanguageRuntime *runtime = static_cast<T *>(instance)->runtime();
        return runtime != nullptr ? static_cast<GDExtensionScriptLanguagePtr>(runtime->language_ptr()) : nullptr;
    }

    static void free(GDExtensionScriptInstanceDataPtr instance)
    {
        delete static_cast<T *>(instance);
    }

    /* 填写函数表。 */
    static void fill(GDExtensionScriptInstanceInfo3 &info)
    {
        info.set_func = set;
        info.get_func = get;
        info.get_property_list_func = get_property_list;
        info.free_property_list_func = free_property_list;
        info.get_class_category_func = nullptr;
        info.property_can_revert_func = property_can_revert;
        info.property_get_revert_func = property_get_revert;
        info.get_owner_func = get_owner;
        info.get_property_state_func = get_property_state;
        info.get_method_list_func = get_method_list;
        info.free_method_list_func = free_method_list;
        info.get_property_type_func = get_property_type;
        info.validate_property_func = validate_property;
        info.has_method_func = has_method;
        info.get_method_argument_count_func = get_method_argument_count;
        info.call_func = call;
        info.notification_func = notification;
        info.to_string_func = to_string;
        info.refcount_incremented_func = nullptr;
        info.refcount_decremented_func = nullptr;
        info.get_script_func = get_script;
        info.is_placeholder_func = is_placeholder;
        info.set_fallback_func = nullptr;
        info.get_fallback_func = nullptr;
        info.get_language_func = get_language;
        info.free_func = free;
    }
};

} // namespace gb::core

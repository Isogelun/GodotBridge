#pragma once

#include "instance_table.hpp"
#include "interop.hpp"
#include "script_path.hpp"

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/classes/resource_format_saver.hpp>
#include <godot_cpp/core/object_id.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace godot {
class Object;
class Script;
class ScriptLanguageExtension;
} // namespace godot

namespace gb::core {

class BridgeScript;
class ScriptInstanceBase;

// A Callable can be freed off the main thread or after the plugin has shut down.
// Its destructor only publishes a cookie, never a VM call or a plugin pointer.
struct CallbackReleases {
    std::mutex mutex;
    std::vector<int64_t> pending;
};

struct PropertyDecl {
    godot::String name;
    godot::Variant initial;
    GDExtensionVariantType declared_type{};
    int line = 0;

    godot::Variant default_variant() const { return initial.duplicate(true); }
    GDExtensionVariantType type() const { return declared_type; }
};

/* 静态扫描得到的一条公开方法。parameter_count 为 -1 表示未知。 */
struct MethodDecl {
    godot::String name;
    int parameter_count = -1;
    int line = 0;
    std::vector<godot::String> parameters;
};

/* 脚本源码的公开声明，编辑器占位实例和运行时实例共用。 */
struct Declarations {
    godot::String type_name;
    godot::String native_base = "Node";
    godot::String base_script;
    godot::String error;
    int error_line = 0;
    std::vector<MethodDecl> signals;
    std::vector<PropertyDecl> properties;
    std::vector<MethodDecl> methods;

    const PropertyDecl *find_property(const godot::String &name) const;
    const MethodDecl *find_method(const godot::String &name) const;
};

/* 可定位的错误，字段来自插件的 GB_Diagnostic。 */
struct Diagnostic {
    godot::String language;
    godot::String source;
    godot::String type_name;
    godot::String method;
    godot::String message;
    int line = 0;
    int column = 0;

    godot::String format() const;
    godot::Dictionary to_dictionary() const;
};

/* 插件中的一个已加载模块，对应一份脚本源码。 */
struct Module {
    GB_ModuleHandle handle = 0;
    godot::String path;
    godot::String source;
    godot::String type_key;
    int references = 0; /* 持有该模块的 BridgeScript 数量 */
    bool released = false;
};

/*
 * 一个语言插件的运行时状态。Core 通过它调用插件函数表，所有调用都在 Godot 主线程执行。
 * 停止顺序：置 stopping 拒绝新调用 -> 销毁实例 -> 释放模块 -> 插件 shutdown -> 卸载动态库。
 */
class LanguageRuntime {
public:
    LanguageRuntime() = default;
    ~LanguageRuntime();

    LanguageRuntime(const LanguageRuntime &) = delete;
    LanguageRuntime &operator=(const LanguageRuntime &) = delete;

    /* 读取清单、加载动态库并完成 ABI 协商和插件初始化。失败时返回 false 并说明原因，不留下任何状态。 */
    bool load(const godot::String &manifest_path, godot::String &error);
    /* 拒绝新的调用。 */
    void stop();
    /* 释放全部模块、关闭插件并卸载动态库。可重复调用。 */
    void shutdown();

    const godot::String &id() const { return id_; }
    const godot::String &display_name() const { return display_name_; }
    const godot::String &script_type() const { return script_type_; }
    const godot::String &extension() const { return extension_; }
    const godot::String &manifest_path() const { return manifest_path_; }
    const godot::String &library_path() const { return library_path_; }
    bool loaded() const { return loaded_; }
    bool stopping() const { return stopping_; }

    /* 可选函数是否存在，读取前检查结构大小和指针。 */
    bool can_scan() const;
    bool can_has_method() const;
    bool can_query_stats() const;

    /* 取得脚本的模块，必要时加载。成功时 references 加一，由 release_module 配对。 */
    GB_Status acquire_module(const godot::String &path, const godot::String &source, const godot::String &type_key,
        Module *&out_module, Diagnostic &out_error);
    void release_module(Module *module);

    /* 只扫描源码文本得到公开声明，不执行脚本。 */
    GB_Status scan_source(const godot::String &path, const godot::String &source, Declarations &out) const;

    /* 宿主服务表，传给插件的 GB_HostApi。 */
    GB_HostApi host_api() const;

    void note_diagnostic(const GB_Diagnostic &diagnostic);
    const Diagnostic &last_diagnostic() const { return last_diagnostic_; }

    /* 活动实例数由 ScriptInstanceBase 的构造和析构维护。 */
    void instance_created() { ++live_instances_; }
    void instance_destroyed() { if (live_instances_ > 0) --live_instances_; }
    uint32_t live_instances() const { return live_instances_; }
    uint32_t pending_tasks() const { return pending_tasks_; }

    /* 语言对象由注册过程设置，用于脚本实例的 get_language。它不是 RefCounted，这里只保存指针。 */
    void set_language_object(godot::ScriptLanguageExtension *language);
    godot::ScriptLanguageExtension *language_object() const { return language_object_; }
    void *language_ptr() const;

    /* 加载器和保存器由注册过程设置，撤销注册时使用。 */
    void set_resource_handlers(const godot::Ref<godot::ResourceFormatLoader> &loader,
        const godot::Ref<godot::ResourceFormatSaver> &saver);
    const godot::Ref<godot::ResourceFormatLoader> &loader() const { return loader_; }
    const godot::Ref<godot::ResourceFormatSaver> &saver() const { return saver_; }

    /* 使用本运行时的脚本资源，关闭运行时需要通知它们模块已释放。 */
    void register_script(BridgeScript *script) { scripts_.push_back(script); }
    void unregister_script(BridgeScript *script);
    const std::vector<BridgeScript *> &scripts() const { return scripts_; }

    godot::Dictionary describe() const;
    godot::Dictionary get_stats() const;

    /* Godot 调用插件函数的统一入口：插件停止后一律返回 GB_ERROR_INVALID_INSTANCE。 */
    GB_Status invoke(void *object, const GB_InvokeRequest &request, GB_Value &out_ret) const;
    GB_Status get_property(void *object, const godot::String &name, GB_Value &out) const;
    GB_Status set_property(void *object, const godot::String &name, const GB_Value &value) const;
    GB_Status has_method(void *object, const godot::String &name) const;
    /* 每帧清理引擎包装的回调，再推进插件的可选 tick。 */
    void tick();
    void watch_wrapped_connections(GB_InstanceHandle handle) { wrapped_connections_.insert(handle); }
    /* 当前持有的模块引用总数，实例和脚本都释放后回到 0。 */
    uint64_t module_references() const;
    /* 脚本实例使用：通过插件创建和销毁语言对象。 */
    GB_Status create_plugin_object(GB_InstanceHandle instance, Module *module, godot::ObjectID owner, void *&out_object);
    void destroy_plugin_object(void *object);

    /* 声明该语言的 Core 类与清单是否匹配。 */
    bool matches_slot(const godot::String &slot_script_type, const godot::String &slot_extension) const;

private:
    std::unordered_map<uint64_t, godot::Variant> values_;
    std::shared_ptr<CallbackReleases> callback_releases_ = std::make_shared<CallbackReleases>();
    std::unordered_set<GB_InstanceHandle> wrapped_connections_;
    uint64_t next_value_ = 1;
public:
    GB_Status encode(const godot::Variant &, GB_Value &, ValueArena &);
    GB_Status decode(const GB_Value &, godot::Variant &) const;
    void drop(uint64_t handle);
private:
    godot::CharString engine_string_;
    static GB_Status engine_access(void *, const GB_EngineRequest *, GB_Value *);
    static GB_OwnerHandle resolve_owner(void *host_context, GB_InstanceHandle instance);
    static void report_error(void *host_context, const GB_Diagnostic *diagnostic);

    godot::String id_;
    godot::String display_name_;
    godot::String script_type_;
    godot::String extension_;
    godot::String manifest_path_;
    godot::String library_path_;
    godot::String entry_;
    void *library_ = nullptr;
    GB_PluginApi api_{};
    void *context_ = nullptr;
    bool loaded_ = false;
    bool stopping_ = false;
    std::vector<std::unique_ptr<Module>> modules_;
    Diagnostic last_diagnostic_;
    uint32_t error_count_ = 0;
    godot::ScriptLanguageExtension *language_object_ = nullptr;
    godot::Ref<godot::ResourceFormatLoader> loader_;
    godot::Ref<godot::ResourceFormatSaver> saver_;
    std::vector<BridgeScript *> scripts_;
    uint32_t live_instances_ = 0;
    uint32_t pending_tasks_ = 0;

public:
    InstanceTable instances;
};

/*
 * 发现并管理语言插件。清单位于 <插件根目录>/languages/<id>/plugin.json，
 * 插件根目录取项目设置 godotbridge/plugin_root，默认 res://addons/godot_bridge。
 * 任一语言加载失败只跳过该语言，不影响 Core 和其他语言。
 */
class PluginManager {
public:
    static PluginManager &get();

    /* 扫描清单并加载插件。必须在 Core 类注册之后、任何脚本资源加载之前调用。 */
    void startup();
    /* 停止新调用，销毁实例，释放模块和插件。 */
    void shutdown();
    bool started() const { return started_; }

    const std::vector<std::unique_ptr<LanguageRuntime>> &runtimes() const { return runtimes_; }
    LanguageRuntime *find_by_script_type(const godot::String &script_type) const;
    LanguageRuntime *find_by_id(const godot::String &id) const;

    godot::Array describe_languages() const;
    godot::Dictionary get_stats() const;
    /* 最近一次插件错误或注册失败，供 BridgeCore.get_last_error() 读取。 */
    godot::Dictionary get_last_error() const;
    void note_diagnostic(const godot::String &language_id, const Diagnostic &diagnostic);
    void note_error(const godot::String &message);

private:
    std::vector<std::unique_ptr<LanguageRuntime>> runtimes_;
    bool started_ = false;
    Diagnostic last_diagnostic_;
    godot::String last_error_;
};

} // namespace gb::core

/*
 * GodotBridge 语言插件 SDK · 版本化 C ABI 草案
 *
 * 这是首轮原型使用的接口形状，尚未冻结。结构布局与调用约定要等 Lua 和 C#
 * 两个独立适配器联调后再确定。语义约定见 docs/adapter-guide.md。
 *
 * 跨动态库边界只使用固定宽度数值、带长度的 UTF-8 字符串、明确布局的结构和不透明句柄。
 */
#ifndef GODOTBRIDGE_H
#define GODOTBRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 主版本不符时拒绝加载；次版本只在结构尾部追加字段。 */
#define GB_ABI_MAJOR 0
#define GB_ABI_MINOR 5

#if defined(_WIN32)
#  define GB_PLUGIN_EXPORT __declspec(dllexport)
#else
#  define GB_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

/* 所有失败经状态码返回。成功且无返回值与调用失败必须可区分。 */
typedef enum GB_Status {
    GB_OK = 0,
    GB_ERROR_GENERIC = 1,
    GB_ERROR_INVALID_ARGUMENT = 2,
    GB_ERROR_NOT_FOUND = 3,
    GB_ERROR_TYPE_MISMATCH = 4,
    GB_ERROR_OVERFLOW = 5,
    GB_ERROR_INVALID_INSTANCE = 6,
    GB_ERROR_SCRIPT_EXCEPTION = 7,
    GB_ERROR_CAPABILITY_MISSING = 8,
    GB_ERROR_ABI_INCOMPATIBLE = 9,
    /* 模块无法加载，或加载后没有产生可实例化的类。 */
    GB_ERROR_INVALID_MODULE = 10
} GB_Status;

/* 能力位不能替代必需入口检查；清单里没有写出的可选能力默认关闭。 */
typedef enum GB_Capability {
    GB_CAPABILITY_CROSS_LANGUAGE_BASE = 1u << 0,
    GB_CAPABILITY_CROSS_LANGUAGE_DERIVED = 1u << 1,
    GB_CAPABILITY_INVOKE_SUPER = 1u << 2,
    GB_CAPABILITY_SIGNALS = 1u << 3,
    GB_CAPABILITY_ASYNC = 1u << 4,
    GB_CAPABILITY_TOOL_SCRIPT = 1u << 5,
    GB_CAPABILITY_HOT_RELOAD = 1u << 6
} GB_Capability;

/* 不透明句柄由分配方定义含义，0 恒为无效。 */
typedef uint64_t GB_ModuleHandle;
typedef uint64_t GB_InstanceHandle;
typedef uint64_t GB_OwnerHandle;

/* 借用的 UTF-8 字节串，data 可为 NULL 表示空串。 */
typedef struct GB_Str {
    const char *data;
    uint64_t len;
} GB_Str;

typedef enum GB_ValueType {
    GB_TYPE_NIL = 0,
    GB_TYPE_BOOL,
    GB_TYPE_INT,
    GB_TYPE_FLOAT,
    GB_TYPE_STRING,
    GB_TYPE_OBJECT,
    GB_TYPE_VOID,
    GB_TYPE_VECTOR2,
    GB_TYPE_METHOD,
    GB_TYPE_VARIANT, /* owned engine result, borrowed argument. Release via GB_ENGINE_RELEASE */
    GB_TYPE_INSTANCE, /* script instance resolved to its live owner */
    GB_TYPE_CLASS, GB_TYPE_UTILITY, GB_TYPE_ENUM,
    /* 0.5 declaration defaults only. Live composite values still use GB_TYPE_VARIANT. */
    GB_TYPE_EMPTY_ARRAY, GB_TYPE_EMPTY_DICTIONARY, GB_TYPE_NULL_RESOURCE
} GB_ValueType;

/*
 * 调用期间的值。参数和输入字符串借用到当前调用结束。
 * 返回值写到宿主提供的槽位，其中的字符串只在调用返回前有效，由宿主复制或持有。
 */
typedef union GB_ValueData {
    int bool_value;
    int64_t int_value;
    double float_value;
    GB_Str string;
    GB_OwnerHandle object;
    uint64_t handle;
    struct { double x, y; } vector2; /* fits the existing GB_Str union slot */
} GB_ValueData;

typedef struct GB_Value {
    GB_ValueType type;
    GB_ValueData data;
} GB_Value;

/* 可定位的错误。line 和 column 为 0 表示未知，各字符串仅在回调期间有效。 */
typedef struct GB_Diagnostic {
    GB_Str language;
    GB_Str source;
    GB_Str type_name;
    GB_Str method;
    int32_t line;
    int32_t column;
    GB_Str message;
} GB_Diagnostic;

/* ABI 0.3. Select exactly one target: live instance, named singleton or builtin value.
 * GLOBAL resolves an enum constant or probes a singleton by name.
 * Result strings are borrowed until the next engine call on this runtime. */
typedef enum GB_EngineOp { GB_ENGINE_GET, GB_ENGINE_SET, GB_ENGINE_CALL, GB_ENGINE_GLOBAL,
    GB_ENGINE_CONSTRUCT, GB_ENGINE_INDEX, GB_ENGINE_ASSIGN, GB_ENGINE_OPERATOR,
    GB_ENGINE_RELEASE, GB_ENGINE_STRINGIFY, GB_ENGINE_UTILITY, GB_ENGINE_CLONE,
    /* Optional 0.5 operations, no function table changes. Create one managed Callable
     * for (instance, name) with a positive integer cookie in args[0]. Poll returns
     * that cookie once after the last Godot copy dies, or nil if none are pending. */
    GB_ENGINE_CALLBACK, GB_ENGINE_POLL_CALLBACK } GB_EngineOp;
typedef struct GB_EngineRequest {
    GB_EngineOp op;
    GB_InstanceHandle instance;
    GB_Str singleton;
    const GB_Value *builtin;
    GB_Str name;
    uint32_t argc;
    const GB_Value *args;
} GB_EngineRequest;

/* 宿主服务表。Core 提供上下文指针，插件在回调中原样传回。 */
typedef struct GB_HostApi {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;
    void *host_context;
    /* 验证实例身份并返回其 owner，实例已失效时返回 0。 */
    GB_OwnerHandle (*resolve_owner)(void *host_context, GB_InstanceHandle instance);
    /* 报告可定位的错误，不中断当前调用。 */
    void (*report_error)(void *host_context, const GB_Diagnostic *diagnostic);
    GB_Status (*engine_access)(void *host_context, const GB_EngineRequest *request, GB_Value *out);
} GB_HostApi;

/* 加载模块所需的全部输入。source 为脚本文本，source_path 只用于定位诊断。 */
typedef struct GB_ModuleDesc {
    GB_Str type_key;
    GB_Str source_path;
    GB_Str source;
} GB_ModuleDesc;

/* 静态扫描得到的公开声明。各字符串只在 visitor 调用期间有效，由调用方复制。 */
typedef struct GB_PropertyDecl {
    GB_Str type_name;
    GB_Str name;
    GB_Value default_value;
    int32_t line; /* 0 表示未知 */
} GB_PropertyDecl;

typedef struct GB_MethodDecl {
    GB_Str type_name;
    GB_Str name;
    int32_t parameter_count; /* -1 表示未知 */
    int32_t line;
} GB_MethodDecl;

typedef enum GB_DeclarationKind {
    GB_DECLARATION_PROPERTY = 1,
    GB_DECLARATION_METHOD = 2,
    GB_DECLARATION_CLASS = 3,
    GB_DECLARATION_SIGNAL = 4,
    GB_DECLARATION_ERROR = 5
} GB_DeclarationKind;

/* Only read the field selected by kind. Old producers supply just the 0.4 prefix. */
typedef struct GB_DeclarationData {
    GB_PropertyDecl property; /* kind == GB_DECLARATION_PROPERTY */
    GB_MethodDecl method; /* kind == GB_DECLARATION_METHOD */
    /* ABI 0.5. Names and parameter arrays are borrowed during the visitor call. */
    struct {
        GB_Str type_name;
        GB_Str native_base;
        GB_Str base_script;
    } script_class;
    struct {
        GB_Str name;
        const GB_Str *parameters;
        uint32_t count;
        int32_t line;
    } signal;
    struct {
        GB_Str message;
        int32_t line;
    } error;
} GB_DeclarationData;

typedef struct GB_Declaration {
    GB_DeclarationKind kind;
    GB_DeclarationData data;
} GB_Declaration;

/* 返回非 0 表示停止扫描。 */
typedef int (*GB_DeclarationVisitor)(void *user_data, const GB_Declaration *declaration);

/* 运行时统计。调用前把 struct_size 设为 sizeof(GB_RuntimeStats)。 */
typedef struct GB_RuntimeStats {
    uint32_t struct_size;
    uint32_t active_instances;
    uint32_t loaded_modules;
    /* 插件自己持有的语言对象引用数，例如 Lua 注册表引用。 */
    uint32_t runtime_references;
    /* 虚拟机自身的缓存或堆，与实例、模块计数分开记录。 */
    uint64_t vm_memory_bytes;
} GB_RuntimeStats;

typedef struct GB_InstanceDesc {
    GB_ModuleHandle module;
    GB_InstanceHandle instance;
    GB_OwnerHandle owner;
} GB_InstanceDesc;

/* invoke_declared 直接执行 Core 已选定的声明层，不得再次从最派生类查找同一调用。 */
typedef struct GB_InvokeRequest {
    GB_Str method;
    uint32_t argc;
    const GB_Value *args;
} GB_InvokeRequest;

/*
 * 插件函数表。调用方在写出表之前把 struct_size 设为其容量，abi 字段无需填写。
 * 写出成功后 abi_major、abi_minor 和 struct_size 描述插件实际写出的内容，
 * 读取任何字段前检查 abi_major、struct_size、能力位和函数指针。
 */
typedef struct GB_PluginApi {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;
    uint32_t capabilities;
    /* 每个运行时有独立上下文；初始化失败后不得创建实例。 */
    GB_Status (*initialize)(const GB_HostApi *host, void **out_context);
    void (*shutdown)(void *context);
    GB_Status (*load_module)(void *context, const GB_ModuleDesc *desc, GB_ModuleHandle *out_module);
    /* 最后一个实例和活动调用退出后才能释放。 */
    GB_Status (*release_module)(void *context, GB_ModuleHandle module);
    GB_Status (*create_instance)(void *context, const GB_InstanceDesc *desc, void **out_object);
    void (*destroy_instance)(void *context, void *object);
    /* out_ret 接收返回值。 */
    GB_Status (*invoke_declared)(void *context, void *object, const GB_InvokeRequest *request, GB_Value *out_ret);
    GB_Status (*get_property)(void *context, void *object, GB_Str name, GB_Value *out_value);
    GB_Status (*set_property)(void *context, void *object, GB_Str name, const GB_Value *value);
    /* 可选。在帧预算内推进事件循环，无任务时立即返回。 */
    void (*tick)(void *context);
    /* 以下三项在 ABI 0.2 追加。读取前检查 struct_size 是否覆盖该字段，再检查指针。
     * 可选。只扫描源码文本得到公开声明，不得执行脚本；宿主用它生成编辑器占位实例。 */
    GB_Status (*scan_source)(void *context, const GB_ModuleDesc *desc, GB_DeclarationVisitor visitor, void *user_data);
    /* 可选。实例所在类链上是否定义了该方法。 */
    GB_Status (*has_method)(void *context, void *object, GB_Str name);
    /* 可选。读取运行时统计。 */
    GB_Status (*query_stats)(void *context, GB_RuntimeStats *out);
} GB_PluginApi;

/*
 * 每个插件导出的单一入口。协商宿主服务表并写出插件函数表。
 * host->struct_size 不足以覆盖调用方将读取的字段，或 out_plugin 容量不足时，
 * 返回 GB_ERROR_ABI_INCOMPATIBLE 且不写出任何内容。
 */
GB_PLUGIN_EXPORT GB_Status gb_plugin_init(const GB_HostApi *host, GB_PluginApi *out_plugin);

#ifdef __cplusplus
}
#endif

#endif /* GODOTBRIDGE_H */

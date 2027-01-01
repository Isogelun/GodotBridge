# ABI 0.5 实现参考

[适配教程](../adapter-guide.md) · [最小插件](first-plugin.md) · [SDK 原始声明](../../sdk/c/include/godotbridge/godotbridge.h)

以头文件和 [LanguageRuntime::load](../../core/src/runtime/runtime.cpp) 为准。这里列出当前实现实际读取的字段。跨语言方法槽、`invoke_super` 和构建清单属于[后续模型](../design/language-model.md)。

## 初始化契约

1. Core 根据平台选择 DLL，从清单中取得入口名，预设 `out_plugin->struct_size` 为容量。
2. 插件检查宿主版本、表长和需要的指针。用零初始化的本地表填写函数，验证容量后写出。发生版本或大小错误时返回 `GB_ERROR_ABI_INCOMPATIBLE`，不写出半张表。
3. Core 要求主版本一致，插件次版本不大于宿主且和清单声明一致。基础表至少覆盖 `set_property`。可选函数先检查表长，再检查指针。当前不依靠清单中的能力数组自动接入功能。
4. `initialize` 成功时给出非空上下文。宿主服务表由调用端临时构造，按可用范围复制需要的函数指针和 `host_context`。不要长期持有传入的表地址。初始化失败由初始化方清理已申请的对象。

## 插件提供的入口

| 生命周期 | 必需入口 | 约束 |
|---|---|---|
| 运行时 | `initialize`、`shutdown` | 一个上下文管理该适配器的资源。关闭时可能从未加载过游戏脚本 |
| 模块 | `load_module`、`release_module` | 成功返回非零模块句柄。`GB_ModuleDesc` 只提供类型键、源路径和源码 |
| 实例 | `create_instance`、`destroy_instance` | 已有节点配独立脚本对象。创建失败清理半成品 |
| 成员 | `invoke_declared`、`get_property`、`set_property` | 按名称访问，返回状态和结果。参数与返回值分别转换 |

| 可选入口 | 缺失的影响或实现条件 |
|---|---|
| `scan_source` | Core 可用文件名作为类型名，但缺少成员声明，Inspector 体验不完整 |
| `has_method` | 需要验证方法探测与自动回调。不要用执行用户函数的方式探测 |
| `query_stats` | 宿主无法读取插件自己的实例、模块和 VM 引用计数，需补充独立观测方式 |
| `tick` | Lua 在主线程处理已释放的回调，节点生命周期由引擎驱动 |

## 0.5 声明协议

访问器按 `kind` 读取对应成员。0.4 的属性和方法字段保留原有偏移，Core 仍能从这些字段获取旧插件的类型名。0.5 在 `GB_DeclarationData` 末尾追加三类数据。

| 声明 | 字段与用途 |
|---|---|
| `GB_DECLARATION_CLASS` | `script_class` 提供类型名、原生基类、可选父脚本。无成员的类也要上报 |
| `GB_DECLARATION_SIGNAL` | `signal` 提供名称、参数名数组、数量和声明行。Lua 参数在编辑器中显示为 Variant |
| `GB_DECLARATION_ERROR` | `error` 提供本次扫描的错误消息和行号。扫描返回 `GB_ERROR_INVALID_MODULE`，避免读取其他调用留下的错误 |

Lua 使用独立状态编译检查文本，然后提取公开声明。普通数据模块扫描成功后没有类声明，资源可读，节点无法实例化。扫描器以 `GB_TYPE_EMPTY_ARRAY`、`GB_TYPE_EMPTY_DICTIONARY`、`GB_TYPE_NULL_RESOURCE` 表示复合默认值。容器按实例复制，Resource 保留赋入时的引用。读写方法参数和属性时，复杂值均通过 `GB_TYPE_VARIANT` 传递。

## 宿主提供的服务

- `resolve_owner` 按本语言实例句柄查找 owner。返回 0 表示身份无效。语言 ID 也要随延迟任务保存，不能把一个运行时的句柄送入另一个运行时。
- `report_error` 接收 `GB_Diagnostic`。尽量填写语言、路径、类名、方法、位置和消息。`GB_ERROR_NOT_FOUND` 允许引擎继续处理缺失方法。脚本异常先上报，再返回 `GB_ERROR_SCRIPT_EXCEPTION`，Godot 脚本调用侧通常获得空值。
- `engine_access` 接收 `GB_EngineRequest`。常规请求主线程执行，参数最多 64 个。按操作选择实例、命名目标或内置值。实现会检查 `name.data`，无名称的操作也应传有效的空字符串地址。详见[引擎分派实现](../../core/src/interop/engine.cpp)。

### 匿名回调的释放

ABI 0.5 的 `engine_access` 增加两个可选操作，函数表和结构布局保持不变。

- `GB_ENGINE_CALLBACK` 接收实例句柄、方法名和一个正整数标识（`args[0]`），返回由插件持有的 Callable 句柄。每次成功构造增加一次保留计数。复制同一个 Godot Callable 不增加这项计数。
- `GB_ENGINE_POLL_CALLBACK` 每次返回一个已释放的标识，没有待处理项时返回 nil。最后一份 Godot 副本销毁时，Core 仅将标识放入队列。Lua 在主线程的 `tick` 和 Variant 回收时取出标识，计数归零后移除闭包引用。失效实例的通知可以丢弃。标识在同一 VM 中不复用。
- 更新项目时请同时替换两个 DLL。遇到没有这两个操作的旧 0.5 Core，Lua 仍可构造普通实例回调，闭包会保留到实例卸载。

## 数据所有权

| 数据 | 何时有效 | 插件应怎样处理 |
|---|---|---|
| `GB_Str` 和声明访问器参数 | 默认只借用到当前调用或访问器结束 | 按 UTF-8 字节长度复制，包含零字节也不能截断。返回字符串不要指向栈上临时对象 |
| `engine_access` 返回的字符串 | 同一运行时下一次引擎请求前 | 立即复制进目标语言字符串 |
| 方法参数和属性赋值中的 `GB_TYPE_VARIANT` | 外层调用结束后 Core 会丢弃临时句柄 | 若要留存，先请求 `GB_ENGINE_CLONE`，使用完毕 `GB_ENGINE_RELEASE`。句柄克隆不保证容器深复制 |
| `GB_TYPE_INSTANCE` | 对应脚本实例还存活时 | 由 Core 解析为 owner，卸下脚本后不得复用 |
| 私有语言对象 | 从创建成功到销毁 | 由分配它的模块释放，不能跨 DLL 共享 STL 对象、异常或 VM 内部指针的布局 |

[实例属性与方法](../../core/src/script/script_instance.cpp)共用[句柄编码与解码](../../core/src/interop/engine.cpp)。Inspector 还需要匹配的静态声明和属性提示。[Lua 调用入口](../../languages/lua/native/plugin.cpp)与[值转换](../../languages/lua/native/value.cpp)展示了借用和释放流程。

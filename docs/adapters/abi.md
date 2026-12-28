# ABI 0.4 实现参考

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
| `tick` | 仅用于推进运行时待办任务。Lua 当前为空，节点生命周期由引擎驱动 |

## 宿主提供的服务

- `resolve_owner` 按本语言实例句柄查找 owner。返回 0 表示身份无效。语言 ID 也要随延迟任务保存，不能把一个运行时的句柄送入另一个运行时。
- `report_error` 接收 `GB_Diagnostic`。尽量填写语言、路径、类名、方法、位置和消息。`GB_ERROR_NOT_FOUND` 允许引擎继续处理缺失方法。脚本异常先上报，再返回 `GB_ERROR_SCRIPT_EXCEPTION`，Godot 脚本调用侧通常获得空值。
- `engine_access` 接收 `GB_EngineRequest`。常规请求主线程执行，参数最多 64 个。按操作选择实例、命名目标或内置值。实现会检查 `name.data`，无名称的操作也应传有效的空字符串地址。详见[引擎分派实现](../../core/src/interop/engine.cpp)。

## 数据所有权

| 数据 | 何时有效 | 插件应怎样处理 |
|---|---|---|
| `GB_Str` 和声明访问器参数 | 默认只借用到当前调用或访问器结束 | 按 UTF-8 字节长度复制，包含零字节也不能截断。返回字符串不要指向栈上临时对象 |
| `engine_access` 返回的字符串 | 同一运行时下一次引擎请求前 | 立即复制进目标语言字符串 |
| 方法参数中的 `GB_TYPE_VARIANT` | 外层调用结束后 Core 会丢弃临时句柄 | 若要留存，先请求 `GB_ENGINE_CLONE`，使用完毕 `GB_ENGINE_RELEASE`。句柄克隆不保证容器深复制 |
| `GB_TYPE_INSTANCE` | 对应脚本实例还存活时 | 由 Core 解析为 owner，卸下脚本后不得复用 |
| 私有语言对象 | 从创建成功到销毁 | 由分配它的模块释放，不能跨 DLL 共享 STL 对象、异常或 VM 内部指针的布局 |

特别注意[实例属性路径](../../core/src/script/script_instance.cpp)使用 `ValueArena` 转换，[方法调用路径](../../core/src/interop/engine.cpp)则可把复杂 Variant 编码成句柄。复杂值方法往返成功不代表 Inspector 支持同类型导出。检查示例见 [Lua 调用入口](../../languages/lua/native/plugin.cpp)和[值转换](../../languages/lua/native/value.cpp)。

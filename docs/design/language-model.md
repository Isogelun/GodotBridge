# 多语言接口与类型模型提案

[文档中心](../README.md) · [新语言实操教程](../adapter-guide.md)

> **目标设计**　保留多语言规划和接口提案。当前可调用入口见 [ABI 0.4](../adapters/abi.md)，已落地的测试见[验收指南](../delivery.md)。

[文档首页](../../README.md) · [运行模型](architecture.md) · [验收用例](roadmap.md)

这份指南面向开发语言插件、绑定生成器和 IDE 工具的贡献者。请先阅读[第一阶段总结与新语言接入方法](../reference/lua-runtime.md)。当前可调用接口以 [SDK 头文件](../../sdk/c/include/godotbridge/godotbridge.h) 为准。下文也讨论后续设计，ABI 计划在 Lua 和 C# 两个独立适配器联调后再冻结。

## 1. 新增一门语言，从哪里开始

假设准备接入语言 X。先用一个只包含整数属性 `health` 和普通方法 `receive_hit` 的 Node 脚本验证下列工作。

| 步骤 | 适配器交付物 | Core 提供的能力 |
|---|---|---|
| 1. 声明语言 | 稳定语言 ID、显示名、主扩展名、脚本类型名、平台、ABI 版本、能力集合 | 插件发现、版本协商、冲突检查和语言注册 |
| 2. 提取声明 | 源文件到类型元数据的映射，含原生基类、可见方法、属性和默认值 | 类表、继承校验、编辑器占位实例 |
| 3. 生成产物 | 可执行脚本或编译模块、依赖、源位置映射 | 加载清单、缓存和构建版本检查 |
| 4. 创建实例 | 根据模块、类型和已有 owner 句柄创建本语言对象 | 实例身份、Godot 属性和方法访问 |
| 5. 执行回调 | 调用指定实现、读取和写入属性、返回值转换、本语言异常捕获 | 方法查找、参数检查、错误报告 |
| 6. 清理状态 | 释放实例、委托、VM 引用和模块资源 | 句柄失效、断开信号、取消已排队的回调 |

先通过[基础用例](roadmap.md#basic)。之后按能力增加信号、异步、跨语言继承、调试器和导出。没有编译阶段的语言可以直接加载源码。原生语言可以直接加载动态库。两者都要实现相同的基本实例行为。

### 插件清单与能力协商

下面是第一阶段的 [Lua 清单](../../languages/lua/plugin.json)。动态库路径相对于清单所在目录。当前 Core 还要求语言 ID、脚本类型和扩展名匹配编译时登记的[语言槽位](../../core/src/script/language_slots.inc)。

```json
{
  "id": "lua",
  "display_name": "Bridge Lua",
  "script_type": "BridgeLuaScript",
  "extension": "lua",
  "abi": { "major": 0, "minor": 4 },
  "entry": "gb_plugin_init",
  "libraries": {
    "windows-x86_64": "bin/windows-x86_64/gb_lang_lua.dll"
  },
  "capabilities": []
}
```

Core 先登记已有槽位，再检查清单、加载 DLL、协商函数表并初始化。随后才核对 ID 是否唯一、槽位和资源类型是否匹配。详见[实际启动顺序](../reference/lua-runtime.md#启动与绑定)。ABI 0.4 中 Lua 的能力位为零，Core 当前没有按清单中的 `capabilities` 数组逐项协商。下表用于后续设计。实际能否使用可选入口还要检查函数表大小与指针。

| 能力名草案 | 插件必须提供的行为 | 验证方式 |
|---|---|---|
| 基础能力，始终必需 | 加载模块、创建实例、读写属性、执行方法、处理错误、释放实例 | A1 至 A6 |
| `cross_language_base` | 可作为其他语言的父类，支持反向虚调用和指定父类方法体入口 | X1 中的 C#，X3 中的 Lua |
| `cross_language_derived` | 可绑定其他语言父类、覆盖虚方法并访问继承的属性 | X1 中的 Lua，X3 中的 C# |
| `invoke_super` | 使用当前声明类定位直接父类，不能重新进入同一覆盖方法 | 逐次核对 X1 的 50、50、40 和调用次数 |
| `signals` | 保存连接令牌，正确释放回调与语言对象 | X2 解绑后不触发 |
| `async` | 在主线程调度完成事件，丢弃已失效实例的回调 | A4 和 X2 |
| `tool_script` | 明确标记允许运行的编辑器脚本，普通脚本保持占位行为 | 对照 A2 及显式工具脚本场景 |
| `hot_reload` | 能迁移声明状态，在失败时恢复旧版本 | 执行[热重载与失败回退](architecture.md#热重载与失败回退)各分支 |

Lua 插件在 ABI 0.4 中可以通过 [引擎 API 绑定](../reference/engine-api.md) 访问支持的原生接口。X1 需要另行实现和验证子类行为与父类调用，X2 需要信号与异步支持。若将继承方向改成 C# 继承 Lua，还需验证 Lua 能否提供 `cross_language_base`。

### 拆分运行时和工具职责

| 接口角色草案 | C# | Lua | C++ | TypeScript |
|---|---|---|---|---|
| `Analyzer` 提取公开声明 | Roslyn | 注解与静态声明 | 脚本标记与 Clang AST | TypeScript Compiler API |
| `Compiler` 产生可执行模块 | MSBuild、Roslyn | 直接使用源码或受控字节码 | Clang 或 MSVC | Bun 转译与打包 |
| `Runtime` 管理对象与调用 | CoreCLR | Lua VM | 原生模块加载器 | JS 宿主，优先验证 Bun |
| `BindingGenerator` 生成绑定 | 托管代理 | Lua C API 与 LuaLS | 代理头与注册入口 | JS 模块与类型声明 |
| `Debugger` 定位源码 | 托管符号 | Lua 调试钩子 | 原生符号 | 后端调试协议与源码映射 |
| `Exporter` 汇总依赖 | 程序集、运行时配置 | 脚本和模块 | 动态库及依赖 | JS 产物、宿主与包依赖 |

这些是工具和插件作者之间的职责边界。普通脚本进入游戏时无需初始化分析器、编译器或调试器。各模块建议放置位置见[各语言插件内部](project-structure.md#各语言插件内部)。

## 2. 接口如何划分

开发期的 `Analyzer`、`Compiler`、`BindingGenerator`、`Debugger` 和 `Exporter` 可以是独立工具。运行时只加载原生适配器及其必要依赖。生成后的代码与插件协作完成调用转发。

### 语言插件接口

初始化时，Core 提供宿主服务表，插件填入自己的函数表。下图的箭头从调用方指向提供服务的一方。插件私有句柄只在所属插件内解引用。

```mermaid
flowchart TB
    subgraph host["GodotBridge Core"]
        dispatch["实例管理与方法分发"]
        service["Godot 对象访问与诊断"]
    end
    subgraph abi["SDK · 版本化 C ABI"]
        pluginApi["GB_PluginApi · 插件函数表"]
        hostApi["GB_HostApi · 宿主服务表"]
    end
    subgraph plugin["语言 X 插件"]
        adapter["原生适配器"]
        objects["VM 引用或原生脚本对象"]
    end
    dispatch -->|创建实例、调用、释放| pluginApi
    pluginApi --> adapter
    adapter <-->|私有句柄| objects
    adapter -->|解析 owner 或请求引擎操作| hostApi
    hostApi --> service
```

### 版本化 C ABI 草案

每个插件导出单一入口，协商宿主服务表和插件函数表。以下是接口形状示意，类型定义和平台调用约定尚未发布。

```c
GB_Status gb_plugin_init(
    const GB_HostApi *host,
    GB_PluginApi *out_plugin
);
```

两张表都以 `abi_major`、`abi_minor`、`struct_size` 开头。调用方在写出表之前提供其容量。主版本不符时拒绝加载。次版本只允许在尾部追加字段，读取前检查大小、能力位和函数指针。能力位不能替代必需入口检查。

| 方向 | ABI 0.4 入口 | 关键语义 |
|---|---|---|
| Core → 插件 | `initialize`、`shutdown` | 每个运行时有独立上下文，禁止初始化失败后继续创建实例 |
| Core → 插件 | `load_module`、`release_module` | 现有 Core 按路径和源码内容复用模块，脚本资源维护引用 |
| Core → 插件 | `create_instance`、`destroy_instance` | 接收 owner 句柄，创建或释放插件私有状态 |
| Core → 插件 | `invoke_declared`、`get_property`、`set_property` | Core 传入插件对象与名称，Lua 自行在类表中查找实现 |
| Core → 插件 | `tick`（可选） | 在帧预算内推进事件循环。无任务时立即返回 |
| Core → 插件 | `scan_source`、`has_method`、`query_stats`（可选） | 静态声明、方法探测和回收统计 |
| 插件 → Core | `resolve_owner`、`report_error` | 校验实例身份、提交结构化诊断 |
| 插件 → Core | `engine_access` | 执行引擎请求，含 `GB_ENGINE_CLONE` 和 `GB_ENGINE_RELEASE` |

Core 要求前四行共九个函数非空。Lua 未提供 `tick`，节点的 `_process` 由 Godot 驱动。`invoke_virtual` 和 `invoke_super` 仍是目标设计。新语言作者可复制[适配任务单](../adapters/checklist.md)。

### 不能依赖的隐含行为

- 跨动态库只使用固定宽度数值、带长度的 UTF-8 字符串、明确布局的结构和不透明句柄。不要跨模块传递 STL 容器、C++ 异常或依赖 godot-cpp 对象的内存布局。
- 参数数组和输入字符串默认借用到当前调用结束。返回值写到宿主提供的槽位，字符串和容器由宿主复制或持有。若插件需要跨帧保留值，必须显式保留并配对释放。
- 成功且返回空值和调用失败必须可区分。所有失败经状态码返回。建议至少区分未找到方法、参数类型错误、溢出、实例失效、脚本异常、能力缺失、版本不兼容。
- 诊断应包含语言、脚本路径、类型和方法、原始异常，尽可能带行列与跨语言调用栈。用户脚本异常不能穿过 ABI。原生崩溃不会被这层接口自动隔离。
- 每个能力按实际结果声明。例如支持作为跨语言子类和支持作为跨语言父类应分别标记。调试、导出和热重载都需要独立测试。

## 3. 从元数据生成可用绑定

[示例数据](examples/character.json) 描述 C# 的 `game.Character` 和 Lua 的 `game.Knight`。文件是未来工具和测试的拟议输入示例，脚本路径为目标项目中的示例路径。

| 字段 | 规则 |
|---|---|
| `schema_version` | 描述文件格式版本，独立于插件 ABI 和引擎版本 |
| `type_key`、`base` | 项目内唯一类型键和直接父类键。`godot.` 前缀表示引擎原生类型 |
| `source`、`language` | 原始资源路径和稳定语言 ID |
| `name`、`native_name` | 跨语言公开名和本语言符号。链接时检查名称冲突，运行时不猜测大小写 |
| `params`、`returns`、`type` | 参数顺序、返回值和属性类型。覆盖方法的签名必须兼容 |
| `dispatch` | `direct` 为普通调用，`virtual` 新建方法槽，`override` 复用祖先的方法槽 |
| `exported`、`writable`、`default` | Inspector 可见性、可写性和实例默认值。子类继承属性时不重复声明默认值 |

### 类型转换的第一批约定

| 公开类型 | Godot 值 | 适配要求 |
|---|---|---|
| `bool` | BOOL | 不隐式接收字符串或整数 |
| `int32` | INT | 写入前检查范围，拒绝小数和越界值 |
| `int64` | INT | JS 侧完整范围使用 bigint，避免超过安全整数后丢失精度 |
| `float64` | FLOAT | 脚本侧双精度，转引擎数学类型时遵循目标构建的精度 |
| `string` | STRING | 按 UTF-8 字节长度传递，包含中文和内嵌零字符的往返测试 |
| `godot.Node` 等对象 | OBJECT | 用句柄维持身份，已释放对象返回明确错误 |
| `void` | 无返回值 | 调用仍需要成功或失败状态 |

数学类型、数组、字典、Callable 和 Signal 分批增加。提供容器前先写明共享、复制、可变性和释放规则。跨语言默认只公开具备明确转换规则的签名。

### 示例的预期源码

以下是目标语法，尚不能直接运行。C# 的 `Node` 来自计划生成的绑定。Lua 的 `class`、`export` 和 `super` 由适配器提供。

```csharp
using Godot;

namespace Game;

public partial class Character : Node
{
    [Export] public int Health { get; set; } = 100;
    public void ReceiveHit(int damage) => TakeDamage(damage);
    public virtual void TakeDamage(int damage) => Health -= damage;
}
```

```lua
local Character = require("project.Character")
local Knight = class("Knight", Character)
Knight.armor = export(10)

function Knight:take_damage(damage)
    super(self, Knight):take_damage(math.max(0, damage - self.armor))
end

return Knight
```

分析器将项目命名空间映射显式写入元数据，本例把 `Game.Character` 映射到 `game.Character`。生成器同时产出 IDE 声明与运行时代理。C# 代理覆盖 `TakeDamage` 并发起虚调用，另提供调用 `base.TakeDamage` 的入口，供 Lua 的 `super` 使用。详细轨迹见[方法分发](architecture.md#4-跨语言方法分发)。

## 4. 四种语言各自需要解决什么

### 四种语言的运行时

从左到右依次是适配器、宿主和游戏代码。虚线表示尚需通过 [B1](roadmap.md#b1) 验证的嵌入路径。开发机安装了 Bun 并不能证明这条路径可用。

```mermaid
flowchart LR
    api["Core<br/>C ABI"]
    api --> cs["C# 适配器"]
    cs --> clr["hostfxr 与 CoreCLR"]
    clr --> dll["托管桥接程序集<br/>与游戏程序集"]
    api --> lua["Lua 适配器"]
    lua --> vm["Lua 5.4 VM"]
    vm --> scripts["Lua 模块与实例表"]
    api --> cpp["C++ 适配器"]
    cpp --> loader["原生模块加载器"]
    loader --> native["游戏动态库<br/>与脚本代理"]
    api --> ts["TypeScript 适配器"]
    ts --> js["JS 后端接口"]
    js -.-> bun["进程内 Bun<br/>待验证"]
    bun -.-> game["TS / JS 模块"]
```

### C# · 标准 Godot 内托管 CoreCLR

- 原生宿主通过 [nethost 和 hostfxr](https://learn.microsoft.com/dotnet/core/tutorials/netcore-hosting) 加载匹配的运行时配置，再加载托管桥接程序集和游戏程序集。先验证框架依赖部署，再单独评估随游戏分发运行时。
- 开发期保留 `.csproj`、MSBuild、NuGet 和 Roslyn。使用生成绑定实现常见 `Godot` 命名空间和生命周期写法，逐项测试源码兼容性。不要引用依赖引擎内置 .NET 模块的官方 GodotSharp。
- 检查 GC 句柄、委托和异步任务的释放。需要重新加载时研究可回收的 `AssemblyLoadContext`。程序集卸载与整个 CoreCLR 的生命周期分开处理。

### Lua · 最小通用适配器

- 使用 [Lua 5.4 C API](https://www.lua.org/manual/5.4/manual.html)。每个节点创建独立的实例表，使用注册表引用保存对象。Godot 对象通过带代次检查的 userdata 访问。
- 对脚本执行使用受保护调用，错误路径也要恢复栈顶。实例释放时解除注册表引用，协程恢复前检查所属实例。
- 动态类型通过显式声明或可静态读取的注解补足。生成 LuaLS 声明供外部 IDE 使用。

### C++ · 直接挂载源码，运行已编译模块

- 首版使用 MSVC 或 Clang 增量编译项目动态库。脚本入口需显式标记，例如计划中的 `GB_SCRIPT(Player)`。生成器可先读取受限声明，后续接入 Clang AST。
- 用户脚本基类是绑定已有 owner 的代理。不要在构造器中额外创建 Node，也不要把用户脚本作为新的引擎节点类型重复注册。Core 的 GDExtension 和游戏脚本动态库有独立生命周期。
- 首版停止游戏后重建，编译失败保留上一次可用模块。运行时换库应先解决旧函数指针、静态对象、线程和信号回调问题。参考 [Jenova Runtime](https://github.com/Jenova-Framework/Jenova-Runtime) 的开发体验，复用前单独核查许可。

### TypeScript · 优先验证 Bun

将 TypeScript 分析、转译、JS 绑定及运行时宿主拆开。默认优先用 Bun 作为开发工具链，可用 TypeScript Compiler API 做静态分析。转译成功不能替代类型检查。

| 选项 | 能验证的能力 | 限制和决策 |
|---|---|---|
| 完整 Bun 进程内托管 | 在同一进程中调用 Bun API 并同步访问 Godot | 首选目标。先做独立验证，保留版本、构建补丁和退出行为记录 |
| Bun 转译 + JavaScriptCore 或其他 JS 引擎 | 可运行兼容子集，继续开发 JS 绑定 | 必须标明后端和缺失 API。采用前需形成独立决策 |
| Bun 独立进程 | 构建、编辑器工具、异步服务 | IPC 会影响逐帧同步调用，不纳入第一轮节点运行时 |

目前查到的 [Bun 嵌入需求](https://github.com/oven-sh/bun/issues/12017) 和[已关闭、未合并的嵌入 PR](https://github.com/oven-sh/bun/pull/39362) 尚不足以建立稳定的 C++ 宿主方案。[Node-API](https://bun.com/docs/runtime/node-api) 和 [FFI](https://bun.com/docs/runtime/ffi) 允许 Bun 加载原生代码。Godot 还需要反向创建、调度和停止 Bun。[Bun 1.5 的可执行文件编译](https://bun.com/blog/bun-v1.5) 也需要和动态库嵌入分开评估。实施前重新检查上游状态，按[用例 B1](roadmap.md#b1)决定结果。

## 5. 提交适配器时附带什么

- 支持的平台、目标 Godot 版本、运行时和编译器版本、外部依赖与许可。
- 最小场景、构建步骤、脚本源码、对应元数据和预期输出。
- 已通过的用例编号、已知限制，以及缺失运行时或构建失败时的错误样例。
- 生成文件的来源和重建方式。复用上游代码时记录提交和相应许可证，随发布物保留需要的声明。

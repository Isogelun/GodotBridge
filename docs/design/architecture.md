# GodotBridge 架构与运行模型

[文档中心](../README.md) · [新语言实操教程](../adapter-guide.md)

> **目标设计**　保留多语言规划和接口提案。当前可调用入口见 [ABI 0.4](../adapters/abi.md)，已落地的测试见[验收指南](../delivery.md)。

[文档首页](../../README.md) · [适配指南](language-model.md) · [验收用例](roadmap.md)

本页约定 Core、语言插件和构建工具各自负责什么。接口细节可以在原型阶段调整。对象身份、调用语义和所有权的变更需要同步修改验收用例。

> **本页展示多语言目标设计。** 对照[当前 Lua 架构与调用流程](../reference/lua-runtime.md#运行架构)阅读。ABI 0.4 使用每个运行时独立的实例表和按名称调用，原生基类固定为 Node。下文的方法槽、跨语言继承、热重载和构建清单属于后续设计。

## 1. 模块边界

### Core 内部模块

调用从脚本实例进入 Core。对象表负责确认“调用谁”，类表和方法表负责确定“调用哪一层实现”。事件循环由帧调度器单独推进。

```mermaid
flowchart TB
    engine["Godot 脚本系统"] -->|加载脚本| resource["语言注册与脚本资源"]
    engine -->|调用方法| instance["脚本实例回调"]
    resource -->|登记声明| classes["类表与方法表"]
    resource -->|创建实例| objects["对象表与生命周期管理"]
    instance -->|校验句柄与代次| objects
    objects -->|有效实例| dispatch["方法分发器"]
    classes -->|定位声明层| dispatch
    dispatch -->|指定实现| manager["运行时管理器"]
    frame["Godot 主线程帧调度"] -->|推进待办任务| manager
    manager <-->|版本化 C ABI| adapter["已启用的语言插件"]
```

<details>
<summary>查看模块和开发工具的文本结构</summary>

```text
标准版 Godot
  └─ GodotBridge Core                         一个 GDExtension
      ├─ 引擎集成                              语言注册、脚本资源、实例回调、Inspector
      ├─ 对象与类型管理                        实例身份、类表、方法表、信号连接
      ├─ 调用与调度                            虚方法、父类调用、帧调度、诊断
      └─ 版本化 C ABI                          宿主服务表 ⇄ 插件函数表
          ├─ C# 插件                           CoreCLR + 托管桥接程序集
          ├─ Lua 插件                          Lua VM
          ├─ C++ 插件                          编译后的游戏模块
          └─ TypeScript 插件                   可替换 JS 后端，优先验证 Bun

开发工具（独立于游戏进程）
  ├─ Godot API 生成器                          extension_api.json → 各语言绑定
  ├─ 项目分析器                              脚本源码 → 项目类型元数据
  └─ 项目构建器                              代理类、IDE 声明、编译产物、导出清单
```

</details>

| 边界 | 谁持有状态 | 失败时谁负责 |
|---|---|---|
| Godot ↔ Core | Godot 持有节点，Core 持有脚本实例记录 | Core 把错误转成 Godot 调用错误和可定位的诊断 |
| Core ↔ 插件 | Core 持有逻辑对象和方法表，插件持有 VM 引用或原生对象 | 插件捕获本语言异常，Core 处理失效句柄、取消调用和解绑 |
| 工具 ↔ 运行时 | 构建器产出元数据和模块，运行时加载一致的版本 | 构建失败保留上次成功产物，禁止新声明搭配旧模块 |

核心层无需安装任何语言运行时即可加载。语言按项目配置启用，未选中的插件不应成为游戏的加载依赖。

## 2. Godot 如何识别多种语言

一个 GDExtension 可以注册多个语言实例。Core 复用通用代码，并为每种语言提供独立的名称、脚本资源类型和加载规则。

| 语言 | 建议显示名 | 建议资源类型 | 主扩展名 |
|---|---|---|---|
| C# | Bridge C# | `BridgeCSharpScript` | `cs` |
| Lua | Bridge Lua | `BridgeLuaScript` | `lua` |
| C++ | Bridge C++ | `BridgeCppScript` | `cpp` |
| TypeScript | Bridge TypeScript | `BridgeTypeScript` | `ts` |

以 Godot 4.8 为最低目标版本，Core 的 `.gdextension` 配置声明 `compatibility_minimum = "4.8"`。注册前检查 `get_name()`、`get_extension()` 和 `get_type()` 是否与已有语言冲突。调用 `Engine.register_script_language()` 后检查实际返回值，避免依赖旧版引擎的语言数量上限。

- 若官方 C# 或 Gode 等插件已占用扩展名，报告冲突双方，跳过冲突语言并保留其他可用语言。对额外识别的扩展名也做冲突检查。
- 仅把项目约定目录中符合脚本入口规则的文件视为可挂载脚本。排除 `.d.ts`、依赖、生成目录和普通 C++ 工具源码。验证编辑器扫描和导出时的识别结果一致。
- 加载器和保存器只处理自己的资源类型。语言注册失败时回滚已创建的关联对象。卸载时停止新调用，先清理实例和回调，再解除注册并释放插件。

### 从挂载到运行

1. **注册**。在场景初始化阶段注册资源类型，通过 `Engine.register_script_language()` 登记语言，安装对应的 `ResourceFormatLoader` 和 `ResourceFormatSaver`。
2. **加载**。场景引用源脚本路径。加载器将其解析成 `ScriptExtension` 派生资源，通过构建清单定位模块和元数据。多个节点可共享脚本资源。
3. **编辑**。普通脚本在编辑器中使用占位实例展示属性、默认值和信号。尽量通过静态分析取得元数据，避免为了读取 Inspector 执行用户的构造器或顶层业务逻辑。工具脚本需单独启用。
4. **实例化**。`_get_instance_base_type()` 返回最终的 Godot 原生基类，例如 `Node`。`_get_base_script()` 返回直接父脚本资源，`_inherits_script()` 检查脚本祖先链。先检查当前节点与原生基类是否匹配。
5. **桥接**。`_instance_create(owner)` 接收已有 Godot 对象。Core 创建实例记录，按基类到派生类的顺序绑定各语言对象，并通过 `script_instance_create3` 和 `GDExtensionScriptInstanceInfo3` 提供回调。中途失败时逆序释放已创建部分。
6. **调用**。由 Godot 触发脚本生命周期、读写属性和调用方法。Core 的帧调度器只推进待办任务和运行时事件循环，避免重复触发 `_process` 或 `_physics_process`。
7. **销毁**。卸下脚本和释放节点都需要使旧实例失效，即使节点本身仍然存活。按下文的销毁顺序解除各语言引用。

## 3. 对象身份与生命周期

一个节点直接挂一份脚本。跨语言继承时，各运行时中的对象都绑定到同一 Godot owner。脚本属性由声明它的那一层保存，其他层使用访问器，避免同名字段在各 VM 中各存一份。

| 标识 | 含义 | 使用范围 |
|---|---|---|
| 类型键 | 例如 `game.Character` | 构建清单和 IDE 声明，项目内唯一 |
| Godot ObjectID | 引擎对象的身份 | 每次访问前检查对象仍存活 |
| 实例句柄 | Core 分配的槽位及代次 | 同一节点换脚本后，旧句柄也无法命中新实例 |
| 插件私有句柄 | Lua 注册表引用、托管句柄或 C++ 对象 | 仅创建方解引用，其他模块不得自行释放 |
| 方法 ID | 链接类表时分配的方法槽 | 只在当前模块版本内缓存，不能序列化到场景 |

### 脚本实例生命周期

下图跟踪一个运行时实例。卸下脚本后，即使原节点还在，重新挂载也会产生新的实例句柄。

```mermaid
stateDiagram-v2
    state "绑定 owner 和各语言对象" as Binding
    state "可接收调用" as Active
    state "句柄失效，拒绝新调用" as Invalid
    state "断开信号，取消待办任务" as Drain
    state "逆序释放已创建的对象" as Release
    [*] --> Binding
    Binding --> Active : 绑定完成
    Binding --> Invalid : 创建途中失败
    Active --> Invalid : 卸下脚本或释放节点
    Invalid --> Drain
    Drain --> Release : 同步调用全部退栈
    Release --> [*]
```

**所有权规则**

- 普通 Node 的包装对象不拥有节点。语言 GC 回收包装对象时不能顺带释放节点。需要跨帧保留的 `RefCounted` 资源由 Core 显式持有强引用并配对释放。
- 首版所有引擎对象访问与脚本回调都在 Godot 主线程执行。后台任务仅处理独立数据。完成后切回主线程，复查实例代次，再分发结果。
- 销毁时先标记实例失效，断开属于该实例的信号连接，撤销排队任务，等待当前同步调用退栈，再按派生类到基类的顺序释放插件对象。销毁操作必须可重复请求。
- 新版本模块接管前先验证 ABI、元数据和入口。旧版仍有回调、线程或活动栈帧时必须保持加载。无法安全卸载时要求重启游戏进程。

## 4. 跨语言方法分发

同语言的普通调用保留原生路径。Godot 方法优先通过生成绑定访问，签名和布局匹配后才能启用 `ptrcall`。跨语言方法与需要反向覆盖的虚方法进入 Core。

缓存失效、帧调度与测试方法见[调用性能与帧调度](decisions.md#调用性能与帧调度)。基类内部的虚方法调用也可能跨语言，不能只根据调用点的语言选择快速路径。

### 跨语言继承

设 `game.Knight` 由 Lua 实现，继承 C# 的 `game.Character`。外部调用的是 C# 基类的普通方法 `ReceiveHit`，它内部再调用虚方法 `TakeDamage`。

下图并列展示 [X1 用例](roadmap.md#x1) 的类型关系和一个节点的运行时对象。两个语言对象都属于同一个脚本实例，只有 C# 层保存生命值。

```mermaid
flowchart LR
    subgraph types["类型关系"]
        direction TB
        node["Godot · Node"] -->|派生| character["C# · Character"]
        character -->|派生| knight["Lua · Knight"]
    end
    subgraph runtime["KnightA 实例"]
        direction TB
        owner["场景节点 · 一个 ObjectID"] --> bridge["BridgeScriptInstance"]
        bridge --> managed["C# · Character<br/>health = 100"]
        bridge --> table["Lua · Knight<br/>armor = 10"]
    end
```

### 方法调用时序

首击输入 50。第 3 步从最派生类查找覆盖，第 5 步从 Knight 的直接父类查找实现。两次查找的起点决定了护甲只扣一次。

```mermaid
sequenceDiagram
    autonumber
    participant Game as GDScript
    participant Core as Core 分发器
    participant CS as Character (CSharp)
    participant Lua as Lua Knight
    Game->>Core: receive_hit(50)
    Core->>CS: ReceiveHit(50)
    CS->>Core: 代理发起虚调用 TakeDamage(50)
    Core->>Lua: take_damage(50)
    Lua->>Core: super(Knight, take_damage, 40)
    Core->>CS: base.TakeDamage(40)
    Note over CS: health 从 100 降至 60
    CS-->>Core: 父类实现完成
    Core-->>Lua: 返回覆盖方法
    Lua-->>Core: 覆盖方法完成
    Core-->>CS: 虚调用结束
    CS-->>Core: ReceiveHit 完成
    Core-->>Game: 调用完成
    Game->>Core: 读取 health
    Core->>CS: 读取 Health
    CS-->>Core: 60
    Core-->>Game: 60
```

<details>
<summary>查看首击的简化调用栈</summary>

```text
GDScript → knight.call("receive_hit", 50)
  C# Character.ReceiveHit(50)
    C# 生成的代理覆盖 TakeDamage → Core 查找最派生实现
      Lua Knight.take_damage(50)
        super(Knight, take_damage, 40) → Core 从 Knight 的直接父类开始
          C# 父类调用入口 → base.TakeDamage(40)
            Character.Health = 100 - 40
```

</details>

普通的 `Object.call()` 能从外部调用脚本，但它无法单独解决上面两个反向跳转。生成器和运行时需要协作实现：

| 操作 | 查找起点 | 约束 |
|---|---|---|
| 虚调用 | 实际实例的最派生类 | 已选定实现后直接调用该层方法体 |
| `super` / `base` | 当前方法声明类的直接父类 | 跳过当前覆盖。父类方法体内新的虚调用仍从最派生类开始 |
| 访问继承属性 | 声明该属性的类 | 读写同一份存储，并执行该层类型检查 |

C# 需要可继承的代理及显式调用 `base` 的入口。C++ 可用生成的派生代理和限定基类调用。若父类是 Lua 或 TypeScript，先生成可编译的静态代理基类，再编译 C# 或 C++ 子类。仅生成 IDE 类型声明无法提供运行时行为。

**首轮范围**为单继承、显式虚方法、普通同步返回值和共享属性。构建时拒绝继承环、重复类型键、对非虚方法的覆盖和不兼容签名。第一版不承诺跨语言泛型、多继承、任意 GDScript 双向继承或构造期间的跨语言虚调用。

## 5. 构建和导出

### API 与代理代码生成

两类元数据分开维护。Godot 的 `extension_api.json` 描述引擎 API，项目元数据描述开发者写的脚本类，示例见 [character.json](examples/character.json)。

```mermaid
flowchart TB
    api["extension_api.json"] --> model["引擎 API 类型模型"]
    source["各语言脚本源码"] --> metadata["项目公开声明与类型键"]
    model --> bindings["各语言 Godot API 绑定"]
    model --> check["解析继承链并校验签名"]
    metadata --> check
    check -->|通过| proxy["跨语言代理与转发入口"]
    check -->|通过| ide["外部 IDE 类型声明"]
    check -->|失败| errors["报告源位置，保留上次构建"]
    bindings --> build["编译或打包脚本"]
    proxy --> build
    build --> verify["核对模块、元数据与构建版本"]
    verify -->|一致| manifest["发布清单与运行时产物"]
    verify -->|不一致| errors
```

1. 固定 Godot 版本、目标架构及匹配的 API 描述，生成引擎绑定。
2. 收集各语言公开声明，先允许未解析的类型引用。通过统一类型键解析父类，检查签名和依赖环。
3. 分别生成 IDE 声明和可执行的跨语言代理，随后调用语言编译器。这一顺序允许 C# 在编译前看见 Lua 父类。
4. 把源路径、类型键、模块、插件版本和构建标识写入清单。仅在所有产物一致后切换清单。导出时根据目标平台包含所需运行时、动态库和脚本产物。
5. 在没有开发 SDK 的环境中启动导出的游戏，验证场景里的源路径仍能解析。避免打包依赖本机绝对路径、编辑器插件、临时文件或编译器。

### 热重载与失败回退

第一版以停止游戏后重建为基线。下图是后续热重载方案，只迁移可描述、类型兼容的状态。原生指针、协程栈和未完成的异步任务没有默认迁移语义。

```mermaid
flowchart TB
    change["保存源码"] --> compile["构建候选版本，旧版本继续服务"]
    compile --> ready{"候选模块通过校验？"}
    ready -->|否| keep["报告错误，继续使用旧版本"]
    ready -->|是| pause["暂停新调用，等待退栈"]
    pause --> migrate["保存状态并恢复到候选实例"]
    migrate --> valid{"候选实例可用？"}
    valid -->|否| rollback["丢弃候选实例<br/>恢复旧版本调用"]
    valid -->|是| swap["切换实例与回调<br/>旧句柄失效"]
    swap --> safe{"可安全卸载？"}
    safe -->|是| unload["卸载旧模块"]
    safe -->|否| hold["保留旧模块，必要时重启游戏"]
```

## 6. 设计依据

- [Godot 4.8 ScriptLanguageExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptlanguageextension.html)、[ScriptExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptextension.html)。实际类和方法签名以[目标引擎导出的 API](../archive/windows-lua-handoff.md#3-验证安装) 为准。
- Gode 的[语言注册](https://github.com/godothub/gode/blob/4379fb6b4fba4795c35d1e677b525c2bda320e96/src/register_runtime_types.cpp)与[脚本方法查找](https://github.com/godothub/gode/blob/4379fb6b4fba4795c35d1e677b525c2bda320e96/src/script/script_instance.cpp#L38-L65)可供参考。其 JS 原型链查找属于语言插件内部，Core 不依赖 V8 或 N-API。

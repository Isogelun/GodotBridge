# GodotBridge

**面向标准版 Godot 的多语言脚本框架 · 架构与开发指南**

目标是在 Steam 下载的标准版 Godot 中，像挂载 GDScript 一样把 C#、Lua、C++ 或 TypeScript 脚本挂到节点上。开发者继续用熟悉的 IDE、编译器和包管理器。同一项目中的脚本可以互调，参与继承的语言还可以覆盖父类方法。

> **当前状态 · Lua 示例已可用**
> 仓库包含可编译的 SDK、Core GDExtension、Lua 语言插件和 `examples/lua` 示例。Godot 4.8 下的运行时、Inspector 保存、脚本模板和编辑器创建脚本流程已通过集成验收。

**按需求阅读**　[了解选型与取舍](docs/design-decisions.md) · [查找源码目录与分工](docs/project-structure.md) · [查看游戏项目示例](docs/game-workflow.md) · [接入新语言](docs/adapter-guide.md) · [验证实现](docs/delivery.md)

## 开发者会怎样使用它

假设游戏已有一个 C# 的 `Character` 基类，现在想给骑士增加护甲。开发者可以用 Lua 写派生类，把 `Knight.lua` 直接挂在节点上。场景中的 GDScript 仍然使用 Godot 的调用方式。

```gdscript
func _ready() -> void:
    $KnightA.call("receive_hit", 50)
    print($KnightA.get("health"))  # 预期 60
```

这里的生命值由 C# 保存，护甲由 Lua 保存。两个语言对象引用同一个节点。框架负责把 C# 内部的虚调用转到 Lua，并在 Lua 调用父类时回到 C# 的方法体。

查看[完整游戏目录与项目配置](docs/game-workflow.md#游戏目录)、[C# 和 Lua 源码](docs/adapter-guide.md#示例的预期源码)及[逐步调用过程](docs/architecture.md#方法调用时序)。长期目标还包括在同一条继承链中组合 C++、C#、TypeScript 和 Lua。

## 系统架构

Godot 只需加载一个 Core 扩展。开发者为项目选择语言插件，构建工具负责生成绑定、脚本模块和清单。虚线表示构建产物的交付路径。

```mermaid
flowchart TB
    engine["标准版 Godot · 场景树与脚本系统"]
    core["GodotBridge Core · C++20 GDExtension"]
    sdk["语言插件 SDK · 版本化 C ABI"]
    engine <-->|脚本资源与实例回调| core
    core <--> sdk
    sdk <--> cs["C# · CoreCLR"]
    sdk <--> lua["Lua · Lua VM"]
    sdk <--> cpp["C++ · 原生模块"]
    sdk <--> ts["TypeScript<br/>首选 Bun · 嵌入待验证"]
    sdk <--> other["社区语言插件"]
    tools["开发工具 · 分析与构建"] -.->|绑定、模块与清单| core
```

### 架构图导览

| 想了解的问题 | 对应图表 |
|---|---|
| 引擎如何调用语言插件？ | [Core 内部模块](docs/architecture.md#core-内部模块) · [语言插件接口](docs/adapter-guide.md#语言插件接口) · [四种语言的运行时](docs/adapter-guide.md#四种语言的运行时) |
| 不同语言如何共享同一个节点？ | [脚本实例生命周期](docs/architecture.md#脚本实例生命周期) · [跨语言继承](docs/architecture.md#跨语言继承) · [方法调用时序](docs/architecture.md#方法调用时序) |
| 修改脚本后如何生效？ | [API 与代理代码生成](docs/architecture.md#api-与代理代码生成) · [热重载与失败回退](docs/architecture.md#热重载与失败回退) |
| 哪些工作可以同时开展？ | [开发路线](docs/delivery.md#开发路线) |

## 从哪里开始

| 你负责的工作 | 先读 | 第一项交付 |
|---|---|---|
| 技术选型与规划 | [技术选型与取舍](docs/design-decisions.md) | 明确首版范围，记录平台和宿主的验证结论 |
| 框架工程与打包 | [仓库目录、依赖方向与发行包](docs/project-structure.md) | 建立可独立构建的 Core、SDK 和插件目标 |
| Godot 集成和 Core | [架构与运行模型](docs/architecture.md) | 在同一编辑器中注册两种语言，加载脚本并安全销毁实例 |
| C#、Lua、C++、TypeScript 或新语言 | [语言适配指南](docs/adapter-guide.md) | 用最小适配器跑通属性读写、方法调用和实例释放 |
| 绑定生成、编译器和 IDE | [语言适配指南](docs/adapter-guide.md) 与 [角色类元数据示例](docs/examples/character.json) | 从同一份类型描述生成声明和运行时转发代码 |
| 游戏开发、CLI 和编辑器 | [游戏项目与开发工作流](docs/game-workflow.md) | 让编辑器和 CLI 读取同一个配置，复现跨语言场景 |
| 测试、发布和项目协调 | [开发顺序与验收用例](docs/delivery.md) | 在标准 Godot 上复现每一项能力，记录失败条件 |

## 目录结构

以下为框架仓库的目标布局。当前已实现 C SDK、Core、Lua 适配器、示例与自动化测试。其他语言和跨语言继承仍在规划中。参见 [Windows 构建、部署与已知限制](docs/windows-setup-handoff.md#4-复查现有-lua-适配器)。

```text
GodotBridge/
├── core/                   GDExtension、脚本实例和跨语言分发
├── sdk/                    C ABI、C++ 封装和第三方插件示例
├── languages/
│   ├── csharp/             CoreCLR 宿主、托管桥接、Roslyn 生成器
│   ├── lua/                Lua C API、实例表、LuaLS 声明
│   ├── cpp/                编译、反射、项目动态库和注册代码
│   └── typescript/         静态分析、JS 绑定与 Bun 宿主验证
├── tools/                  CLI、类型模型、代码生成、构建、打包
├── editor/                 Godot 编辑器工具与导出插件
├── examples/               单语言和跨语言示例游戏
├── tests/                  单元、集成、兼容性和性能测试
├── thirdparty/             固定版本的 godot-cpp 等依赖
├── cmake/                  构建辅助模块
├── docs/                   设计、适配和验收文档
└── README.md
```

按任务找代码可查[改动应该落在哪里](docs/project-structure.md#改动应该落在哪里)。安装到游戏中的[插件发行包](docs/project-structure.md#插件发行包)和[游戏项目](docs/game-workflow.md#游戏目录)各有独立的目录约定。

## 核心决策

1. **独立开发 Core**。用 C++20、CMake 和 godot-cpp 构建一个 GDExtension。参考 Gode 的脚本资源、绑定生成和编辑器集成。Core 不链接任何特定语言的虚拟机。
2. **按需安装语言插件**。Core 与原生插件通过版本化 C ABI 通信，提供 C++ 封装。C++ 脚本和第三方语言插件都通过这套边界接入。
3. **复用 Godot 的对象模型**。一个节点挂一个脚本，由 Core 维护其逻辑身份。运行时以 Variant 语义交换数据，构建期用类型元数据描述继承、属性和方法。
4. **保留语言习惯**。普通调用尽量留在本语言内，Godot API 由绑定生成器提供。跨语言调用和虚方法覆盖由 Core 协调。优先支持外部 IDE。
5. **以 Godot 4.8 为最低目标版本**。首轮按 [Lua 任务单](docs/windows-setup-handoff.md) 在 Windows x64、Steam 标准版 Godot 4.8 上验证。低于 4.8 的版本不保证兼容。后续版本按实测结果列出支持范围，记录完整引擎版本和对应的 godot-cpp 提交。

## 语言路线

| 语言 | 首选实现 | 要先证明的事情 |
|---|---|---|
| C# | .NET 10 LTS、CoreCLR、Roslyn | 标准 Godot 无需 Godot .NET 编辑器和官方 GodotSharp 即可运行用户程序集 |
| Lua | Lua 5.4、官方 C API | 小型适配器能复用完整的节点生命周期，且两个节点状态互不影响 |
| C++ | Clang 或 MSVC、增量编译、项目动态库 | 将已有节点绑定到 C++ 脚本，用户无需手写 GDExtension 注册入口 |
| TypeScript | 首选完整 Bun 运行时，独立验证进程内嵌入 | 在 Godot 进程内调度 Bun，执行真正的 Bun API，正常退出且不阻塞主线程 |

**Bun 工具链与 Bun 运行时分别验收。** 构建工具优先考虑 TypeScript + Bun。仅用 Bun 转译 TypeScript，或使用 JavaScriptCore 执行 JavaScript，都不能标记为已支持完整 Bun。任何运行时替换都应明确记录兼容范围。

## 第一轮联合验收

在同一标准版 Godot 项目中，挂载两个 Lua 派生角色。C# 基类持有生命值，并从基类方法中调用 Lua 覆盖的虚方法。Lua 扣除护甲后调用父类实现。GDScript 从场景树发起攻击并读取结果。

**一次输入伤害 50，护甲 10，生命值从 100 变成 60，另一个角色保持 100。** 这个用例同时验证外部调用、反向虚分发、父类调用、共享状态和实例隔离。具体调用轨迹见[验收用例 X1](docs/delivery.md#x1)。

第一轮只需要少数手写绑定。C++ 模块加载和 Bun 嵌入可独立验证。完整 API 生成、运行时热重载、跨平台导出和社区插件分发在基础行为稳定后推进。

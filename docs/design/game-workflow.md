# 游戏项目与开发工作流

[文档中心](../README.md) · [新语言实操教程](../adapter-guide.md)

> **目标设计**　保留多语言规划和接口提案。当前可调用入口见 [ABI 0.4](../adapters/abi.md)，已落地的测试见[验收指南](../delivery.md)。

[首页](../../README.md) · [框架目录](project-structure.md) · [技术选型](decisions.md) · [语言适配](language-model.md)

目标读者是在 Steam 标准版 Godot 中制作游戏的开发者，以及负责编辑器、CLI 和外部 IDE 的贡献者。当前可按 [Lua 快速使用指南](../guides/lua-quick-start.md)运行示例。下面用 `MyGame` 说明多语言目标体验。**本页的 NuGet 包、`gbridge` 命令和 TOML 配置仍是设计草案。**

## 游戏目录

```text
MyGame/
├── project.godot
├── godotbridge.toml                     项目选用的语言与构建约定
├── addons/
│   └── godot_bridge/                    发行包中的 Core、插件和编辑器工具
├── scenes/
│   └── Main.tscn
├── scripts/
│   ├── Main.gd                          调用脚本并检查结果
│   ├── Character.cs                     C# 基类
│   ├── Knight.lua                       Lua 子类
│   ├── Mover.cpp                        原生脚本示例，可选
│   └── HealthView.ts                    UI 脚本示例，可选
├── MyGame.csproj                        C# 构建入口
├── package.json                         TypeScript 项目依赖
├── bun.lock                             使用 Bun 管理依赖时提交
├── tsconfig.json                        类型检查与项目声明索引
├── .godot/                              Godot 编辑器缓存
└── .godotbridge/                        本地生成，允许从源码重建
    ├── metadata/                        合并后的项目类型描述
    ├── generated/
    │   ├── csharp/                      引擎绑定与项目代理
    │   ├── lua/                         LuaLS 注解
    │   ├── cpp/                         注册、转发代码与头文件
    │   └── typescript/                  godot.d.ts、project.d.ts
    ├── build/windows-x86_64/debug/
    │   ├── csharp/                      MyGame.dll、符号和依赖
    │   ├── lua/                         脚本模块与依赖清单
    │   ├── cpp/                         GameScripts.dll 和调试符号
    │   ├── typescript/                  JS 产物和 source map
    │   └── manifest.json                当前一致的构建清单
    └── cache/                           增量编译缓存
```

上图展示四种语言全部启用后的目录。只启用 C# 和 Lua 时可省去 C++、TypeScript 的源码、配置和依赖。场景引用原始资源路径，例如 `res://scripts/Knight.lua`。缓存文件名变化时不应该修改场景。

| 进入版本控制 | 保持本地或通过构建恢复 |
|---|---|
| `project.godot`、场景、脚本、Godot 生成的资源 UID 辅助文件 | `.godot/`、`.godotbridge/`、`node_modules/`、编译器的 `bin/` 与 `obj/` 输出 |
| `godotbridge.toml`、语言项目文件、团队使用的依赖锁文件 | 本机 SDK 绝对路径、调试器端口、IDE 个人设置 |
| 已选版本的插件发行包，或可精确恢复该版本的依赖记录 | 从预设和清单恢复的临时打包目录 |

忽略编译目录时用准确的相对路径，避免用全局 `*.dll` 或 `bin/` 规则误排除插件自带的原生库。选择恢复安装的团队应在首次打开 Godot 前完成依赖恢复。

## 创建和配置项目

### 编辑器入口

1. 在标准版 Godot 创建项目，将[发行包](project-structure.md#插件发行包)放入 `addons/godot_bridge/`，检查项目能发现 Core 的 `.gdextension`。
2. 在项目设置的插件页面启用 GodotBridge 编辑器工具。语言面板列出已安装版本、实际运行时、可用能力与缺失依赖。先启用 C# 和 Lua。
3. 创建场景 `Main.tscn`，为两个子节点选择同一个 `Knight.lua`。基类 `Character.cs` 通过继承链加载，无需再为节点挂第二份脚本。
4. 从 Godot 打开源码时跳转到外部 IDE。保存后执行构建，构建成功再运行场景。编译失败时显示原始文件、行列与语言名称。

### CLI 入口

编辑器和 CLI 应使用同一项目配置与构建服务，避免产生两套依赖清单。下列命令约定展示操作顺序，供工具作者设计行为和错误提示。

```shell
gbridge init
gbridge add csharp
gbridge add lua
gbridge generate
gbridge check
gbridge build
```

| 拟议命令 | 应产生的结果 |
|---|---|
| `gbridge init` | 识别项目根目录，创建缺失配置，再次运行保留用户编辑 |
| `gbridge add <id>` | 检查插件与平台依赖、扩展名冲突和 ABI，成功后记录所选语言 |
| `gbridge generate` | 生成引擎绑定、项目代理和 IDE 类型信息，内容不变时不改写文件 |
| `gbridge check` | 检查工具链、签名、继承、外部依赖和运行时能力，失败返回非零退出码 |
| `gbridge build` | 自动执行过期的生成与编译步骤，检查所有产物后更新清单 |
| `gbridge watch` | 合并连续保存事件，增量构建，忽略生成目录。首版需要停止并重启游戏才能切换模块 |
| `gbridge export windows` | 使用项目的 Godot 导出预设，收集目标平台依赖并验证输出 |

### 项目配置草案

初始配置只启用 C# 和 Lua。`godot_version` 表示目标系列。实际构建清单还要记录选定的完整版本。最终配置键以未来的配置规范为准。

```toml
[project]
name = "MyGame"
godot_version = "4.8"
script_roots = ["res://scripts"]

[languages.csharp]
runtime = "coreclr"
target_framework = "net10.0"
project = "MyGame.csproj"

[languages.lua]
runtime = "lua54"

[bindings]
generate = true
cross_language = true
```

团队准备好新增语言时，再增加相应配置段。

```toml
[languages.cpp]
compiler = "msvc"
standard = "c++20"

[languages.typescript]
toolchain = "bun"
runtime = "bun"
tsconfig = "tsconfig.json"
```

`toolchain` 选择转译、构建和包管理工具，`runtime` 选择游戏进程中的执行后端。如果请求了 `runtime = "bun"` 而该平台未通过 [B1](roadmap.md#b1)，检查阶段应报告具体原因，不能默默换成另一个 JS 引擎。

## 从脚本到场景

### 最小项目：C# 与 Lua 共用一个角色

```text
Main                  Node · Main.gd
├── KnightA           Node · Knight.lua
└── KnightB           Node · Knight.lua
```

`Character.cs` 使用生成的 `Godot.Node` 和 `Export`。使用常见的 .NET SDK 项目，目标框架为 `net10.0`。构建工具需要把生成的绑定和托管桥接程序集显式加入项目。编辑器无需使用 Godot .NET 版，开发机仍需匹配的 .NET SDK。

[适配指南中的 C# 和 Lua 目标源码](language-model.md#示例的预期源码) 与 [character.json](examples/character.json) 使用相同的公开名和路径。`Main.gd` 从 Godot 一侧发起调用。

```gdscript
extends Node

func _ready() -> void:
    var knight := get_node("KnightA")
    knight.call("receive_hit", 50)
    print(knight.get("health"))     # 预期 60
    print($KnightB.get("health"))   # 预期 100
```

检查运行轨迹时，先确认两个 Knight 的 ObjectID 不同，再确认 KnightA 的 C# 和 Lua 表示指向同一个 owner。详细断言见 [X1](roadmap.md#x1)。

### 增加 C++ 移动脚本

将 `Mover.cpp` 挂在单独的 `CharacterBody2D` 节点上。这个例子采用生成的代理基类和标记语法。编译器与注册代码由工具管理。

```cpp
#include <godotbridge/script.hpp>

class Mover : public gb::CharacterBody2D {
public:
    GB_PROPERTY(Export)
    float speed = 200.0f;

    void _physics_process(double) override {
        set_velocity(gb::Vector2(speed, 0.0f));
        move_and_slide();
    }
};

GB_SCRIPT(Mover)
```

`gb::CharacterBody2D` 包装已有节点。编译产物是项目级 `GameScripts.dll`。保存文件后只重编受影响的翻译单元，链接失败要保留上次成功的模块，并明确提示正在使用旧构建。

### 增加 TypeScript 界面

为 `Main` 再添加一个挂载 `HealthView.ts` 的 `Label`。下面的目标 API 展示如何通过生成的项目代理从已有节点读取生命值。

```typescript
import { Label } from "godot";
import { Character } from "@godotbridge/project";

export default class HealthView extends Label {
    refresh(): void {
        const owner = this.get_node("../KnightA");
        const knight = Character.fromNode(owner);
        this.text = String(knight.health);
    }
}
```

`Character.fromNode` 是拟议的运行时转换入口。它需要检查脚本祖先链并复用已有的 owner，不能仅依靠 TypeScript 类型断言。为避免兄弟节点初始化顺序影响读数，在父节点的 `_ready` 中、攻击完成后调用 `$HealthView.call("refresh")`，预期显示 `60`。若后续接入 `health_changed` 信号，应在实例解绑时断开连接。

### 更长期的组合：四种语言参与同一条继承链

```text
Godot CharacterBody3D
└── C++ Character              保存生命值，声明虚方法 take_damage
    └── C# CombatCharacter     扣除护甲，再调用 C++ 父类实现
        └── TS Player          记录战斗事件，再调用 C# 父类实现
            └── Lua Knight     特殊减伤，再调用 TS 父类实现
```

这是独立于 X1 的后续验证场景。约定伤害是整数，Knight 先将输入 50 减半得到 25，CombatCharacter 再减去 10 点护甲，Character 最终扣除 15 点生命值。若起始生命值为 100，结果为 85。每层只应进入一次，且整条继承链只对应一个节点。前提是每对相邻语言都已经验证父类入口和反向虚调用。

## 外部 IDE 和包管理

| 开发环境 | 工具应生成或提供 | 断点与错误定位 |
|---|---|---|
| Visual Studio、Rider、VS Code 开发 C# | 标准 `.csproj`、生成代理、源码与程序集引用 | 托管调试器附加到运行游戏的进程，使用对应程序集的符号 |
| VS Code、Cursor 开发 Lua | LuaLS 库目录、类继承与方法注解 | Lua 错误保留源脚本路径与调用栈，断点能力由适配器声明 |
| Visual Studio、CLion 开发 C++ | 项目生成配置、头文件搜索路径、编译参数 | 原生调试器加载当前游戏模块的调试符号 |
| VS Code、Cursor、WebStorm 开发 TypeScript | `tsconfig.json`、`godot.d.ts`、`project.d.ts` 与运行时模块解析规则 | 按实际 JS 后端选择调试协议，用 source map 回到 TS 源码 |

NuGet、LuaRocks 和 Bun 各自管理语言依赖。原生包需要检查目标系统、CPU 架构和运行时 ABI。同一个包在开发机安装成功，不代表导出后一定能加载。C++ 项目所需的头文件、库和运行时 DLL 也应纳入构建和导出清单。

### 一份类型声明怎样服务多个 IDE

以 `Character.ReceiveHit(int)` 为例，C# 保留 PascalCase，公开名取自元数据中的 `receive_hit`。类型生成器可以从同一声明输出下面两份 IDE 提示。

```typescript
declare module "@godotbridge/project" {
    import { Node } from "godot";
    export class Character extends Node {
        static fromNode(owner: Node): Character;
        health: number;
        receive_hit(damage: number): void;
        take_damage(damage: number): void;
    }
}
```

```lua
---@class Character : Node
---@field health integer
local Character = {}

---@param damage integer
function Character:receive_hit(damage) end

---@param damage integer
function Character:take_damage(damage) end

return Character
```

IDE 声明只用于补全和诊断。运行时还要提供真实的 JS 模块与 Lua 代理，并检查 `int32` 范围。如果 IDE 可以跳转而游戏中无法导入，优先核对运行时模块映射和构建清单。

## 导出前排查

| 现象 | 优先核对 |
|---|---|
| 新建脚本时找不到 C# 或 TypeScript | 插件是否启用，扩展名与脚本类型是否已被其他实现占用 |
| Inspector 看不到继承属性 | 父类元数据是否已解析，占位实例是否返回包含父类的属性列表 |
| IDE 能补全但提示找不到方法 | 声明、转发入口与实际模块是否来自同一构建版本 |
| 修改后仍运行旧代码 | 最近一次构建结果、场景引用的资源路径、是否已按当前策略重启 |
| 编辑器可运行，导出游戏启动失败 | 目标平台动态库、托管运行时、依赖包、资源重映射是否齐全 |

最终检查应在没有开发 SDK 的干净环境中进行。运行同一场景并比较生命值、节点数量和退出日志，确认游戏没有读取开发机路径或隐式启动开发工具。

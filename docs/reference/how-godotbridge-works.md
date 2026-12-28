# GodotBridge 原理详解：从 Godot 节点到一门新语言

[文档中心](../README.md) · [运行 Lua 示例](../guides/lua-quick-start.md) · [动手写第一个插件](../adapters/first-plugin.md) · [适配器开发教程](../adapter-guide.md)

这篇文章面向第一次阅读 GodotBridge 源码的开发者。先跟踪一个问题：两个节点挂了同一份 `Character.lua`，为什么攻击 A 只会改变 A 的生命值？再沿相反方向看 Lua 如何读取键盘输入并移动 Node2D。理解这两条调用链后，就能判断接入 C# 时哪些模块可以复用，哪些必须重新实现。

> **阅读基线**　本文讲解 Windows x64、标准版 Godot 4.8、Lua 5.4.8、GodotBridge C ABI 0.4 对应的 Lua 实现。第十二章起的 C#、C++ 游戏脚本、TypeScript 和跨语言继承是设计推演。示意代码省略的检查不能从正式插件中删除。仓库更新后以 [SDK 头文件](../../sdk/c/include/godotbridge/godotbridge.h)和测试为准。

| 阅读目标 | 章节 |
|---|---|
| 了解框架为什么存在 | [一、职责](#purpose) · [二、Godot 脚本系统](#godot) · [三、实际架构](#system) |
| 理解启动和接口 | [四、启动与注册](#startup) · [五、C ABI](#abi) |
| 跟踪一份脚本 | [六、加载与挂载](#attach) · [七、Lua 对象模型](#lua) |
| 理解两个调用方向 | [八、Godot 调 Lua](#forward) · [九、Lua 调 Godot](#reverse) |
| 调试数据和内存 | [十、值转换](#values) · [十一、对象生命周期](#lifetime) |
| 开发另一门语言 | [十二、C# 接入推演](#csharp) · [十三、语言差异](#comparison) · [十四、改进方向](#next) |
| 对照仓库阅读 | [十五、源码路线与练习](#reading) |

<a id="purpose"></a>

## 一、为什么需要通用脚本框架

如果 Lua、C#、TypeScript 分别开发独立扩展，每种语言都要处理脚本注册、资源加载、节点挂载、Inspector、方法调用、对象释放和错误报告。运行时本身已经足够复杂，这些重复的引擎集成工作还会造成不同的行为约定。

GodotBridge 把重复的工作集中在 Core。每种语言只需跨过一条定义明确的接口边界，向上提供加载与调用能力，向下使用自己的执行环境。

```mermaid
flowchart TB
    G["标准版 Godot"] --> C["GodotBridge Core"]
    C --> A["版本化 C ABI"]
    A --> L["Lua 适配器"]
    L --> V["Lua 5.4.8"]
    A -.-> CS["C# 与 CoreCLR"]
    A -.-> CPP["C++ 项目模块"]
    A -.-> TS["TypeScript 与 JS 宿主"]
    A -.-> X["社区适配器"]
```

实线是本次讲解的 Lua 实现，虚线是后续接入方向。判断一段逻辑放在哪一层时，可以问：换掉 Lua 以后这条规则是否依然成立？例如，卸下脚本后旧回调应失效，适合由 Core 管理。解析 Lua 的冒号方法和维护 Lua 注册表引用则属于适配器。

<a id="godot"></a>

## 二、Godot 为什么允许第三方脚本语言

先看一份熟悉的 GDScript。

```gdscript
extends Node2D

@export var health: int = 100

func take_damage(damage: int) -> void:
    health -= damage
```

这里有三种容易混淆的对象。**Node** 是场景中已经存在的节点，持有位置、子节点和引擎身份。**Script** 是可共享的资源，描述源码、方法、属性和默认值。**ScriptInstance** 把这份资源绑定到一个具体对象，执行方法并保存该实例的变化。

```mermaid
flowchart TB
    NA["节点 CharacterA"] --> IA["脚本实例 A"]
    NB["节点 CharacterB"] --> IB["脚本实例 B"]
    IA --> R["共享脚本资源 Character.lua"]
    IB --> R
    IA --> VA["自己的 health = 50"]
    IB --> VB["沿用默认值 100"]
```

Godot 提供虚方法和回调，让扩展参与脚本系统。我们的类把这些回调转交给相应的语言实现。

| Godot 接口 | 仓库中的实现 | 引擎要问的问题 |
|---|---|---|
| [ScriptLanguageExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptlanguageextension.html) | `BridgeLanguage` | 语言叫什么，扩展名和模板是什么？ |
| [ScriptExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptextension.html) | `BridgeScript`、`BridgeLuaScript` | 可以挂到什么对象，有哪些公开成员？ |
| `GDExtensionScriptInstanceInfo3` | `BridgeScriptInstance`、`BridgePlaceholderInstance` | 如何读写属性、调用方法和释放这次绑定？ |
| [ResourceFormatLoader](https://docs.godotengine.org/en/4.8/classes/class_resourceformatloader.html) 与 ResourceFormatSaver | `BridgeScriptLoader`、`BridgeScriptSaver` | 谁能识别、加载和保存这份文件？ |
| EditorPlugin | [plugin.gd](../../examples/lua/addons/godot_bridge/plugin.gd) | 如何展示加载状态和提供编辑器菜单？ |

Godot 通过 [.gdextension 清单](../../examples/lua/addons/godot_bridge/godot_bridge.gdextension)找到原生库。`entry_symbol` 决定调用哪个导出函数，`compatibility_minimum` 声明最低引擎版本。查看当前清单时要注意 `reloadable` 的设置，编辑器重新扫描脚本和运行中替换原生 DLL 是两件不同的事。

<a id="system"></a>

## 三、当前仓库到底怎样分层

```text
GodotBridge/
├── core/                     Godot 的 GDExtension
│   ├── include/godotbridge/core/    类型与回调声明
│   └── src/
│       ├── godot/            入口与初始化
│       ├── script/           语言槽位、资源、实例和占位实例
│       ├── runtime/          插件发现、模块与运行时管理
│       ├── reflection/       脚本路径规则
│       ├── object/           带代次的实例表
│       └── interop/          数据转换和引擎访问
├── sdk/c/                    宿主服务表、插件函数表和共享数据结构
├── languages/lua/
│   ├── native/               VM 管理、源码扫描与值转换
│   └── runtime/              Lua 类、属性和引擎代理
├── tools/                    引擎 API 查询表生成器
├── examples/lua/             可打开的项目和部署工具
├── tests/                    模拟宿主、生成器与真实 Godot 测试
└── thirdparty/               Lua 和 godot-cpp 等构建输入
```

```mermaid
flowchart TB
    G["Godot · 场景树、资源、Inspector、GDScript"]
    subgraph Core["gb_core.dll"]
        S["语言与脚本资源"] --> I["运行实例或占位实例"]
        I --> R["LanguageRuntime"]
        P["PluginManager"] --> R
        R --> H["实例表与值句柄表"]
        E["engine_access"] --> H
    end
    subgraph Plugin["gb_lang_lua.dll"]
        A["原生适配器"] --> Scan["声明扫描器"]
        A <--> VM["Lua VM 与辅助脚本"]
    end
    G --> S
    G --> I
    R -->|GB_PluginApi| A
    A -->|GB_HostApi| E
    E -->|原生对象与 Variant 操作| G
    Gen["构建时生成的查询表"] -.-> E
```

图里有两条动态库边界。Godot 认识 `gb_core.dll` 的 GDExtension 入口。Core 认识 `gb_lang_lua.dll` 的语言插件入口。SDK 是两者约定的数据结构和函数签名，当前没有第三个必须加载的 SDK 运行时库。

[根构建文件](../../CMakeLists.txt)允许用 `GB_BUILD_CORE=OFF` 关闭 Core 构建。这解释了为什么可以先用独立宿主测试 Lua 插件，再启动 Godot 检查编辑器和游戏行为。

<a id="startup"></a>

## 四、从 Godot 启动到 Lua 可执行

### 4.1 引擎加载 Core

[entry.cpp](../../core/src/godot/entry.cpp) 的 `gdextension_entry` 安装初始化和终止回调。在 SCENE 初始化级别，相关引擎类已经可用。初始化函数主要做三件事。

1. 注册 `BridgeCore`，开放状态和诊断接口。
2. 调用 `register_language_classes`，登记公共脚本类和编译期语言槽位对应的资源类。
3. 启动 `PluginManager`，注册每种语言的引擎对象并发现动态库。

### 4.2 编译期槽位和运行期清单

[language_slots.inc](../../core/src/script/language_slots.inc) 中的 Lua 登记如下。

```cpp
GB_LANGUAGE(BridgeLuaScript, "lua", "Bridge Lua", "lua")
```

当前 [Lua 插件清单](../../languages/lua/plugin.json) 的内容如下。其库路径相对于清单所在目录。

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

```mermaid
flowchart TB
    A["Godot 加载 gb_core.dll"] --> B["注册公共类与脚本资源类"]
    B --> C["按槽位注册语言、加载器和保存器"]
    C --> D["扫描 languages 下的插件清单"]
    D --> E{"版本和平台库可用？"}
    E -->|否| X["记录诊断并继续处理其他清单"]
    E -->|是| F["加载 DLL 并调用 gb_plugin_init"]
    F --> H{"函数表校验和初始化成功？"}
    H -->|否| X
    H -->|是| I{"ID 唯一且槽位匹配？"}
    I -->|否| X
    I -->|是| J["绑定运行时，允许执行脚本"]
```

[PluginManager::startup](../../core/src/runtime/runtime.cpp) 先向 Godot 注册语言对象，随后才扫描清单。因此**菜单里能选择 Bridge Lua，并不能证明 Lua 运行时已经加载**。如果只复制了插件 DLL，Core 中却没有相应脚本资源类，也无法加入全新的语言。现阶段新增语言需要登记槽位并重新编译 Core。

### 4.3 现场诊断

[bridge_core.cpp](../../core/src/bridge_core.cpp) 提供了一组 GDScript 可调用的静态方法。以下代码可以放进挂有 GDScript 的父节点，假设它有一个已挂 Lua 的 CharacterA 子节点。

```gdscript
extends Node

func _ready() -> void:
    print(BridgeCore.get_build_info())
    print(BridgeCore.get_languages())
    print(BridgeCore.get_stats())
    var handle := BridgeCore.get_instance_handle($CharacterA)
    print(BridgeCore.is_instance_valid("lua", handle))
    print(BridgeCore.get_last_error())
```

先确认构建版本，再看 `loaded` 和清单路径，最后查实例与诊断。如果连 `BridgeCore` 类都找不到，先检查 Core 的扩展清单和 DLL。编辑器工具负责展示状态和生成解决方案，无法替代缺失的原生入口。

<a id="abi"></a>

## 五、SDK 如何把两份 DLL 连接起来

跨动态库直接暴露 C++ 类、STL 容器和异常会引入编译器、标准库、对象布局和内存释放方的耦合。我们用版本化 C ABI 定义双方能读写的结构和函数指针，约定同一平台的布局、调用约定及所有权。语言私有对象仅由创建方解释。

```mermaid
flowchart LR
    C["Core"] -->|GB_PluginApi · 加载、实例化、调用| P["语言插件"]
    P -->|GB_HostApi · 解析节点、访问引擎、上报错误| C
```

在 [SDK 原始声明](../../sdk/c/include/godotbridge/godotbridge.h) 中，两张表都以 `abi_major`、`abi_minor` 和 `struct_size` 开头。Core 分配输出表并写入容量，再调用统一入口。

```c
GB_Status gb_plugin_init(const GB_HostApi *host, GB_PluginApi *out_plugin);
```

### 5.1 插件提供的九个必需入口

| 入口 | Lua 的具体实现职责 |
|---|---|
| `initialize` | 建立 VM、复制所需宿主服务并准备辅助函数 |
| `shutdown` | 关闭运行时并释放上下文 |
| `load_module` | 加载源码并取得脚本类表 |
| `release_module` | 释放模块持有的类引用 |
| `create_instance` | 为一个已有节点建立独立实例表 |
| `destroy_instance` | 解除该实例的 Lua 注册表引用 |
| `invoke_declared` | 查找已命名方法、传递参数、执行并返回状态 |
| `get_property` | 读取实例属性或默认值 |
| `set_property` | 校验后更新实例状态 |

可选入口中，Lua 提供 `scan_source`、`has_method`、`query_stats`。`tick` 为空。Godot 会调用节点的 `_process`，无需再人为给每个节点派发一次。将来带事件循环的运行时可在 `tick` 中推进待办任务。

### 5.2 宿主提供的三个入口

| 入口 | 插件使用场景 |
|---|---|
| `resolve_owner` | 由有效的脚本实例句柄查找 owner 身份 |
| `report_error` | 上报脚本路径、类型、方法、位置和消息 |
| `engine_access` | 请求执行原生 API 操作，包括复杂值的克隆和释放 |

### 5.3 为什么函数表要有大小

假设新 SDK 在表尾添加一个函数，老调用者可能只分配了前半部分空间。插件必须检查容量，不能直接把新版结构整体写给旧宿主。读取可选字段时先判断该字段是否在有效范围内，再检查函数指针。清单版本还必须与插件返回的版本对应。

[Lua 入口实现](../../languages/lua/native/plugin.cpp)先校验表，再写入函数指针。宿主服务表的传入地址可能来自临时变量，长期使用时应复制所需字段并保留正确的 `host_context`。能力位、函数表长度和具体行为测试各有用途，当前 Lua 能力位为零也能通过引擎 API 使用命名 Callable。详情见 [ABI 0.4 参考](../adapters/abi.md)。

<a id="attach"></a>

## 六、Character.lua 怎样挂到节点上

这是[示例脚本](../../examples/lua/scripts/Character.lua)的主体。

```lua
local Character = class("Character")

Character.health = export(100)
Character.title = export("unnamed")

function Character:receive_hit(damage)
    self:take_damage(damage)
end

function Character:take_damage(damage)
    self.health = self.health - damage
end

function Character:describe()
    return self.title .. ":" .. self.health
end

return Character
```

### 6.1 识别文件并扫描声明

当项目加载 `res://scripts/Character.lua` 时，[资源加载器](../../core/src/script/script_classes.cpp)按扩展名和[脚本根目录](../../core/src/reflection/script_path.cpp)检查路径。`godotbridge/script_roots` 默认覆盖项目根，插件、模板、缓存及依赖目录等有排除规则。脚本语言中的普通辅助文件未必是可挂载的节点脚本。

`BridgeScript::set_source` 通过 `scan_source` 请求[静态扫描器](../../languages/lua/native/source_scan.cpp)返回声明。扫描器通过访问器逐条提交数据，Core 按 `kind` 读取对应字段并复制需要长期保存的信息。

| 扫描结果 | 这个示例中的内容 |
|---|---|
| 类名 | Character |
| 导出属性 | health 默认 100，title 默认 unnamed |
| 方法 | receive_hit、take_damage、describe |
| 附加信息 | 显式参数数量、声明所在行等 |

这里容易踩到两个坑。只有方法的类要从方法声明读取类型名，不能假设一定存在属性。未提供扫描入口时可以退回文件名，但 Inspector 缺少声明。扫描已经执行却没有返回类名时，当前实现会拒绝挂载。空类和辅助模块的区分仍需完善。

### 6.2 编辑器和游戏使用不同的实例

```mermaid
flowchart TB
    F["Character.lua"] --> L["加载器和路径检查"]
    L --> R["脚本资源与静态声明"]
    R --> M{"编辑器环境？"}
    M -->|是| PH["BridgePlaceholderInstance"]
    PH --> UI["Inspector 显示默认值与场景覆盖值"]
    M -->|否| N["校验已有 Node，分配实例句柄"]
    N --> MOD["获取或复用模块"]
    MOD --> OBJ["创建插件对象"]
    OBJ --> API["script_instance_create3"]
```

**编辑期**用 `BridgePlaceholderInstance` 展示和保存每个节点自己的属性覆盖值。读取声明不应执行用户脚本的游戏逻辑。插件自身的 VM 可能早在初始化阶段就已建立。

**游戏期**用 `BridgeScriptInstance` 承接引擎回调。先校验 owner 为 Node 或其子类，构造时分配实例句柄，随后在 `finish` 中取得模块、创建插件对象，再将回调表交给引擎。失败时清理已创建的对象。

[编辑器测试](../../tests/integration/editor.gd)保存并重开后曾得到 `A2_PASS A=73 B=100 plugin_instances=0`。这组值同时检查了场景覆盖值、节点隔离和游戏实例数。

<a id="lua"></a>

## 七、Lua VM 怎么实现类、实例和属性

### 7.1 运行时代码从哪里来

[Lua 构建脚本](../../languages/lua/CMakeLists.txt)将 Lua 5.4.8 源码编译为静态库，将 `gb_runtime.lua` 转为字节数组，再与适配器的原生代码链接。因此用户使用配套插件时，无需另装系统 Lua。修改辅助脚本后要重新构建和部署语言 DLL。

```mermaid
flowchart LR
    Source["Lua 源码"] --> Lib["gb_lua 静态库"]
    Helper["gb_runtime.lua"] --> Bytes["嵌入字节数组"]
    Bytes --> DLL["gb_lang_lua.dll"]
    Lib --> DLL
    Native["plugin.cpp、source_scan.cpp、value.cpp"] --> DLL
```

### 7.2 同一份模块如何保存两份状态

`class` 和 `export` 来自 [gb_runtime.lua](../../languages/lua/runtime/gb_runtime.lua)。类表存放方法，`_gbExports` 保存导出默认值，`_gbBase` 可指向 Lua 父类。每个实例有独立元表，元表内的 `_gbStorage` 保存这个实例的写入值。

```text
Character 类表
├── _gbExports           health = 100，title = "unnamed"
├── receive_hit / take_damage / describe
├── CharacterA 的实例    _gbStorage.health = 50
└── CharacterB 的实例    _gbStorage 中没有 health，读取默认值 100
```

图中最后两行表示实例引用同一份类定义。类表没有持有这两个实例字段。实例表本身保持为空，属性写入走 `__newindex`，后续重复赋值也能继续做类型检查。

### 7.3 追踪 self.health 与 self.position

| 表达式 | 实际路径 |
|---|---|
| `self.health` | `instance_index` 先查实例存储，再查类的导出默认值与成员 |
| `self.health = 50` | `instance_newindex` 检查导出默认值的种类，再写入实例存储 |
| `self:take_damage(50)` | 查到类成员，在 Lua 内部执行，传入当前 self |
| `self.position` | 脚本侧找不到同名成员时转给引擎查询原生属性 |
| `self.position = v` | 识别为原生属性后向 Core 发送 SET 请求 |

模块级变量和类表上的可变对象仍可能共享。要保持角色状态隔离，应明确哪些数据属于类，哪些数据随实例创建和销毁。

<a id="forward"></a>

## 八、Godot 如何调用 Lua

从 [Main.gd](../../examples/lua/Main.gd) 的关键调用开始。

```gdscript
func _ready() -> void:
    $CharacterA.call("receive_hit", 50)
    assert($CharacterA.get("health") == 50)
    assert($CharacterB.get("health") == 100)
    assert($CharacterA.call("describe") == "unnamed:50")
```

```mermaid
sequenceDiagram
    participant G as Godot
    participant S as BridgeScriptInstance
    participant R as LanguageRuntime
    participant P as Lua 插件
    participant L as Lua VM
    G->>S: call receive_hit(50)
    S->>S: 编码 Variant 参数
    S->>R: invoke
    R->>P: invoke_declared
    P->>L: 查方法并压入 self 和参数
    P->>L: lua_pcall
    L->>L: take_damage 写 A 的 health
    L-->>P: 方法完成
    P-->>R: 状态码和返回值
    R-->>S: 结果
    S-->>G: 解码结果与调用状态
    G->>S: 另一次 get health
    S-->>G: 50
```

[实例回调](../../core/src/script/script_instance.cpp)把方法名与参数编码为 SDK 请求。

```c
typedef struct GB_InvokeRequest {
    GB_Str method;
    uint32_t argc;
    const GB_Value *args;
} GB_InvokeRequest;
```

`method` 是带长度的 UTF-8 字符串，`argc` 是显式参数数量。这里参数只有一个整数 50，Lua 的 self 由适配器另行压栈。`receive_hit` 没有直接返回生命值，后续 `get` 才读取到 50。

[Lua 插件](../../languages/lua/native/plugin.cpp)使用 [lua_pcall](https://www.lua.org/manual/5.4/manual.html#lua_pcall)进行受保护调用，读取结果后恢复栈顶。方法缺失返回 `GB_ERROR_NOT_FOUND`，使引擎仍有机会尝试原生方法。脚本抛错则提交诊断并返回 `GB_ERROR_SCRIPT_EXCEPTION`。在当前[错误映射](../../core/src/interop/value.cpp)中，后者被当作已经分派，脚本侧通常得到空值。因此不能只看返回值来判断是否发生异常。

<a id="reverse"></a>

## 九、Lua 又如何调用 Godot

[WasdPlayer.lua](../../examples/lua/scripts/WasdPlayer.lua)中既有 Lua 内部运算，也有对原生节点、输入单例和数学类型的访问。

```lua
local WasdPlayer = class("WasdPlayer")

WasdPlayer.speed = export(240.0)

function WasdPlayer:_process(delta)
	local direction = Vector2(0, 0)

	if Input.is_action_pressed("move_left") then
		direction.x = direction.x - 1
	end
	if Input.is_action_pressed("move_right") then
		direction.x = direction.x + 1
	end
	if Input.is_action_pressed("move_up") then
		direction.y = direction.y - 1
	end
	if Input.is_action_pressed("move_down") then
		direction.y = direction.y + 1
	end

	if direction.length() > 0 then
		direction = direction.normalized()
		self.position = self.position + direction * self.speed * delta
	end
end

return WasdPlayer
```

### 9.1 两个生成器共享同一份输入

Godot 的 API JSON 描述类、继承、成员、单例、常量和内置类型。[Core 构建规则](../../core/CMakeLists.txt)将匹配版本的 API 文件同时提供给 godot-cpp 与[项目生成器](../../tools/generate_engine_api.py)。

```mermaid
flowchart TB
    Input["Godot API JSON"] --> Cpp["godot-cpp 生成器"]
    Input --> GB["generate_engine_api.py"]
    Cpp --> Bind["C++ 引擎绑定"]
    GB --> Inc["engine_api.inc"]
    GB --> Json["engine_api.json · 检查与版本比较"]
    Bind --> Core["gb_core.dll"]
    Inc --> Core
```

生成的查询表描述引擎有什么能力，用户脚本扫描描述角色自己有哪些方法。两者来源不同。早期 4.8 生成记录中有 21,812 个成员条目，代表生成范围，不能推断所有接口均已逐个验证。更新引擎时应重新运行[生成器回归测试](../../tests/unit/engine_api.py)。

### 9.2 统一请求如何表达不同操作

```c
typedef struct GB_EngineRequest {
    GB_EngineOp op;
    GB_InstanceHandle instance;
    GB_Str singleton;
    const GB_Value *builtin;
    GB_Str name;
    uint32_t argc;
    const GB_Value *args;
} GB_EngineRequest;
```

[engine.cpp](../../core/src/interop/engine.cpp) 按操作选择目标和参数。常规引擎请求在主线程处理，参数上限为 64。没有名称的请求也要提供非空的字符串地址。

| 操作后缀，统一前缀为 `GB_ENGINE_` | 用途 | Lua 中的例子或触发时机 |
|---|---|---|
| GET / SET | 成员读写 | `self.position` 与位置写回 |
| CALL | 调用原生方法 | `self:get_node("Target")` |
| GLOBAL | 解析全局名称 | `Input`、`Vector2` |
| CONSTRUCT | 创建引擎值或实例 | `Vector2(100, 200)` |
| INDEX / ASSIGN | 索引读写 | `array[0]`、`array[0] = 1` |
| OPERATOR | 运算符 | 向量加法、乘法 |
| STRINGIFY | 格式化引擎值 | `tostring(v)` |
| UTILITY | 引擎工具函数 | `is_instance_valid(target)` |
| CLONE / RELEASE | 持有和释放复杂值 | 保留借用参数、回收 userdata |

```mermaid
sequenceDiagram
    participant L as Lua
    participant A as Lua 适配器
    participant C as Core
    participant G as Godot
    L->>A: Vector2(100, 200)
    A->>C: CONSTRUCT
    C->>G: 创建向量
    G-->>C: Variant
    C-->>A: 值句柄
    A-->>L: userdata
    L->>A: self.position = v
    A->>C: SET 位置
    C->>C: 解析 owner 并检查参数
    C->>G: 写入原生属性
    G-->>C: 完成
    C-->>A: GB_OK
    A-->>L: 赋值完成
```

这里省略首次查找全局名称和属性探测。实际移动时，`self.speed` 来自 Lua 导出属性，`self.position` 来自 Node2D。测试从横坐标 640 开始，向右移动 0.5 秒，速度 240，预期横坐标 760。斜向输入先归一化，避免移动速度随方向变化。参见[移动与复杂值测试](../../tests/integration/runtime.gd)。

**语法细节**　脚本对象的方法可以用冒号。引擎返回的值方法使用点调用，例如 `direction.normalized()`。修改向量副本后要写回节点。更多容器、信号和版本规则见[引擎 API 指南](engine-api.md)。

<a id="values"></a>

## 十、Variant、GB_Value 与语言类型

一次普通调用涉及三层表达。Godot 传入 Variant，Core 编码为 `GB_Value`，插件再转换为 Lua 值。返回时反向处理。SDK 的类型标记决定如何读取数据联合体。

```c
typedef struct GB_Value {
    GB_ValueType type;
    GB_ValueData data;
} GB_Value;
```

| Godot 值 | ABI 0.4 普通方法参数 | Lua 表示 |
|---|---|---|
| Nil | `GB_TYPE_NIL` | nil |
| Bool | `GB_TYPE_BOOL` | boolean |
| Int | `GB_TYPE_INT`，64 位整数 | integer |
| Float | `GB_TYPE_FLOAT`，双精度 | number |
| String | `GB_TYPE_STRING`，带字节长度 | string |
| Vector2、Vector3、容器、有效对象等复杂值 | 通常为 `GB_TYPE_VARIANT` | 带元方法的 userdata |

`GB_TYPE_INSTANCE` 可以表示需要解析到活节点的脚本实例。`GB_TYPE_METHOD`、`GB_TYPE_CLASS`、`GB_TYPE_UTILITY` 和 `GB_TYPE_ENUM` 也可用于名称解析。枚举中存在 `GB_TYPE_VECTOR2`，但 ABI 0.4 常规方法的复杂值路径使用句柄。脚本属性读写另走 `ValueArena`，方法支持复杂参数并不等于 Inspector 可以导出任意 Variant。

### 临时参数为什么要克隆

1. Core 在运行时值表登记一个复杂参数，传给插件的是借用句柄。
2. Lua 适配器请求 `GB_ENGINE_CLONE`，为 userdata 取得一份可以自己释放的记录。
3. 方法返回后，Core 丢弃用于这次调用的临时参数记录。
4. Lua 回收 userdata 时请求 `GB_ENGINE_RELEASE`，移除自己持有的记录。

克隆句柄不保证数组或字典内容被深复制。返回字符串也有时限，下一次引擎调用之前要复制进语言自己的字符串。可对照 [Core 值处理](../../core/src/interop/engine.cpp)、[Lua 值转换](../../languages/lua/native/value.cpp)和[复杂值夹具](../../tests/fixtures/lua/Variants.lua)。

<a id="lifetime"></a>

## 十一、谁拥有对象，什么时候可以释放

先区分三个不同的问题。

| 身份 | 它回答的问题 | 典型失效原因 |
|---|---|---|
| Godot ObjectID | 场景中的那个节点还在吗？ | 节点销毁 |
| 语言 ID 与 InstanceHandle | 节点还挂着原来那次脚本实例吗？ | 卸载、重挂或节点销毁 |
| 运行时内的 Variant 句柄 | 适配器还合法持有这个值吗？ | 借用结束、显式释放或运行时关闭 |

### 11.1 换脚本时节点可能还活着

节点执行 `set_script(null)` 后，原先的 ObjectID 可能依然有效。仅凭节点 ID 派发延迟任务，就可能把旧回调交给后来挂上去的脚本。为此，[InstanceTable](../../core/src/object/instance_table.cpp)把槽位和代次编码进 64 位整数。

```text
高 32 位 = generation        低 32 位 = index + 1
handle = (uint64_t(generation) << 32) | (index + 1)
第一次使用槽位 0     1 × 2^32 + 1 = 4294967297
第二次使用槽位 0     2 × 2^32 + 1 = 8589934593
```

旧句柄在复用槽位时仍会因代次不符被拒绝。句柄表属于各个运行时，调用者也要保留语言 ID。A4 的测试回调显式检查有效性，这不能保证所有信号都会自动解除绑定。

### 11.2 运行实例的创建与退出顺序

```mermaid
flowchart TB
    A["校验已有 Node"] --> B["构造脚本实例，分配句柄"]
    B --> C["获取或复用脚本模块"]
    C --> D["创建语言对象"]
    D --> E["登记实例并交给 Godot"]
    E --> F["卸下脚本或销毁节点"]
    F --> G["标记失效，释放插件对象"]
    G --> H["归还槽位并递增代次"]
    H --> I["脚本资源在适当时机释放模块引用"]
    I --> J{"引用归零？"}
    J -->|是| K["释放模块"]
    J -->|否| L["保留可复用模块"]
```

这里按 [BridgeScriptInstance 构造器及 finish](../../core/src/script/script_instance.cpp) 的实际顺序排列。资源缓存可能让模块比节点活得更久。整体退出时，Core 先拒绝新的请求、撤销登记，再清理剩余实例与模块，调用插件 shutdown，清空值表，最后卸载库。

### 11.3 怎样判断有没有泄漏

普通 Node 归场景管理，语言包装对象不能随意释放它。RefCounted 资源可由 Variant 保持引用。Lua 使用注册表保活实例，销毁时解除引用。命名 Callable 连接到仍存活的信号源时应显式断开。

[历史复测记录](lua-runtime.md#abi-04-复测记录)中，100 次场景装卸前后模块数和活动实例数回到零，语言引用数均为 5。应比较初始化后的基线，而非一律要求所有计数为零。VM 堆和复杂值句柄需单独检查，现有统计也不涵盖全部引擎信号连接。

<a id="csharp"></a>

## 十二、接入一门新语言：以 C# 为例

以下是开发推演。用户目标是在 Steam 标准版 Godot 中挂载 C# 脚本。开发机仍需 .NET SDK，运行时还需可发现或随包部署的 .NET 环境。

### 1. 先确定行为契约

先实现与 Character.lua 等价的脚本。保留 `health`、`title`、`receive_hit`、`describe` 四个公开名，让同一套 GDScript 断言跨语言复用。不要把 Lua 的 class、export 或元表机制写进公共 ABI。

### 2. 划分语言内部模块

```text
languages/csharp/                  拟议目录
├── CMakeLists.txt
├── plugin.json
├── native/                       插件入口、.NET 宿主、值转换
├── managed/                      托管对象和程序集管理、异常、主线程调度
├── generators/                   Roslyn 分析、元数据和转发入口
└── bindings/                     C# 风格的 Godot API
```

### 3. 添加资源槽位

在现有 Lua 槽位旁增加拟议的 `GB_LANGUAGE(BridgeCSharpScript, "csharp", "Bridge C#", "cs")` 并重新编译 Core。注册前检查脚本类型、语言名和扩展名冲突。若目标编辑器已有其他实现占用 .cs，应明确报告冲突。

### 4. 提供语言清单

```json
{
  "id": "csharp",
  "display_name": "Bridge C#",
  "script_type": "BridgeCSharpScript",
  "extension": "cs",
  "abi": { "major": 0, "minor": 4 },
  "entry": "gb_plugin_init",
  "libraries": { "windows-x86_64": "bin/windows-x86_64/gb_lang_csharp.dll" },
  "capabilities": []
}
```

这份清单只描述接入点，不能单独启用 C#。还需可定位的运行时依赖、完整函数表、匹配的构建产物和语言模板。

### 5. 单独验证托管

```mermaid
flowchart TB
    Core["GodotBridge Core"] --> Native["C# 原生插件"]
    Native --> Locate["nethost 定位 hostfxr"]
    Locate --> Runtime["hostfxr 初始化 CoreCLR"]
    Runtime --> Bridge["托管桥接程序集"]
    Bridge --> Game["用户程序集与脚本类型"]
    Game --> Instance["与已有节点绑定的托管对象"]
```

从 [Microsoft 原生托管教程](https://learn.microsoft.com/zh-cn/dotnet/core/tutorials/netcore-hosting)开始。首先证明能调用一个托管方法并安全返回，再验证缺失依赖时的错误。进程级 CLR 与程序集加载上下文有不同的生命周期。卸载一组脚本不能假设整个 CLR 都能关闭再重启。

### 6. 映射九个必需入口

| 协议职责 | C# 适配方案 |
|---|---|
| initialize / shutdown | 初始化宿主、绑定托管入口，退出时释放插件持有的上下文 |
| load_module / release_module | 定位程序集与脚本类型，管理模块引用 |
| create_instance / destroy_instance | 创建绑定已有 owner 的对象，持有并释放托管句柄 |
| invoke_declared | 通过生成的调用入口执行目标方法，捕获异常并上报 |
| get_property / set_property | 映射公开名，校验数值范围，访问托管属性 |

不能把可能被 GC 移动的裸引用当成永久 C 指针。后台终结器也不应直接访问 Godot。主线程消费待释放列表前要检查运行时及对象身份。

### 7. 为外部 IDE 和运行时生成绑定

以下是目标写法，项目目前没有提供这套可编译的 C# 绑定。

```csharp
using Godot;

public partial class Character : Node
{
    [Export] public int Health { get; set; } = 100;
    [Export] public string Title { get; set; } = "unnamed";

    public void ReceiveHit(int damage) => Health -= damage;
    public string Describe() => $"{Title}:{Health}";
}
```

由生成器明确登记 `Health → health` 和 `ReceiveHit → receive_hit` 等映射。IDE 声明提供补全，运行时入口执行真实转发。项目若使用自己的 Godot 绑定，需要逐项验证源码兼容性，不能直接承诺官方 GodotSharp 程序集兼容。

### 8. 复用 Godot 端断言

先把[回归场景](../adapters/checklist.md#最小回归场景)的语言标识和脚本路径换成 C#，跑通双实例与解绑检查。再跑 Inspector 保存、错误恢复、引擎访问、缺库和 GC 压力用例。当前 Lua 测试驱动包含 Lua 路径、类名和错误文本，需要显式参数化。仅运行现有 Lua CTest 无法验证新插件。

<a id="comparison"></a>

## 十三、语言间哪些能力能共享

| 环节 | Lua 已有实现 | C# 候选 | C++ 脚本候选 | TypeScript 候选 |
|---|---|---|---|---|
| 执行环境 | Lua 5.4.8 | CoreCLR | 项目动态库 | 优先研究 Bun |
| 脚本产物 | Lua 源码 | 程序集 | 编译并链接的原生模块 | TS 或转译后的 JS |
| 静态声明 | 自研扫描器 | Roslyn | 标记与 Clang AST | TypeScript Compiler API |
| 对象保活 | 注册表引用 | 托管句柄 | 显式所有权、RAII | JS 引擎引用 |
| 方法调用 | lua_pcall | 托管入口 | 函数指针 | JS 函数 |
| 失败处理 | 受保护调用 | 托管异常捕获 | ABI 边界捕获 | JS 异常转换 |
| 开发工具 | LuaLS 等 | VS、Rider | VS、CLion | VS Code、Cursor 等 |

Core 负责资源识别、实例回调、句柄、错误和引擎访问的共同约定。语言作者负责声明采集、构建产物、方法和属性语义、运行时对象保活。编写 Core 使用 C++ 与玩家能直接挂载 .cpp 脚本是两种能力。使用 Bun 转译 TypeScript 和在 Godot 进程中托管 Bun 也要分开验收。

<a id="next"></a>

## 十四、架构下一步应该验证什么

| 问题 | 当前约束 | 下一步验证 |
|---|---|---|
| 动态语言注册 | 资源类型依赖编译期槽位 | 第二门语言先显式登记，再研究无需重编 Core 的动态注册 |
| 语言特例 | 模板、关键字和部分 IDE 文件筛选仍含 Lua 规则 | 对照两种语言的创建对话框，抽出模板、标识符和文件识别服务 |
| 编译产物失效 | GB_ModuleDesc 只有类型键、路径和源码 | 只改被依赖的文件，验证新程序集与旧缓存如何区分 |
| 统一脚本类型 | 原生基类固定为 Node，父脚本查询为空，继承检查返回 false | 先建立跨语言类型键和签名校验，再讨论虚方法槽与父类入口 |
| 跨语言继承 | 现有方法按名称分派，Lua 的父类查找只在 VM 内生效 | 先做多节点互调，再做同一实例上的反向虚调用和 super |

最后一项特别值得区分。两个独立节点之间可以借助 Godot 的 `Object.call` 互发请求。要让 C# 父类内部的虚方法进入 Lua 子类，则要有可覆盖的代理入口和统一分派。Lua 返回父类时还得精确指定父类方法体，防止再次进入同一覆盖方法。

```text
当前 Lua 测试      输入 50 → 扣除 50 → 剩余 50
未来 X1 继承测试   输入 50 → Lua 护甲抵消 10 → C# 扣除 40 → 剩余 60
```

两条路径的起始生命值都是 100。后一条还要检查每个实现只执行一次。详见 [X1 与反方向 X3](../design/roadmap.md#x1)。

```mermaid
flowchart TB
    A["Lua 单语言基线 · 已验证"] --> B["C# 单独接入"]
    B --> C["同项目加载与缺库隔离"]
    C --> D["跨节点方法调用"]
    D --> E["统一声明与可执行代理"]
    E --> F["跨语言覆盖与父类调用"]
    F --> G["根据两种语言的证据修订 SDK"]
    G --> H["进一步验证 C++ 与 TypeScript"]
```

这是建议的验证顺序。实际取舍见[设计决策](../design/decisions.md)，Bun 的进程内嵌入可以单独预研。

<a id="reading"></a>

## 十五、怎样阅读源码并亲手验证

沿着一条调用链读代码，每次只追一个问题。

| 顺序 | 文件 | 阅读时找什么 |
|---|---|---|
| 01 | [godotbridge.h](../../sdk/c/include/godotbridge/godotbridge.h) | 两张函数表分别由谁填写？ |
| 02 | [entry.cpp](../../core/src/godot/entry.cpp) | 引擎在哪个初始化级别进入 Core？ |
| 03 | [language_slots.inc](../../core/src/script/language_slots.inc) | 哪些脚本资源类型在编译时就已确定？ |
| 04 | [runtime.cpp](../../core/src/runtime/runtime.cpp) | 如何发现插件、检查表大小和复用模块？ |
| 05 | [script_classes.cpp](../../core/src/script/script_classes.cpp) | 编辑器怎样得到声明，何时选择占位实例？ |
| 06 | [script_instance.cpp](../../core/src/script/script_instance.cpp) | 节点调用怎样变成 GB_InvokeRequest？ |
| 07 | [plugin.cpp](../../languages/lua/native/plugin.cpp) | Lua 栈在哪些错误分支需要恢复？ |
| 08 | [gb_runtime.lua](../../languages/lua/runtime/gb_runtime.lua) | 哪些字段存在实例，哪些交给 Godot？ |
| 09 | [engine.cpp](../../core/src/interop/engine.cpp) | 引擎操作如何选目标和校验参数？ |
| 10 | [instance_table.cpp](../../core/src/object/instance_table.cpp) | 为什么旧句柄不能访问重挂的实例？ |
| 11 | [generate_engine_api.py](../../tools/generate_engine_api.py) | 生成规则怎样处理引擎版本变化？ |
| 12 | [runtime.gd](../../tests/integration/runtime.gd) | 哪些结论已由自动化断言覆盖？ |

### 三个递进练习

1. **只看 ABI**。按[独立教学工程](../adapters/first-plugin.md)编译 [host.cpp](../adapters/example/host.cpp) 和 [plugin.cpp](../adapters/example/plugin.cpp)。在 B 的生命值写为 73 后再扣 10，验证 B 为 63 且 A 仍为 50。此工程直接链接示例实现，不验证真实 DLL 加载。
2. **只看实例身份**。在 Lua 示例的测试副本记录一个节点的 ObjectID 和脚本句柄。卸下再重新挂载，比较 ObjectID、句柄和旧回调结果。预期节点身份不变，脚本句柄不同。
3. **跟踪原生访问**。分别在 `BridgeScriptInstance::call`、`invoke_declared` 与 `LanguageRuntime::engine_access` 设断点。对比受击与移动两条路径，观察访问脚本默认值与原生 position 的不同。在调试构建或配套符号下进行。

### 如何复测结论

按[构建指南](../guides/build.md)运行 `lua_adapter_basic`、`engine_api_generation`、`lua_godot_integration`，分别核对插件协议、API 生成和临时项目中的真实 Godot 行为。默认集成测试不等于原生导入压力测试，历史问题见[交接记录](../archive/windows-lua-handoff.md)。新语言的结果应按[验收指南](../delivery.md)和[任务单](../adapters/checklist.md)独立记录。

**理解项目的关键**　Node 保存游戏世界中的身份，Script 描述可复用的行为，ScriptInstance 把一次挂载关联到具体节点。Core 管理这个关联，SDK 规定数据如何跨过边界，语言插件负责执行源码并维护本语言对象。弄清楚每一次调用的发起方、对象所有者和失效时机，就能沿着同一套方法分析下一门语言。

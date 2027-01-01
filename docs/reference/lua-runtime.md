# GodotBridge 第一阶段总结与新语言接入方法

[文档中心](../README.md) · [验收指南](../delivery.md)

> **当前实现**　本文解释 Lua 在 ABI 0.5 下的执行过程。开发新语言请从[实操教程](../adapter-guide.md)开始。

[首页](../../README.md) · [适配器设计](../adapter-guide.md) · [Windows 构建与部署](../guides/build.md) · [验收指南](../delivery.md)

第一阶段验证了一个核心选择。**让 Godot 管理节点和场景，让语言运行时管理脚本对象，由 Core 把两者绑定起来。** 我们用 Lua 在标准版 Godot 4.8 上跑通了创建脚本、挂载节点、编辑属性、保存场景、执行方法和释放实例的全过程。没有修改 Godot 引擎或官方 godot-cpp。

当前基线为 Windows x86-64、标准版 Godot 4.8 Steam、Lua 5.4.8、[GodotBridge C ABI 0.5](../../sdk/c/include/godotbridge/godotbridge.h)。本文按工作区实现梳理。现有 Lua 适配器可以双向访问 Godot。Windows x86-64 独立包已验证。第二门语言共存、跨语言继承和其他平台仍待验证。

**给下一门语言的建议**　先复用脚本资源、占位实例、句柄表和引擎访问协议。将语法、反射、对象保活、异常处理与值转换留在适配器中。先让同一个 Godot 测试场景只换脚本就能通过，再验证多语言同场运行。可直接复制[新语言适配任务单](../adapters/checklist.md)。

| 阅读目的 | 对应章节 |
|---|---|
| 看现有代码的结构和加载顺序 | [运行架构](#运行架构) · [启动与绑定](#启动与绑定) |
| 跟踪一次挂载与双向调用 | [编辑和运行](#编辑和运行) · [双向调用](#双向调用) · [释放与失效](#释放与失效) |
| 了解 Lua 如何从脚本文件变成节点行为 | [调用示例](#1-从一个节点看完整调用) |
| 确定 Core 和语言适配器各自负责什么 | [复用边界](#2-哪些代码应复用) |
| 开发和验收下一门语言 | [接入步骤](#3-新增语言-x-的实施顺序) |
| 评估已知限制与后续工作 | [设计问题](#4-第一阶段暴露出的通用设计问题) · [第二阶段建议](#5-第二阶段建议) |

**在实际项目中试用。** 将已构建的 [godot_bridge](../../examples/lua/addons/godot_bridge) 整个目录复制到项目的 `res://addons/godot_bridge`。首次扫描完成后重开项目，给 Node 创建脚本，选择 `Bridge Lua` 和 `Lua Node`，保存到 `res://scripts/`。从源码检出时需先按 [Windows 部署说明](../guides/build.md) 生成并部署两份 DLL。

## 运行架构

实线表示运行时的调用或持有关系，虚线表示构建输入。两份 DLL 只通过 C ABI 交换值和句柄。Lua 5.4.8 静态链接进适配器，`gb_runtime.lua` 在构建时转为字节数组，一起装入该 DLL。

```mermaid
flowchart TB
    godot["Godot 4.8 · 编辑器、场景树、GDScript"]
    subgraph core["gb_core.dll · GDExtension"]
        scripts["BridgeLanguage / BridgeScript<br/>资源加载、保存与占位实例"]
        inst["BridgeScriptInstance<br/>运行期节点回调"]
        pm["PluginManager<br/>发现并绑定运行时"]
        rt["LanguageRuntime<br/>模块缓存、实例表、值句柄表"]
        api["engine_access<br/>查询引擎成员与执行操作"]
        scripts --> inst
        pm --> rt
        inst --> rt
        scripts -->|扫描声明| rt
        rt --- api
    end
    subgraph lua["gb_lang_lua.dll · 语言适配器"]
        entry["插件入口与 Lua 值转换"]
        scan["source_scan.cpp<br/>静态声明"]
        vm["Lua 5.4.8 与 gb_runtime.lua<br/>类表、实例表、元方法"]
        entry --> scan
        entry <--> vm
    end
    godot -->|加载与挂载| scripts
    godot -->|属性与方法| inst
    rt -->|GB_PluginApi| entry
    entry -->|GB_HostApi| api
    api -->|Variant 与对象 API| godot
    gen["Godot API JSON<br/>generate_engine_api.py"] -.->|engine_api.inc| api
```

**两个独立的数据来源**　[生成器](../../tools/generate_engine_api.py)在构建时读取引擎 API，生成编入 Core 的查找表和供检查的 JSON。它回答“Node2D 是否有 position”。[静态扫描器](../../languages/lua/native/source_scan.cpp)在加载脚本时提取用户声明，回答“Character 是否导出了 health”。添加语言一般只需要替换后一部分。引擎升级则要按[绑定更新指南](engine-api.md)重新生成并回归。

## 启动与绑定

```mermaid
flowchart TB
    scene["gdextension_entry · SCENE 初始化"] --> classes["注册 BridgeCore、共用脚本类和语言槽位类"]
    classes --> reg["逐槽注册语言对象、加载器、保存器"]
    reg --> discover["按路径排序并遍历 languages/*/plugin.json"]
    discover --> check{"ABI 与平台库可用？"}
    check -->|否| skip["记录错误，继续处理其他清单"]
    check -->|是| init["调用 gb_plugin_init<br/>校验插件函数表并 initialize"]
    init --> match{"初始化成功且 ID 唯一<br/>匹配已注册的脚本类型和扩展名？"}
    match -->|否| skip
    match -->|是| bind["bind_language_runtime<br/>该语言可以执行脚本"]
```

[入口](../../core/src/godot/entry.cpp)注册类，[PluginManager::startup](../../core/src/runtime/runtime.cpp)先登记引擎对象，再加载清单。**能在菜单里选择 Bridge Lua，只证明语言已注册。** [编辑器插件](../../examples/lua/addons/godot_bridge/plugin.gd)显示状态并管理 Windows 解决方案，真正注册脚本语言的是 Core。

1. 名单中没有语言时，查 [language_slots.inc](../../core/src/script/language_slots.inc)、注册冲突与首次扫描时机。现在新增语言必须重编 Core。
2. 语言存在却不能执行时，看 `BridgeCore.get_languages()` 的 `loaded`、启动日志与 `BridgeCore.get_last_error()`。清单中的库路径以该清单所在目录为基准。只有 `loaded` 才能确认运行时绑定成功。
3. 初始化成功仍可能因重复 ID 或槽位不匹配被跳过。插件的 `shutdown` 应能处理一次都没创建过实例的上下文。把初始化和第一份游戏脚本的执行分开。

## 1. 从一个节点看完整调用

[示例场景](../../examples/lua/Main.tscn)里的 CharacterA 和 CharacterB 挂载同一份 [Character.lua](../../examples/lua/scripts/Character.lua)。脚本声明整数属性 health、字符串属性 title 和几个方法。场景中的 [Main.gd](../../examples/lua/Main.gd) 通过 Godot 的标准接口操作它们。下面是等价的最小检查。

```gdscript
func _ready() -> void:
    $CharacterA.call("receive_hit", 50)
    assert($CharacterA.get("health") == 50)
    assert($CharacterB.get("health") == 100)
    assert($CharacterA.call("describe") == "unnamed:50")
```

| 时机 | Godot 与 Core 做什么 | Lua 适配器做什么 |
|---|---|---|
| 打开项目 | 加载 Core，发现清单，核对语言槽位，注册语言与资源加载、保存接口 | 导出函数表，建立运行时上下文 |
| 编辑场景 | 读取脚本声明，创建占位实例，向 Inspector 提供属性和默认值 | 静态扫描源码，报告属性、方法和行号，不执行游戏逻辑 |
| 运行场景 | 为两个已有节点分别分配实例句柄，关联脚本模块与节点 | 加载类，分别创建实例表，独立保存每个实例的修改 |
| 调用方法 | 将 Godot 调用转换为方法名和参数，找到 A 对应的实例 | 执行 receive_hit 和 take_damage，只修改 A 的 health |
| 读取结果 | 将返回值转换成 Godot 可读的值，必要时输出诊断 | 返回整数、字符串或明确的失败状态 |
| 解绑或销毁 | 让旧句柄失效，跟踪模块引用，安排释放 | 释放实例引用，最后释放模块和运行时资源 |

这里有三个不同的对象。脚本资源描述“挂了哪份脚本”，节点是场景中已有的对象，语言实例保存“这个节点当前的状态”。同一份脚本可以复用，同一份可变状态不能在节点之间意外共享。换成其他语言后，上面的 GDScript 检查应当仍然成立。

### 编辑和运行

```mermaid
flowchart TB
    src["资源路径与源码"] --> filter["BridgeScriptLoader<br/>检查扩展名、脚本根目录和排除目录"]
    filter --> resource["BridgeScript.set_source"]
    resource --> scan["scan_source → 声明访问器<br/>复制属性、默认值、方法和行号"]
    scan --> ok{"脚本有有效声明？"}
    ok -->|扫描失败或类名为空| fail["记录加载错误，禁止挂载"]
    ok -->|有| mode{"编辑器模式？"}
    mode -->|是| ph["BridgePlaceholderInstance<br/>显示默认值，保存节点覆盖值"]
    mode -->|否| create["检查 Node，分配带代次的实例句柄"]
    create --> mod["acquire_module<br/>命中缓存或调用 load_module"]
    mod --> each["create_instance<br/>按 owner 创建独立的 Lua 实例表"]
    each --> finish["script_instance_create3<br/>交给 Godot 驱动"]
```

- [脚本路径](../../core/src/reflection/script_path.cpp)读取 `godotbridge/script_roots`，未设置时默认 `res://`，排除根下的插件、依赖、模板和生成目录。示例使用 `scripts/`。
- 图中展示的是 Lua 扫描成功与失败的分支。其他插件若缺少 `scan_source`，`set_source` 可使用文件名作为类型名，编辑器随之缺少导出声明。实现了扫描却没有返回可用类名时会拒绝挂载。两种情形应分别测试。
- [BridgeScript](../../core/src/script/script_classes.cpp)维护脚本资源及模块引用。运行期首次需要模块时才执行加载，语言运行时按**路径和源码内容**复用模块。两个实例能共享类表。将可变数据放在类表或模块全局中仍可能造成串值，Lua 的每实例 `_gbStorage` 只隔离写进实例的状态。
- 默认原生基类为 `Node`，可通过 `class("Tower", "Node2D")` 指定 Node 子类。`class("Laser", require("scripts.Tower"))` 同时建立 Lua 查找链和 Godot 基类资源引用，子类同名成员优先。

### 双向调用

下面两次调用来自不同测试。第一条通过 GDScript 调用 Lua，第二条由 Lua 访问原生节点。图中省略了成员探测和部分值转换。

```mermaid
sequenceDiagram
    participant G as Godot
    participant C as Core
    participant P as Lua 适配器
    participant L as Lua 实例
    G->>C: CharacterA.call("receive_hit", 50)
    C->>P: invoke_declared(对象, 方法名, GB_Value 参数)
    P->>L: lua_pcall 执行 receive_hit(self, 50)
    L->>L: take_damage 写入自己的 health
    L-->>P: 返回
    P-->>C: GB_OK
    C-->>G: 读取 A 为 50，B 仍为 100
    G->>C: 触发 WasdPlayer 的 _process(delta)
    C->>P: invoke_declared
    P->>L: 调用 Lua 方法
    L->>P: Input.is_action_pressed 与 self.position
    P->>C: engine_access 查询单例、调用、读写属性
    C->>G: 校验目标与参数，执行引擎操作
    G-->>C: Variant 结果
    C-->>P: 直接值或句柄
    P-->>L: Lua 原生值或 userdata
    L-->>P: 本帧方法结束
    P-->>C: GB_OK
    C-->>G: 回调完成
```

**正向调用**　[实例回调](../../core/src/script/script_instance.cpp)将参数编码成 `GB_InvokeRequest`，按名称进入 [invoke_declared](../../languages/lua/native/plugin.cpp)。Lua 查方法、压入实例和参数，用 `lua_pcall` 执行并恢复栈。找不到方法返回 `GB_ERROR_NOT_FOUND`，允许引擎继续处理。脚本抛错则报告位置并返回 `GB_ERROR_SCRIPT_EXCEPTION`。[错误映射](../../core/src/interop/value.cpp)将这种情况视为已经分派，调用侧得到空值。诊断测试还应检查错误计数与源位置。

**反向调用**　[WasdPlayer.lua](../../examples/lua/scripts/WasdPlayer.lua)读取方向、归一化并写回位置。[元方法](../../languages/lua/runtime/gb_runtime.lua)先查实例存储、导出默认值和类成员，查不到再请求引擎。读取 `self.speed` 走脚本声明，读取 `self.position` 走原生属性。插件将后者转换成 `GB_EngineRequest`，由 [engine.cpp](../../core/src/interop/engine.cpp)在主线程执行。新语言可使用代理对象、生成方法或索引操作表达同一请求。

### 释放与失效

```mermaid
flowchart TB
    detach["卸下脚本、替换脚本或节点释放"] --> invalid["实例标为不可用"]
    invalid --> destroy["destroy_instance<br/>释放 Lua 实例注册表引用"]
    destroy --> slot["归还实例槽并递增代次<br/>旧句柄不能命中新实例"]
    slot --> module["脚本资源释放模块引用"]
    module --> zero{"模块引用归零？"}
    zero -->|是| unload["release_module"]
    zero -->|否| keep["其他资源继续复用"]
    args["传入的复杂 Variant 参数"] --> clone["Lua 请求 CLONE，持有独立句柄"]
    clone --> drop["调用结束，Core 丢弃临时参数句柄"]
    clone --> gc["userdata 被回收时请求 RELEASE"]
```

模块引用由资源持有，节点解绑后资源缓存仍可能延长模块寿命。整体退出时，Core 停止接收新调用、撤销注册、清理残余实例和模块、关闭插件、清空值表，最后卸载 DLL。三类标识不可混用。

| 标识 | 生命周期和检查 | 下一门语言的复用规则 |
|---|---|---|
| Godot ObjectID | 节点的身份，换脚本时可能保持不变 | 访问前确认对象还存活，包装对象不能自行销毁场景节点 |
| `GB_InstanceHandle` | [每个运行时的实例表](../../core/src/object/instance_table.cpp)将代次放在高 32 位，低 32 位为槽号加一 | Core 在实例失效时断开通过桥接登记的信号，实例 Callable 的弱引用阻止延迟回调命中新实例 |
| `GB_TYPE_VARIANT` 句柄 | 每个运行时独立持有复杂值表，Lua 用 userdata 管理所持句柄 | 临时入参只借用，跨调用持有先 `GB_ENGINE_CLONE`，最后 `GB_ENGINE_RELEASE`。克隆句柄不保证深复制容器 |

ABI 0.5 的常规方法参数中，nil、布尔、整数、浮点和字符串直接编码，向量等复杂值走句柄。引擎返回的字符串应在下一次引擎请求前复制。`Variants.lua` 验证命名 Callable 连接与显式断开、过期对象访问和 GC 后的值句柄归零。`callback_connections` 统计经桥接连接到活跃脚本实例的信号与 Callable 对。查询时检查引擎里的实际连接，排除已断开、已触发的一次性连接和已释放的信号源。完整细节见[引擎访问规则](engine-api.md)。

## 2. 哪些代码应复用

```text
Godot 编辑器、场景树、Inspector、GDScript
                  ↕ Godot 脚本与资源接口
gb_core.dll       GDExtension、脚本资源、占位实例、句柄、值转换
                  ↕ GB_HostApi / GB_PluginApi
语言适配器         源码或构建产物、语言对象、调用、异常、资源释放
                  ↕
语言运行时         Lua VM / 未来的托管运行时或原生模块
```

| 边界 | 当前实现 | 换语言时的做法 |
|---|---|---|
| 引擎接入 | [入口](../../core/src/godot/entry.cpp)、[脚本类](../../core/src/script/script_classes.cpp)、[实例转发](../../core/src/script/script_instance.cpp) | 复用注册、挂载、保存和生命周期转发。只有 Godot 触发生命周期，适配器不另起一套帧循环 |
| 运行时管理 | [插件发现和模块管理](../../core/src/runtime/runtime.cpp)、[实例表](../../core/src/object/instance_table.cpp) | 复用清单检查、句柄校验、释放顺序。槽位复用时用代数区分新旧实例 |
| 二进制协议 | [SDK 头文件](../../sdk/c/include/godotbridge/godotbridge.h) | 跨库传递带长度的 UTF-8、值、句柄、状态码和函数表。语言私有对象只由所属适配器解释和销毁 |
| 语言语义 | [Lua 入口](../../languages/lua/native/plugin.cpp)、[静态扫描](../../languages/lua/native/source_scan.cpp)、[值转换](../../languages/lua/native/value.cpp)、[类与实例实现](../../languages/lua/runtime/gb_runtime.lua) | 用目标语言的分析器、编译器、反射或运行时实现同样的外部行为 |
| 交付 | [清单](../../languages/lua/plugin.json)、[示例部署脚本](../../examples/lua/deploy_bridge.ps1) | 为每个平台打包适配器、清单和必要依赖。godot-cpp 和引擎 API JSON 是构建输入，游戏项目无需复制它们 |

**分工判断方法。** 如果改用另一门语言，一条规则仍然成立，例如解绑之后旧回调不得命中新实例，就放在 Core 或公共测试中。如果必须知道语言语法、垃圾回收、异常模型或编译产物格式，优先由适配器处理。只有多个适配器都需要跨边界表达同一信息时，再考虑扩展 SDK。

## 3. 新增语言 X 的实施顺序

### 第一步，先写行为样例

准备一个 Node 脚本，公开 health、title、receive_hit 和 describe。再准备一个计数脚本验证 _ready 和 _process。先约定输入、输出、错误及释放行为，保留同一套 Godot 侧断言。语言作者可以自由选择类、结构体、注解或代码生成。

### 第二步，打通发现和加载

1. 在 `languages/<id>/` 下建立清单、构建目标和适配器入口。语言 ID、显示名、脚本资源类型、扩展名、目标平台和依赖应当明确。
2. 在 [language_slots.inc](../../core/src/script/language_slots.inc) 增加对应登记，例如 `GB_LANGUAGE(BridgeXScript, "x", "Bridge X", "x")`。同步构建配置并重新编译 Core。当前脚本资源类在编译期注册，单独投放新 DLL 和清单还不能添加任意新语言。
3. 导出 `gb_plugin_init`。检查 ABI 版本、函数表容量及必需入口，再建立上下文。宿主提供 `resolve_owner`、`report_error` 和 `engine_access`。可选入口先检查表长和指针，能力只声明已验证部分。
4. 用模拟宿主单独加载适配器，检查正常初始化、版本不兼容、缺失依赖和关闭。随后在真实 Godot 中确认加载、注册及错误提示。

### 第三步，分开编辑期与运行期

**编辑期**需要在不运行游戏代码的情况下回答“有哪些成员，默认值是什么，在哪一行”。从 ABI 0.2 引入的 `scan_source` 是可选入口，要达到当前 Lua 编辑器体验就需要提供等效声明。脚本语言可以解析源码，编译语言可以读取编译器生成的元数据。两者都要保证编辑器显示的成员与实际可调用成员一致。

**运行期**通过 `load_module` 获取模块，为每个 owner 调用 `create_instance`，通过 `get_property`、`set_property` 和 `invoke_declared` 操作对象。把语言异常转换为状态码和诊断。最后调用 `destroy_instance`，等活动调用和实例都释放后再 `release_module`，最终 `shutdown`。

| 目标语言 | 可以采用的实现方案 | 首先要验证的风险 |
|---|---|---|
| Lua，已实现 | 直接加载源码，静态扫描声明，使用 Lua 表保存实例 | 声明扫描与运行时行为一致，注册表引用可释放 |
| C#，候选 | 原生适配器托管 CoreCLR，编译阶段生成成员描述与调用入口 | 标准版 Godot 中运行时依赖能否部署，托管引用能否释放 |
| C++，候选 | 构建时生成描述和 C 包装函数，运行时加载已编译模块 | 源码与二进制版本匹配，卸载前所有函数指针和对象均失效 |
| TypeScript，候选 | 分析类型声明，转换成 JavaScript，运行时维护对象引用 | 源位置映射、数值精度、异步回调在节点销毁后失效 |

编译型语言还要设计“脚本资源路径 → 构建产物 → 类型入口”的映射及过期检查。当前 `GB_ModuleDesc` 提供类型键、源路径和源码，完整的构建产物协议尚未实现。

### 第四步，用同一套标准验收

以下是从 [Lua 单元测试](../../tests/unit/lua_host_main.cpp)、[运行时用例](../../tests/integration/runtime.gd) 和 [编辑器用例](../../tests/integration/editor.gd) 提炼的验收清单。现有测试仍包含 Lua 文件名、类名和诊断文本。接入第二门语言时应把这些差异变成测试参数。

| 用例 | 通过条件 |
|---|---|
| 基础场景 | 同一脚本挂到两个节点，A 受伤后为 50，B 仍为 100，字符串结果正确 |
| A1 生命周期 | 每个实例只收到一次 ready，连续 8 帧逐帧计数正确 |
| A2 编辑器 | Inspector 修改 A 的属性，保存重开仍为 73 和“勇者”，B 保持默认值，游戏实例数为零 |
| A3 诊断 | 非法类型、越界、主动异常均有诊断，原状态未被破坏，后续合法调用成功 |
| A4 身份 | 解绑、替换和销毁后旧句柄均失效，另一个节点继续工作 |
| A5 释放 | 连续创建和销毁 100 次，实例、模块与引用计数回到基线。VM 缓存单独观察 |
| A6 缺失依赖 | 移走语言 DLL 后给出具体路径和恢复提示，Core 和 GDScript 仍能运行 |
| 创建脚本 | 内置模板、关闭模板、特殊文件名、项目模板均能创建、加载、检查方法并挂载 |
| 引擎访问 | [移动脚本测试](../../tests/fixtures/lua/Api.lua)覆盖向量运算、节点属性、单例与错误参数。移动场景以速度 240 向右运行 0.5 秒，横坐标从 640 到 760 |
| 复杂值生命周期 | [Variants.lua](../../tests/fixtures/lua/Variants.lua)验证容器往返、命名信号回调只触发一次、子节点失效检测与回收后的句柄数 |
| 构建与编辑器 | [生成器回归](../../tests/unit/engine_api.py)检查引擎描述变化。[集成驱动](../../tests/integration/run.py)还检查 Visual Studio 解决方案生成与已有文件保护 |

### ABI 0.5 的验证范围

[组件回归](../../tests/fixtures/lua/Components.lua)覆盖普通模块缓存、循环引用、数组与字典隔离、Resource 槽位、自定义信号、匿名函数及继承。[真实 Godot 测试](../../tests/integration/runtime.gd)检查计时器、节点别名、跨节点创建回调、延迟单次回调、外部持有的 Callable、绑定参数和已保存场景。连续三轮各创建并断开 1,000 个匿名回调，每轮通过 Lua 弱引用表检查闭包是否全部回收。[编辑器测试](../../tests/integration/editor.gd)检查信号、资源选择器和序列化。独立宿主检查 Lua 语法错误行号和空类。使用方式见[快速开始](../guides/lua-quick-start.md)。

### ABI 0.4 复测记录

独立目录构建 Release，Windows x64、MSVC 19.52、Steam `4.8.stable.steam.6b1d9928d`。本轮默认 CTest 一次运行，`lua_adapter_basic`、`engine_api_generation`、`lua_godot_integration` 全部通过。见[复跑步骤](../adapters/checklist.md#复跑-lua-对照组)。

| 观察点 | 本次日志 | 如何解释 |
|---|---|---|
| 编辑与重开 | 两次 `A2_PASS A=73 B=100 plugin_instances=0` | 节点覆盖值保存成功，编辑场景时没有创建游戏实例 |
| 生命周期与重挂 | 每实例 ready 一次，连续 8 帧，句柄从 4294967297 变为 8589934593 | 同一槽位的代次变化，旧回调被测试中的守卫拒绝 |
| 100 次场景装卸 | 前后活动实例、模块和复杂值句柄均为 0，`runtime_references` 均为 5 | 以初始化后的基线为准。VM 堆从 45,750 增至 60,583 字节，此项不能证明堆内存恒定或所有泄漏都已排除 |
| 原生访问与部署 | `MOVEMENT_PASS`、`VARIANTS_PASS`、`CREATE_PASS 4 scripts`、`ATTACH_REOPEN_PASS`、移除测试副本 Lua DLL 后 Core 和 GDScript 仍运行 | 已覆盖代表性引擎调用、脚本创建与缺库降级，其他语言的存活仍需共存测试 |

默认流程在临时工程中等待扫描空闲和 Lua 加载，核对扩展登记后再执行场景及编辑器测试。历史记录中，原生 `--import` 曾有 9/59 次退出访问冲突，后续三组各 12 次未复现，根因仍未确认。本轮未复跑该压力测试。两条路径应分别报告，命令见 [Windows 验收说明](../archive/windows-lua-handoff.md)。

## 4. 第一阶段暴露出的通用设计问题

| 现象 | 已有处理 | 下一步设计 |
|---|---|---|
| 只有方法的脚本创建时崩溃 | Core 改为按声明种类读取类名。关闭模板时使用默认内容，扫描失败时保留脚本对象并报告错误 | 将只有属性、只有方法、没有成员、错误模板分别纳入每门语言的测试 |
| 空类与普通模块 | ABI 0.5 通过独立的类声明识别空类，语法错误由独立 Lua 编译器报告。普通模块通过 `require` 使用 | 其他适配器应分别覆盖空类、普通模块和错误源码 |
| 新语言可能错误获得 Lua 模板 | 当前模板、关键字与标识符清理仍在 Core 的脚本类中 | 将模板和命名规则交给各语言，Core 保留对话框、资源创建、错误处理与保存 |
| 首次打开时语言列表可能缺少 Lua | 等扫描完成后重开项目，使扩展在对话框初始化前加载 | 把首次安装和再次打开分开验收，验证语言注册时机 |
| 测试过早退出 | 等待场景、扫描和操作完成，保留超时和失败检查 | 单独保留原生导入压力测试，获得崩溃调用栈后再判定根因 |

## 5. 第二阶段建议

优先选一门编译型语言验证复用性，例如 C#。先让它在同一套 Core 上独立通过基础场景和 A1–A6，再让 Lua 与新语言同时挂到不同节点，验证其中一个适配器不可用时另一个仍能工作。最后再评估跨语言继承、父类调用和信号等扩展。

这三个阶段回答不同的问题。单语言验收检验适配器是否正确，多语言共存检验 Core 是否隔离了运行时，跨语言继承才检验统一类型系统和方法分派。每一步都应有独立示例和可以重复执行的测试。

## 附录：新语言适配器交付清单

每次接入新语言时，将以下清单复制到对应任务中。未通过的项目应记录复现步骤、实际输出和影响范围。

- [ ] 记录目标语言版本、运行时依赖、Godot 版本、操作系统和 CPU 架构。
- [ ] 提交语言清单、槽位登记、构建目标、安装目录和可复现的部署命令。
- [ ] 在独立宿主中验证 ABI 协商、模块加载、调用、异常和释放。
- [ ] 提供编辑器声明、脚本模板和命名规则，确认普通脚本在编辑期不执行游戏逻辑。
- [ ] 提交双节点场景，并通过基础场景、A1–A6 与创建脚本用例。
- [ ] 分别记录首次打开、重开项目和原生导入的结果，注明重复次数与失败次数。
- [ ] 与 Lua 共同加载，验证一种语言缺少依赖时另一种仍可工作。
- [ ] 更新能力清单，标明已验证、未验证和暂不支持的功能。

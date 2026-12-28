# GodotBridge Lua 适配复盘与下一门语言接入路线

[文档中心](../README.md) · [适配实操](../adapter-guide.md)

> **案例复盘**　本文记录完成 Lua 适配时的测试数据，文末附源码、测试文件和官方资料索引。

[项目首页](../../README.md) · [实现细节与五张架构图](../reference/lua-runtime.md) · [可复制的适配任务单](checklist.md)

**结论**　Lua 已经跑通标准版 Godot 的脚本挂载、编辑器属性保存、方法调用、原生 API 访问和对象回收。下一步最有价值的验证，是让 C# 用同一套 Core、SDK 和 Godot 侧断言跑通相同行为。只有第二个运行时加入后，才能验证插件隔离和跨语言语义。

本文以 Windows x64、Steam Godot `4.8.stable.steam.6b1d9928d`、Lua 5.4.8、GodotBridge ABI 0.4 的工作区为基线。**已实现**以源码为依据，**已验证**指列出的测试场景，**建议**属于后续设计。文末的源码索引按函数定位，便于开发者复核。[[1]](#ref-1) [[2]](#ref-2) [[10]](#ref-10)

## 一、当前架构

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

上图与[第一阶段运行架构](../reference/lua-runtime.md#运行架构)使用同一版图示。实线表示调用或持有关系，虚线表示构建输入。图中通过 `GB_PluginApi` 和 `GB_HostApi` 跨越两份 DLL 的边界。引擎成员查询表在构建时生成，Lua 脚本的字段与方法在加载用户脚本时另行扫描。

| 层次 | Lua 版本中的职责 | 下一门语言怎样处理 |
|---|---|---|
| Godot 接入 | 语言注册、脚本资源、加载和保存、Inspector 占位实例 | 沿用通用类，新增语言槽位与资源类型。[[1]](#ref-1) [[3]](#ref-3) |
| Core 运行时 | 清单发现、动态库加载、模块复用、实例身份和退出清理 | 检查多运行时共存，保留每个运行时独立的句柄表。[[4]](#ref-4) [[5]](#ref-5) |
| C SDK | 函数表、状态码、字符串、值和不透明句柄 | 插件与宿主各自验证 ABI 和可访问字段，避免暴露运行时内部对象。[[2]](#ref-2) |
| 引擎访问 | 由 API JSON 生成查找表，Core 校验接收者、成员与参数后执行操作 | 复用 `engine_access`，新插件负责语言侧的代理表达和封送。[[6]](#ref-6) |
| Lua 适配器 | 静态扫描、创建 Lua 对象、受保护调用、转换异常、释放引用 | 用目标语言的分析器、编译器或反射和内存管理机制实现。[[7]](#ref-7) |
| 语言运行时 | 静态链接 Lua 5.4.8，辅助脚本编入插件 DLL | 由插件选择运行时和部署形式。Core 不需要链接每一个 VM。[[8]](#ref-8) |

**分工原则**　先问一条规则换到 C# 后是否依然成立。句柄失效、节点身份、原生方法访问和错误回传适合放进公共层。Lua 元表、托管对象保活和语言异常捕获由插件处理。两边需要表达同一种新信息时，再讨论是否扩充 ABI。

## 二、从源码到一个可运行的节点

### 1. 注册语言和绑定插件是两个检查点

Core 在 SCENE 级别注册类和编译期槽位，再为各槽位登记语言对象、加载器与保存器。之后遍历清单，选择平台库，调用 `gb_plugin_init`，检查函数表并初始化。最后核对 ID、资源类型和扩展名，绑定运行时。[[1]](#ref-1) [[4]](#ref-4)

因此，创建脚本菜单里出现 Bridge Lua 并不能证明 DLL 已成功加载。先看 `BridgeCore.get_languages()` 的 `loaded`，再查启动日志和 `BridgeCore.get_last_error()`。如果 DLL 缺失，原有槽位仍可存在。缺库测试只证明 Core 与 GDScript 可继续运行，另一门语言能否存活还要做双插件测试。[[5]](#ref-5) [[9]](#ref-9)

[查看启动与绑定流程图](../reference/lua-runtime.md#启动与绑定)

### 2. 先提取声明，再决定是否执行

编辑器需要属性、默认值、方法和行号。Lua 通过 `scan_source` 回传声明，Core 按 `kind` 读取相应成员并复制数据，普通脚本在编辑器里使用占位实例。运行时才为已有 Node 创建真实插件对象。只声明方法的脚本也要从方法声明读取类名，这一细节曾直接影响新建脚本流程。[[3]](#ref-3) [[7]](#ref-7) [[9]](#ref-9)

静态扫描是可选入口。没有扫描器时可退回文件名，但 Inspector 缺少导出信息。扫描器返回了结果却得不到类型名时则无法挂载。下一门语言应单独测试只有属性、只有方法、空类、普通辅助模块和语法错误五种输入。

[查看编辑器与运行时分支图](../reference/lua-runtime.md#编辑和运行)

### 3. 共享模块，隔离状态

同一份 [Character.lua](../../examples/lua/scripts/Character.lua) 同时挂到 CharacterA 和 CharacterB。Core 可以复用路径和源码相同的模块。Lua 在每个实例的 `_gbStorage` 中保存覆盖值，类表保留默认值和方法。只要把可变业务状态错误地放进共享类表，两个节点仍可能互相影响。[[4]](#ref-4) [[7]](#ref-7)

下面摘自[示例入口的实际检查逻辑](../../examples/lua/Main.gd)，保留最小动作和断言。

```gdscript
func _ready() -> void:
    $CharacterA.call("receive_hit", 50)
    assert($CharacterA.get("health") == 50)
    assert($CharacterB.get("health") == 100)
    assert($CharacterA.call("describe") == "unnamed:50")
```

这里的 50 是当前单语言结果。[跨语言 X1 设计用例](../design/roadmap.md#x1)增加了 10 点护甲，预期为 60。两种结果对应不同的场景，不能据此宣称 X1 已通过。

### 4. 正向调用与反向调用分别验收

| 调用方向 | 具体路径 | 能证明什么 |
|---|---|---|
| Godot → Lua | `BridgeScriptInstance::call` → `GB_InvokeRequest` → `invoke_declared` → `lua_pcall` | 引擎能按方法名选择实例、传参并接收结果。[[3]](#ref-3) [[7]](#ref-7) |
| Lua → Godot | `__index` 或 `__newindex` → `GB_EngineRequest` → `engine_access` → Godot API | 脚本能读写原生属性、调用单例、操作复杂值。[[6]](#ref-6) [[7]](#ref-7) |
| Godot 信号 → 命名方法 | `Callable(self, StringName("hit"))` → 连接、发射、断开、再次发射 | 只有第一次发射触发回调。未覆盖任意匿名函数或自动解绑。[[9]](#ref-9) |

[WasdPlayer.lua](../../examples/lua/scripts/WasdPlayer.lua) 中，`speed` 由脚本声明，`position` 来自 Node2D。测试按下向右动作，以速度 240 运行 0.5 秒，横坐标应从 640 变为 760。它同时检验输入单例、向量计算和属性回写，单独测试 `receive_hit` 无法覆盖这些行为。

异常路径也要单独验收。Lua 抛错时适配器报告源位置，返回 `GB_ERROR_SCRIPT_EXCEPTION`。Core 将其视为已分派的调用，脚本调用侧得到空值。测试还核对错误次数、方法名、行号、原状态和后续合法调用。只检查空返回值会混淆异常和正常的无返回值方法。[[6]](#ref-6) [[9]](#ref-9)

[查看双向调用时序图](../reference/lua-runtime.md#双向调用)

### 5. 分开管理三种生命周期

| 身份 | 何时失效 | 适配时最容易遗漏的事 |
|---|---|---|
| Godot ObjectID | 节点已销毁 | VM 的包装对象可能还在，访问前要重新确认节点存活 |
| 语言 ID 与实例句柄 | 节点卸下或替换脚本 | 节点可能仍在，但旧实例句柄的代次已经过期。延迟回调必须重查 |
| 复杂 Variant 句柄 | 宿主释放对应值记录 | 临时参数只借用。Lua 通过 `GB_ENGINE_CLONE` 取得所持句柄，由 userdata 回收时请求 `GB_ENGINE_RELEASE` |

实例释放、资源释放和插件退出并不总在同一帧发生。脚本资源可继续持有模块引用，直到最后一个引用释放。关闭时应先停止新调用、撤销注册、清理残余实例和模块，再关闭 VM 并卸载库。跨语言实现还需要验证终结器线程、委托和排队任务不会在卸载后使用旧句柄。[[4]](#ref-4) [[5]](#ref-5) [[6]](#ref-6) [[7]](#ref-7)

[查看对象释放与句柄失效图](../reference/lua-runtime.md#释放与失效)

## 三、可复用的八步接入流程

建议把下表作为评审顺序，实施时复制[适配任务单](checklist.md)。每步留下一个可运行的样例或一段可核查的日志。

| 步骤 | 改动与责任方 | 最小验收证据 |
|---|---|---|
| 1. 确定外部行为 | 测试与适配器作者约定公开名、参数、错误和默认值 | 两个节点共用一个角色脚本，只有受击者改变生命值 |
| 2. 独立托管 | 插件作者实现初始化、模块、对象、调用、属性和销毁九个必需入口 | 无需启动 Godot，模拟宿主能检查 ABI 不兼容、短表、异常恢复与释放。[[2]](#ref-2) [[9]](#ref-9) |
| 3. 注册与部署 | Core 维护者添加槽位，插件作者提供清单、平台库、构建目标和依赖 | 语言已登记且 `loaded` 为真。缺库时出现可定位的错误。[[1]](#ref-1) [[8]](#ref-8) |
| 4. 支持编辑器 | 语言作者提供声明、模板、命名和文件筛选规则 | 新建、挂载、修改、保存、重开后节点值正确，普通脚本不执行游戏逻辑 |
| 5. 实现正向调用 | 适配器把参数和方法名映射到语言对象 | 生命周期次数、错误诊断、非法输入后的状态和恢复均正确 |
| 6. 实现反向调用 | 插件包装宿主服务，复用 Core 引擎查询表 | 复现移动、容器往返、信号断开和失效对象测试 |
| 7. 验证释放 | 插件和 Core 联合检查句柄、模块和引用 | 重挂后旧回调被拒绝，反复装卸 100 次回到基线，复杂值完成回收 |
| 8. 验证共存 | 集成维护者让 Lua 和 X 同场，分别移除其中一个插件 | 验证另一门语言仍运行，再分别记录跨节点互调、继承和反向虚分发结果 |

## 四、现阶段值得优先解决的五个问题

| 当前证据 | 对下一门语言的影响 | 建议的第一项改动 |
|---|---|---|
| 语言资源类型来自编译期槽位。[[1]](#ref-1) | 只投放 DLL 和清单无法接入任意新语言 | 第二门语言先显式登记并重编 Core，单独评估动态注册的可行性 |
| Lua 模板、标识符规则与文件扩展名仍分散在 Core 和编辑器。[[3]](#ref-3) [[8]](#ref-8) | 新语言可能得到 Lua 模板或被 IDE 过滤 | 先用第二门语言写失败用例，再将语言规则下放到适配器 |
| ABI 0.4 已支持 `engine_access`，Lua 能力位仍为零。[[2]](#ref-2) [[6]](#ref-6) [[7]](#ref-7) | 不能只凭清单断言信号、异步或继承支持 | 用可调用入口与行为测试记录能力，区分引擎命名信号和通用回调 |
| `GB_ModuleDesc` 只有类型键、源路径和源码。[[2]](#ref-2) [[4]](#ref-4) | C# 的依赖变了，主脚本源码可能没变 | 验证源码到程序集与类型入口的映射，用仅修改依赖的场景检验旧缓存 |
| `_get_base_script` 为空、`_inherits_script` 返回 false，原生基类固定为 Node。[[3]](#ref-3) | Lua 内部类查找无法证明跨 VM 继承成立 | 先验证同一项目跨节点调用，再分别实现 X1 和 X3，检查每一层只执行一次 |

## 五、验证记录与下一阶段

本次复盘沿用[第一阶段复测记录](../reference/lua-runtime.md#abi-04-复测记录)。在独立 Release 目录使用新构建的 DLL，默认 CTest **3/3 通过**。下列为测试观测摘要，测试文件和复跑入口见 [[9]](#ref-9) 与 [[10]](#ref-10)。

| 检查项 | 观测结果 |
|---|---|
| `lua_adapter_basic` | 模拟宿主输出 `PASS: 0 failure(s)` |
| `engine_api_generation` | 生成与输入变更回归通过。生成记录总数不能当作运行时 API 覆盖率 |
| `lua_godot_integration` | `LUA_BASIC_PASS`、`MOVEMENT_PASS`、`VARIANTS_PASS`。编辑器通过四种脚本创建及挂载重开检查，缺库时 Core 和 GDScript 保持运行 |
| 编辑器与生命周期 | 保存和重开均为 A=73、B=100、游戏实例数为 0。实际运行每个实例 ready 一次、连续计数 8 帧 |
| 身份与回收 | 旧句柄 4294967297，重挂后 8589934593。循环 100 次，实例、模块、值句柄回到 0，注册表引用前后均为 5 |
| 新语言任务单 | 将任务单里的 GDScript 放进单独的 Lua 临时工程，输出 `ADAPTER_PASS`。这项检查独立于上述三项 CTest |

**证据边界**　VM 堆字节数从 45,750 到 60,583，句柄计数回到基线不足以证明不存在内存泄漏。原生 `--import` 曾出现退出访问冲突，本轮默认集成测试使用编辑器扫描等待流程，未复跑原生导入压力测试。文档检查与运行时测试分开统计。历史范围见[阶段复盘](../reference/lua-runtime.md#abi-04-复测记录)。

**建议下一门语言选 C#**，优先交付能在标准 Godot 里编译、挂载并运行的最小脚本。这既对应项目最初的目标，也会暴露 Lua 尚未检验的程序集定位、静态成员描述、托管引用和异步回调问题。微软的原生托管方案可作为验证起点。[[11]](#ref-11)

1. 用 CoreCLR 宿主加载一份最小程序集，让 C# 单独通过同一套双节点、属性、错误和回收测试。
2. 把 Lua 和 C# 分别挂到不同节点，验证加载顺序、跨节点互调、缺库隔离和退出行为。
3. 验证 [X1](../design/roadmap.md#x1) 中的 C# 父类调用 Lua 覆盖，再验证 [X3](../design/roadmap.md#x3-反方向继承) 的反向继承。明确区分普通调用、虚调用和父类调用。
4. 根据两种运行时的实测差异修订 SDK，再推进 C++ 脚本和 TypeScript 宿主。Bun 的进程内嵌入保持为[独立验证项 B1](../design/roadmap.md#b1)。

## 六、引用与复核入口

下列相对链接指向同一工作区的源码与测试。链接行号按复盘时的文件生成，代码变化后可用函数名搜索。官方文档用于解释底层接口，项目行为以实现与测试为准。

<a id="ref-1"></a>

**[1] 启动和语言登记**　[SCENE 初始化](../../core/src/godot/entry.cpp#L16) · [槽位清单](../../core/src/script/language_slots.inc#L1) · [注册语言对象](../../core/src/script/script_classes.cpp#L184) · [Godot 扩展清单](../../examples/lua/addons/godot_bridge/godot_bridge.gdextension#L4)

<a id="ref-2"></a>

**[2] SDK 与 ABI**　[GB_HostApi](../../sdk/c/include/godotbridge/godotbridge.h#L128) · [GB_PluginApi](../../sdk/c/include/godotbridge/godotbridge.h#L214) · [GB_ModuleDesc](../../sdk/c/include/godotbridge/godotbridge.h#L141) · [GB_EngineRequest](../../sdk/c/include/godotbridge/godotbridge.h#L117)

<a id="ref-3"></a>

**[3] 脚本资源与实例**　[BridgeScript::set_source](../../core/src/script/script_classes.cpp#L324) · [原生基类与继承](../../core/src/script/script_classes.cpp#L476) · [模板](../../core/src/script/script_classes.cpp#L787) · [实例创建](../../core/src/script/script_instance.cpp#L218) · [方法分派](../../core/src/script/script_instance.cpp#L302) · [占位属性](../../core/src/script/script_instance.cpp#L422)

<a id="ref-4"></a>

**[4] 插件和模块管理**　[PluginManager::startup](../../core/src/runtime/runtime.cpp#L853) · [LanguageRuntime::load](../../core/src/runtime/runtime.cpp#L217) · [LanguageRuntime::acquire_module](../../core/src/runtime/runtime.cpp#L434) · [PluginManager::shutdown](../../core/src/runtime/runtime.cpp#L944) · [LanguageRuntime::shutdown](../../core/src/runtime/runtime.cpp#L377)

<a id="ref-5"></a>

**[5] 句柄与诊断**　[实例代次与释放](../../core/src/object/instance_table.cpp#L47) · [实例失效](../../core/src/script/script_instance.cpp#L258) · [BridgeCore 查询方法](../../core/src/bridge_core.cpp#L14) · [运行时计数](../../core/src/runtime/runtime.cpp#L786)

<a id="ref-6"></a>

**[6] 引擎 API 与错误映射**　[API 生成器](../../tools/generate_engine_api.py) · [值编码](../../core/src/interop/engine.cpp#L67) · [engine_access](../../core/src/interop/engine.cpp#L97) · [调用错误转换](../../core/src/interop/value.cpp#L103) · [引擎 API 文档](../reference/engine-api.md)

<a id="ref-7"></a>

**[7] Lua 适配实现**　[声明扫描](../../languages/lua/native/source_scan.cpp#L616) · [插件协商](../../languages/lua/native/plugin.cpp#L706) · [方法调用与 CLONE](../../languages/lua/native/plugin.cpp#L559) · [复杂值释放](../../languages/lua/native/plugin.cpp#L219) · [Lua 元方法](../../languages/lua/runtime/gb_runtime.lua#L130) · [值转换](../../languages/lua/native/value.cpp)

<a id="ref-8"></a>

**[8] 构建和部署**　[Core 构建](../../core/CMakeLists.txt) · [Lua 构建](../../languages/lua/CMakeLists.txt) · [Lua 清单](../../languages/lua/plugin.json) · [示例部署](../../examples/lua/deploy_bridge.ps1) · [编辑器辅助](../../examples/lua/addons/godot_bridge/plugin.gd) · [IDE 文件筛选](../../examples/lua/addons/godot_bridge/solution.gd#L61)

<a id="ref-9"></a>

**[9] 行为测试**　[模拟宿主](../../tests/unit/lua_host_main.cpp) · [运行时测试](../../tests/integration/runtime.gd#L50) · [编辑器测试](../../tests/integration/editor.gd) · [移动与原生方法](../../tests/fixtures/lua/Api.lua) · [复杂值和信号](../../tests/fixtures/lua/Variants.lua#L33) · [生成器回归](../../tests/unit/engine_api.py)

<a id="ref-10"></a>

**[10] 复跑与结果**　[CTest 登记](../../tests/CMakeLists.txt) · [临时工程与执行顺序](../../tests/integration/run.py#L110) · [复跑步骤](checklist.md#复跑-lua-对照组) · [复测摘要](../reference/lua-runtime.md#abi-04-复测记录)

<a id="ref-11"></a>

**[11] 官方接口参考**　[Godot ScriptLanguageExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptlanguageextension.html) · [Godot ScriptExtension](https://docs.godotengine.org/en/4.8/classes/class_scriptextension.html) · [Lua 5.4 受保护调用](https://www.lua.org/manual/5.4/manual.html#lua_pcall) · [Lua 注册表引用](https://www.lua.org/manual/5.4/manual.html#luaL_ref) · [Microsoft 原生宿主教程](https://learn.microsoft.com/zh-cn/dotnet/core/tutorials/netcore-hosting)

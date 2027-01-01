# 新语言适配任务单

[文档中心](../README.md) · [实操教程](../adapter-guide.md)

> **交付模板**　先用 [Lua 对照组](../guides/build.md)跑通环境，再复制以下任务单。涉及尚未实现的方向请标明未测。

[当前架构与实测路径](../reference/lua-runtime.md) · [C ABI 头文件](../../sdk/c/include/godotbridge/godotbridge.h) · [验收计划](../design/roadmap.md)

复制本页到新语言的开发任务。每一项填写负责人、结果和证据。结果可用“通过 / 失败 / 阻塞 / 未测 / 不适用”，不适用时注明理由。先固定可观察的行为，避免把 Lua 语法或某种垃圾回收机制变成其他语言的要求。

## 一页接入记录

| 必填信息 | Lua 对照 | 新语言 X |
|---|---|---|
| 平台、引擎、运行时 | Windows x86-64、Godot 4.8 Steam、Lua 5.4.8 | 待填 |
| 语言 ID、显示名、资源类型、主扩展名 | `lua`、`Bridge Lua`、`BridgeLuaScript`、`lua` | 待填 |
| 构建目标、入口、ABI | `gb_lang_lua`、`gb_plugin_init`、0.5 | 待填 |
| 编辑器声明来源 | 静态扫描源码，访问器逐条复制声明 | 待填 |
| 执行产物与缓存失效 | 源码，按路径和内容复用模块 | 待填 |
| 每个节点对应的对象 | 独立实例表，Lua 注册表引用保活 | 待填 |
| 强引用释放与延迟调用 | 显式销毁实例，复杂值由 userdata 释放，延迟调用校验句柄 | 待填 |
| 依赖部署与故障恢复 | Lua 静态链接，辅助脚本内嵌，清单与 DLL 成套部署 | 待填 |
| 原生 API、调试和不支持项 | 支持命名 Callable 和匿名函数回调，未声明异步、热重载或跨语言继承 | 待填 |

## 按交付顺序实施

| 步骤 | 主要改动 | 完成证据 |
|---|---|---|
| 1. 写最小角色与计数器 | `examples/<id>/`、`tests/fixtures/<id>/`。对照 [Character.lua](../../examples/lua/scripts/Character.lua) 和 [Counter.lua](../../examples/lua/scripts/Counter.lua) | 约定初始 health = 100、title = unnamed、方法名、错误输入及预期结果 |
| 2. 先在模拟宿主加载 | `languages/<id>/CMakeLists.txt`、原生入口、[根构建文件](../../CMakeLists.txt)、[测试构建文件](../../tests/CMakeLists.txt) | 不启动引擎也能验证协商、失败后恢复、模块和实例释放。参考[模拟宿主](../../tests/unit/lua_host_main.cpp) |
| 3. 绑定到 Godot | `languages/<id>/plugin.json`、[编译期槽位](../../core/src/script/language_slots.inc)、适配器动态库及依赖 | 重新构建 Core，`BridgeCore.get_languages()` 中出现正确 ID 且 `loaded` 为真。移走测试副本中 X 的库后 Lua 仍可用 |
| 4. 打通编辑器 | 提供声明、模板、标识符规则和文件筛选。检查 [脚本类](../../core/src/script/script_classes.cpp) 与 [解决方案生成器](../../examples/lua/addons/godot_bridge/solution.gd) 中的 Lua 特例 | 创建、挂载、保存、重开后保留属性。加载带顶层副作用的测试脚本时只做静态分析 |
| 5. 正向调用 | 模块、对象、属性与调用入口，异常转状态码 | A 受击后 50、B 仍为 100、描述为 `unnamed:50`。可选方法缺失不会被误报为脚本异常 |
| 6. 反向调用 | 目标语言的成员代理、引擎请求、复杂值包装与回收 | 复现[移动](../../tests/fixtures/lua/Api.lua)和[复杂值](../../tests/fixtures/lua/Variants.lua)的输入输出，并检查过期对象不可访问 |
| 7. 销毁与隔离 | 模块释放、实例引用释放、退出前停止新请求 | 重挂后旧回调不会访问新实例。循环 100 次计数回到基线，GC 或显式释放后检查 `variant_handles` |
| 8. 共存验收 | 在同一测试项目注册 Lua 和 X，互相通过 Godot 节点调用 | 分别停用 X 和 Lua，检查剩余语言。共存、跨节点调用、同一节点跨语言继承分别记录 |

### 插件作者必须明确的三个选择

1. **编辑期从哪里拿声明？** 解释型语言可静态解析，编译型语言可读取构建生成的描述。若没有声明，列出 Inspector 和编辑器不能提供的功能。用“仅方法、仅属性、有效空类、语法错误、普通辅助模块”五种输入区分失败原因。
2. **模块何时失效？** 当前 `GB_ModuleDesc` 只有类型键、路径、源码。编译型语言还需解决依赖文件改变但主脚本未改时的缓存失效。先测试改动依赖后重建并重启，记录构建标识如何映射到类型入口，再决定是否扩充 ABI。
3. **谁拥有每个返回值？** 记录 UTF-8 缓冲区可用时限，明确临时参数、保留的 Variant、VM 根引用和节点的释放方。带后台 GC 的语言需安排主线程释放队列，避免在终结器线程直接访问 Godot。关闭 VM 前清空队列并验证计数。

## 最小回归场景

让 X 实现同名公开成员。给 `Main` 的两个子节点各挂同一个 X 脚本，保留下面的 Godot 端观察逻辑。把 `language_id` 设置成目标语言的 ID。这段脚本供测试场景使用。

```gdscript
extends Node

@export var language_id := "lua"

func _ready() -> void:
    var a := get_node("CharacterA")
    var b := get_node("CharacterB")
    var old := BridgeCore.get_instance_handle(a)
    if old == 0 or not a.has_method("receive_hit") or not a.has_method("describe"):
        push_error("脚本未正确绑定")
        get_tree().quit(1)
        return
    a.call("receive_hit", 50)
    var ok: bool = (a.get("health") == 50 and b.get("health") == 100
            and a.call("describe") == "unnamed:50")
    ok = ok and BridgeCore.is_instance_valid(language_id, old)
    a.set_script(null)
    ok = ok and not BridgeCore.is_instance_valid(language_id, old)
    print("ADAPTER_PASS" if ok else "ADAPTER_FAIL")
    get_tree().quit(0 if ok else 1)
```

这段检查只覆盖实例隔离与解绑。完整验收还需复制[临时工程驱动](../../tests/integration/run.py)的行为，记录退出码、成功标记和预期诊断。替换 Lua 专有的路径、模板、资源类、测试数据与异常文本，保留断言的业务含义。当前驱动直接依赖 Lua，尚无通用的 `--language` 参数。

## 复跑 Lua 对照组

先按 [Windows 构建步骤](../guides/build.md#运行完整测试)启用集成测试并构建 Release。以下命令复用同一个 PowerShell 会话，`$out` 为已配置的构建目录，`ctest` 使用对应版本的 CMake 工具链。

```powershell
ctest --test-dir $out -C Release -N
ctest --test-dir $out -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'GodotBridge tests failed' }
Get-Content (Join-Path $out 'Testing/Temporary/LastTest.log') |
    Select-String 'PASS|A5 cycles|Godot Engine v'
```

检查 `-N` 列出了下列三个测试。只看到宿主测试时，先核对 `GB_BUILD_GODOT_INTEGRATION_TESTS` 和 `GB_GODOT_EXECUTABLE`。

| CTest 名称 | 通过说明 | 不能据此推断 |
|---|---|---|
| `lua_adapter_basic` | 独立宿主能协商 ABI、扫描、创建实例、调用和释放 | 真实 Godot 的属性序列化和节点操作 |
| `engine_api_generation` | API 表可重建，关键签名回归可检测 | 每个生成的方法都能在任意平台执行 |
| `lua_godot_integration` | 临时工程中加载本轮 DLL，覆盖基础场景、A1–A6、编辑器及引擎访问 | 游戏导出、原生 `--import` 压测、多语言共存 |

**提交验证记录**　附版本、构建参数、实际日志、失败输入、受影响平台和未测范围。原生导入路径和默认测试分别记录。新增能力只有在存在可重复的正例和失败用例后才写入支持范围。

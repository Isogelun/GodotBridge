# Godot 引擎 API 绑定与版本更新

[文档中心](../README.md) · [构建指南](../guides/build.md)

> **当前实现**　引擎 API 表可供不同语言复用。本文中的 Lua 表达式展示一种绑定方式。

GodotBridge ABI 0.5 使用同一份 Godot API JSON 生成类、继承链、属性、内置类型、方法、单例、信号、常量和工具函数的查询表。Core 通过 Godot Variant 完成构造、运算、索引和动态调用。Lua 持有复杂值的句柄，垃圾回收时通知 Core 释放。普通节点由场景管理，访问前检查存活状态。RefCounted 资源由 Variant 持有引用。只在主线程运行可信游戏脚本，开放的引擎方法具有宿主的文件和系统访问能力。

## 从节点到信号

```lua
local Controller = class("Controller")

function Controller:_ready()
    self.position = Vector3(1, 2, 3) + Vector3.UP
    self.target = self:get_node("Target")
    local timer = Timer.new()
    self:add_child(timer)
    timer.timeout.connect(Callable(self, StringName("on_timeout")))
    timer.start(1.0)
end

function Controller:on_timeout()
    if is_instance_valid(self.target) then
        self.target.position = self.position
    end
end

return Controller
```

示例使用 Node3D 和名为 Target 的 Node3D 子节点。新建 Node 后应添加到场景或调用 queue_free。ABI 0.5 支持实例方法内的 `timer.timeout.connect(fn)` 和显式的 `Godot.callable(self, fn)`。提前断开时传入相同的函数或 Callable。通过桥接建立的实例回调在卸载时断开，已排队的回调检查原实例的生命周期。[模块、属性与信号示例](../guides/lua-quick-start.md#模块属性与信号)

## Lua 用法

把 [WasdPlayer.lua](../../examples/lua/scripts/WasdPlayer.lua) 挂到 Node2D 或其子类。在项目的 InputMap 中把 move_left、move_right、move_up、move_down 分别关联 A、D、W、S。默认示例场景不依赖这四个动作。也可以直接读取方向。

```lua
local Player = class("Player")
Player.speed = export(240.0)

function Player:_process(delta)
    local d = Input.get_vector("move_left", "move_right", "move_up", "move_down")
    self.position = self.position + d * self.speed * delta
end

return Player
```

- self 可以用冒号调用方法。引擎返回的对象和值使用点调用，例如 self:get_tree().get_root()、v.normalized() 和 v.dot(v)。修改向量分量后请将副本写回节点。
- Array、Dictionary 和 Packed 数组由引擎构造。数组索引从 0 开始，#a 读取大小。可用 Godot.get(d, key) 和 Godot.set(d, key, value) 处理与方法名冲突的字典键。普通 Lua 表不会自动转换为引擎容器。
- 支持全局常量、类常量、枚举、静态方法和工具函数。使用 Godot.print、Godot.typeof 等明确选择引擎函数。布尔、数字和字符串默认转换为 Lua 原生值，不能直接在原生字符串上调用 Godot String 的成员。最多传入 64 个参数。
- 可调用范围受引擎版本、编辑器与运行环境、类是否可实例化、方法和参数类型影响。生成清单保留原始类描述，分派表排除虚回调、直接释放、脚本替换和手工引用计数等接口。typed 容器仍由引擎检查元素。Inspector 支持标量、空数组、空字典和 Resource 引用。Lua 回调限主线程。

## 验证范围

[复杂类型测试](../../tests/fixtures/lua/Variants.lua) 与 [移动测试](../../tests/fixtures/lua/Api.lua) 检查代表性调用。完整生成记录数不等于运行时逐个通过的接口数。内置编号从 Variant.Type 提取，版本测试会重新排序 JSON、增加方法并故意破坏关键签名。

## 生成和构建

从仓库根目录运行。首次构建参见 [Windows 工具链说明](../guides/build.md)。以下示例使用包含 VS 2026 生成器的 CMake 和本机 Python 3.12。仅检查生成结果时执行前三行即可。

```powershell
$api = (Resolve-Path 'thirdparty/godot-cpp/gdextension/extension_api-4-8.json').Path
$out = Join-Path $env:LOCALAPPDATA 'GodotBridge/build-checks/api-4-8'
python3.12 tools/generate_engine_api.py $api "$out/preview"
$godot = 'E:/SteamLibrary/steamapps/common/Godot Engine/godot.windows.opt.tools.64.exe'
cmake --preset windows-msvc -B $out "-DGODOTCPP_CUSTOM_API_FILE=$api" -DGB_BUILD_GODOT_INTEGRATION_TESTS=ON "-DGB_GODOT_EXECUTABLE=$godot"
if ($LASTEXITCODE) { throw 'Configure failed' }
cmake --build $out --config Release --target gb_core gb_lang_lua gb_test_lua_host --parallel 8
if ($LASTEXITCODE) { throw 'Build failed' }
ctest --test-dir $out -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed' }
./examples/lua/deploy_bridge.ps1 -BuildDir $out
```

默认使用 ``GODOTCPP_API_VERSION=4.8`` 选择随 godot-cpp 提供的版本文件。指定 ``GODOTCPP_CUSTOM_API_FILE`` 时优先使用该 JSON，文件名可以不同。两个生成器和集成测试使用同一个输入。清空该缓存选项可恢复默认选择。

构建输出位于 ``core/bindings/``。``engine_api.inc`` 编译进 Core，``engine_api.json`` 供查看和比较版本。成员种类 m、t、w、r、k、s 分别表示实例方法、静态方法、可写属性、只读属性、内置常量与信号。arguments 记录参数类型，required 指最少参数数，result 记录返回类型。实际项目只需成套更新两份 DLL 和 languages/lua/plugin.json，无需复制 API JSON。

## 更新 Godot 版本

1. 用目标编辑器在独立目录运行 ``--headless --dump-extension-api``，或选取对应版本官方 JSON。仅使用可信的 API 文件。
2. 修改上面命令的 api、out 和 godot，使用独立构建目录。对比两版生成清单，核对类型、方法、默认参数和移除项。输入文件或生成脚本变动会触发重新生成。
3. 移动所需的关键签名或构造器不兼容时，生成器会报错。检查 godot-cpp 固定提交、接口文件、精度、扩展最低版本及必需虚方法是否兼容。JSON 无法自动解决二进制接口变化。当前实测版本为 4.8 Steam Windows x86-64。
4. 跑生成器回归、Lua 单元测试和 Godot 集成测试。movement 用例覆盖静止、水平、斜向、自动处理帧、参数检查与向量往返。退出目标项目的游戏和编辑器后再更新插件。

# GodotBridge Lua 使用指南

[文档中心](../README.md) · [从源码构建](build.md)

> **使用示例**　开发语言插件请阅读[新语言适配教程](../adapter-guide.md)。

本指南按仓库当前可用的 Windows x64 + Godot 4.8 + Lua 示例编写。Lua 脚本可以作为 Godot 节点脚本挂载，导出属性和普通方法可由 Godot 场景及 GDScript 访问。

## 先运行仓库示例

1. 安装 Godot 4.8 标准版。确认下方目录树中的两份 DLL 都存在且匹配当前清单。若从源码检出后缺少 DLL，请先[构建并部署](build.md#运行完整测试)。
2. 在 Godot 项目管理器中导入仓库里的 `examples/lua/project.godot`。
3. 打开项目并运行主场景。
4. 查看 Godot 输出。正常运行时会出现 `LUA_BASIC_PASS`，并打印两个角色受击前后的生命值。

主场景 `Main.tscn` 中有两个 `Character.lua` 节点和两个 `Counter.lua` 节点，可用于检查每个节点的脚本实例状态相互独立。

## 安装到自己的 Godot 项目

1. 用 Godot 4.8 标准版创建或打开一个项目。
2. 将仓库中的整个 [godot_bridge 插件目录](../../examples/lua/addons/godot_bridge) 复制到项目的 `res://addons/godot_bridge/`。
3. 打开项目设置的“插件”页面，启用 **GodotBridge**。
4. 检查 Godot 输出面板，确认 Core 已加载，并看到 Lua 语言状态为 `loaded`。
5. 等待编辑器完成资源扫描后，关闭并重新打开项目。

项目中的目录结构如下：

```text
MyGame/
├── addons/
│   └── godot_bridge/
│       ├── godot_bridge.gdextension
│       ├── bin/windows-x86_64/gb_core.dll
│       └── languages/lua/bin/windows-x86_64/gb_lang_lua.dll
├── scenes/
└── scripts/
```

插件目录应整体复制，这样 `.gdextension`、语言清单和两份 DLL 的相对路径都能保持正确。

## 在 Visual Studio 中打开游戏项目

在 Windows 上启用 GodotBridge 后，等待 Godot 完成文件扫描。插件默认在 `project.godot` 旁生成 `<项目名>.slnx`，用 Visual Studio 2026 打开即可。使用 Visual Studio 2022 时，选择 **项目 → 工具 → GodotBridge · 生成 Visual Studio 2022 (.sln)**，再打开同目录的 `.sln`。这两个菜单都可以随时手动生成文件。

两种解决方案都引用项目根目录的 `<项目名>.GodotBridge.csproj`。安装 Visual Studio 的 .NET 桌面开发工作负载及 .NET 8 SDK。缺少 SDK 解析器的 VS 2022 可使用本机 C# targets 和 .NET Framework 4.8 引用程序集。两条构建路径分别写入 `.godotbridge` 下的子目录。

工作区按磁盘目录收录 `.lua`、`.gd`、`.cs`、`.tscn`、`.tres`、`.gdshader` 和 `project.godot`。文件增删和重命名由项目系统的通配规则处理。旧版 `sync_visual_studio.ps1` 已停用。启动程序为生成解决方案时使用的 Godot，参数为 `--path .`。这里的 `.cs` 作为浏览项，C# 游戏代码的编译与运行仍需对应的语言环境。

要改变自动生成格式，在 `project.godot` 的 `[godotbridge]` 段设置 `solution_format="sln"`（仅 VS 2022 格式）、`"both"`（两种格式）或 `"slnx"`（默认）。设置 `auto_generate_solution=false` 可切换到手动生成。手动选择格式会保留自动生成偏好。

同名解决方案已由其他工具或开发者创建时，插件改用 `<项目名>.GodotBridge.slnx` 或 `<项目名>.GodotBridge.sln`。带有 GodotBridge 生成标记的文件会自动更新，个人调试设置可放在 `.csproj.user` 中。

## 创建并挂载 Lua 脚本

选中场景树中的 Node 或 Node2D，点击“附加脚本”，语言选 **Bridge Lua**，模板选 **Lua Node**。默认可以使用 `res://new_script.lua`，也可以把脚本放在场景旁边或 `res://scripts/` 下。使用已有脚本时，将文件系统面板中的 `.lua` 文件拖到节点的 Inspector → Script 属性，保存场景后重开确认。

如果旧项目在 `project.godot` 的 `[godotbridge]` 下设置了 `script_roots=PackedStringArray("res://scripts")`，可将脚本放进该目录，或按需调整允许的目录。移除这一行会恢复默认范围。插件会排除项目根目录下的 `.godot/`、`.godotbridge/`、`addons/`、`script_templates/`、`node_modules/`、`thirdparty/` 和 `third_party/`。

下面的脚本展示类、导出属性和节点方法：

```lua
local Character = class("Character")

Character.health = export(100)
Character.title = export("unnamed")

function Character:receive_hit(damage)
    self.health = self.health - damage
end

function Character:describe()
    return self.title .. ":" .. self.health
end

return Character
```

将挂有此脚本的子节点命名为 `Character`。在父节点挂载以下 GDScript，使用默认属性运行场景时，输出应为 `75` 和 `unnamed:75`。

```gdscript
extends Node

func _ready() -> void:
    var character: Node = $Character
    character.call("receive_hit", 25)
    print(character.get("health"))
    print(character.call("describe"))
```

Lua 脚本通过 `class("类名")` 声明类，通过 `export(默认值)` 声明导出属性。默认值决定属性类型，例如 `export(0)` 是整数、`export(0.0)` 是浮点数、`export("")` 是字符串。生命周期方法使用 `_ready()`、`_process(delta)` 等 Godot 方法名。

## 模块、属性与信号

ABI 0.5 需要配套的 Core、Lua DLL、`plugin.json` 和编辑器插件。更新时复制整个插件目录。静态扫描会编译检查语法，提取顶层声明。空类也能挂载。只返回数据或函数的模块可以用 `require` 加载。

```lua
-- res://scripts/waves.lua
return { count = 3, spawn = Vector2(42, 23) }
```

```lua
-- res://scripts/Tower.lua
local waves = require("scripts.waves")
local Tower = class("Tower", "Node2D")

Tower.targets = export(Array())
Tower.stats = export(Dictionary())
Tower.icon = export(Resource)
Tower.damaged = signal("damage", "target")

function Tower:_ready()
    self.position = waves.spawn
    self.damaged.connect(function(amount, target)
        Godot.print("damage ", amount, " on ", target)
    end)
    self.damaged.emit(3, self)
end

return Tower
```

- `require("scripts.waves")` 与 `require("res://scripts/waves.lua")` 共用一份 VM 缓存。模块在独立环境执行，循环依赖会报告路径，失败后可重试。返回表由调用者共享。修改模块后重新启动游戏以刷新缓存。
- 每个实例有独立的数组和字典默认值。资源槽 `export(Resource)` 默认为空，Inspector 可指定 Resource。两个节点显式引用同一资源时共享该引用。需要独立资源时调用 `duplicate()`。
- `class("Tower")` 默认继承 Node。Lua 子类可写成 `local Laser = class("Laser", require("scripts.Tower"))`。编辑器根据直接写在声明中的字符串或 `require` 提取基类。父类方法可通过 `require("scripts.Tower")._ready(self)` 调用。
- 在实例方法中可直接传函数给 `connect`。若要提前断开，保存函数并传给 `disconnect`，或保存 `Godot.callable(self, fn)` 返回的 Callable。连接、待执行的延迟调用和外部保存的 Callable 都会让闭包保持可用。最后一份 Callable 释放后，Lua 可以回收闭包。若自行把函数或 Callable 保存在长期存活的表里，用完后记得清掉该字段。
- 命名回调可以写成 `Callable(self, StringName("hit"))` 或 `Callable(self:get_node("."), "hit")`。创建时绑定目标节点当时的桥接脚本实例。卸载时桥接会断开登记的连接，已排队或手动保存的旧回调不会调用后来挂载的脚本。
- `Godot.load("res://...")` 加载引擎资源，Lua 的 `load` 仍用于编译代码。可用 `PI`、`TAU`、`INF`、`NAN` 或相应的 `Godot.` 名称。类常量使用 `HashingContext.HASH_SHA256` 等限定名。

## Lua 命令行调试

在项目根目录用支持标准输入输出的终端启动游戏。环境变量 `GB_LUA_BREAKPOINTS` 接受分号分隔的 `res://路径:行号`。以下 PowerShell 示例在示例游戏的伤害计算处暂停并输出局部变量与调用栈。

```powershell
$env:GB_LUA_BREAKPOINTS = "res://scripts/Character.lua:14"
try {
    "locals`nstack`nstep`ncontinue" | & $godot --headless --path . 2>&1
} finally {
    Remove-Item Env:GB_LUA_BREAKPOINTS
}
```

`$godot` 指向 Godot 可执行文件。调试器支持 `locals`、`stack`、`step`、`continue`、`detach`。局部变量显示标量值和复杂值的类型。输入结束时自动脱离。默认关闭调试钩子。Visual Studio 的图形断点需要单独的调试适配器。

## 导出 Windows x86-64

安装匹配的 Godot 4.8 导出模板，启用 GodotBridge，使用 Windows Desktop 预设并选择导出所有资源。插件在导出时写入语言清单，并将 Lua DLL 放在输出目录的 `addons/godot_bridge/languages/lua/bin/windows-x86_64/`。分发时保留 EXE、PCK、`gb_core.dll` 和整棵输出目录。检查通过 FileAccess 读取的额外数据是否被 `.gdignore` 或导出过滤器排除。

## 从源码重新构建 DLL

当你修改 Core 或 Lua 适配器时，在仓库根目录用已安装的 CMake 预设构建：

```powershell
cmake --preset windows-msvc
cmake --build build --config Release --target gb_core gb_lang_lua
```

将新产物部署到示例插件目录：

```powershell
./examples/lua/deploy_bridge.ps1 -BuildDir ./build
```

部署后重新启动 Godot，再运行项目确认加载结果。构建 DLL 位于 `build/bin/Release/`，示例项目使用的 DLL 位于 `examples/lua/addons/godot_bridge/` 对应平台目录。

## 常见问题

| 现象 | 检查方式 |
|---|---|
| 启动时报 Core GDExtension 未加载 | 检查 `gb_core.dll` 是否存在，并确认使用 Windows x64 的 Godot 4.8。查看输出面板中的扩展加载错误。 |
| Lua 语言没有加载 | 检查 `languages/lua/plugin.json` 和 `gb_lang_lua.dll` 是否随插件目录复制，确认插件目录结构没有被打散。 |
| 找不到 `Bridge Lua` 或 `Lua Node` | 启用 GodotBridge 编辑器插件，等待资源扫描完成后重新打开项目。 |
| 节点方法或属性不存在 | 检查脚本是否成功保存并挂载到对应节点，查看输出面板中的 Lua 语法或加载错误。 |
| 修改 DLL 后仍是旧行为 | 关闭正在使用插件 DLL 的 Godot 编辑器，重新部署 DLL 后再启动项目。 |

当前可用范围和验收状态见[第一阶段总结](../reference/lua-runtime.md)。

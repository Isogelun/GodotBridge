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

两种解决方案共用 `.godotbridge/ide/GodotBridge.vcxproj`。需要安装 Visual Studio 的“使用 C++ 的桌面开发”工作负载。选择 **GodotBridge** 为启动项目，使用 **Debug | x64** 或 **Release | x64**，按 **F5** 启动当前 Godot 可执行文件。工作目录为游戏项目根目录，参数为 `--path .`。示例会在输出 `LUA_BASIC_PASS` 后自动退出。

工具项目列出 Lua、GDScript、场景、文本资源和着色器。Godot 扫描到文件增删或重命名时会更新清单。调试插件原生代码时请部署带匹配 PDB 的 DLL，构建步骤见下文。Lua 源码断点需要单独接入 Lua 调试器。

### 让新建脚本出现在已打开的解决方案中

Windows 桌面编辑器启动、项目文件清单变化或手动生成时，插件会在后台通过 Windows PowerShell 5.1 运行同目录的 `sync_visual_studio.ps1`。它通过 Visual Studio 自动化接口检查正在打开的 GodotBridge 工具项目，仅补登记清单中已有、磁盘上存在、VS 尚未列出的文件。无需重新编译 DLL。更新插件后重开 Godot 项目一次。

正在调试、项目有未保存的改动、同一版本的多个 VS 窗口或系统脚本策略都可能阻止同步。先保存项目并停止调试，再通过 **项目 → 工具** 选择对应的生成菜单。如果列表仍旧过期，或删除、重命名后有旧条目，请在 VS 重新加载 GodotBridge 项目。插件不会主动移除 VS 条目或关闭编辑器。

仅需生成磁盘文件时，在 `project.godot` 的 `[godotbridge]` 段设置 `sync_visual_studio=false`。无头运行时始终跳过 IDE 自动化。

要改变自动生成格式，在 `project.godot` 的 `[godotbridge]` 段设置 `solution_format="sln"`（仅 VS 2022 格式）、`"both"`（两种格式）或 `"slnx"`（默认）。设置 `auto_generate_solution=false` 可切换到手动生成。手动选择格式会保留自动生成偏好。

同名解决方案已由其他工具或开发者创建时，插件改用 `<项目名>.GodotBridge.slnx` 或 `<项目名>.GodotBridge.sln`。带有 GodotBridge 生成标记的文件会自动更新，个人调试设置可放在 `.vcxproj.user` 中。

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

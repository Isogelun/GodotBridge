# GodotBridge 任务单 · 在标准版 Godot 中完成 Lua 单语言适配

[文档中心](../README.md) · [当前构建指南](../guides/build.md)

> **历史任务单**　仅用于追溯第一阶段的环境、原生导入问题和当时的要求。以下绝对路径、阶段目标和汇报格式不适用于新的接入任务。

请在 Windows x64 的 `D:\MineCode\GodotBridge` 中直接实现、构建并测试。**本轮交付一个能在本机 Steam 标准版 Godot 4.8 中打开的 Lua 示例项目。** 开发者能把同一个 `.lua` 脚本直接挂到两个 Node 上，在 Inspector 编辑属性、保存场景，运行时通过 GDScript 调用 Lua 方法，停止时安全释放实例。

本轮只做 Lua 和它需要的通用 Core、SDK、测试。C++20 仍用于编写 Core 和原生适配器。推迟 .NET SDK、CoreCLR、C#、C++ 游戏脚本、TypeScript、Bun 宿主、跨语言继承和全量绑定生成。Lua 验收结束后回报，其他语言另开任务。

先读 [架构第 2、3 节](../design/architecture.md#2-godot-如何识别多种语言)、[适配指南](../adapter-guide.md) 和 [A1–A6](../design/roadmap.md#basic)。以工作区现有代码为起点，包括尚未加入 Git 的文件。保留他人改动，不清理已有构建目录，不提交或推送。若在另一份检出中缺少下述源码，先确认拿到了完整工作区。

## 1. 先检查已有安装

在同一 PowerShell 7 会话中执行下列命令。本机已核实版本为 `4.8.stable.steam.6b1d9928d`，直接使用现有 EXE。若 Steam 库迁移，先更新路径。

```powershell
Set-Location -LiteralPath 'D:\MineCode\GodotBridge'
git status --short
$godot = 'E:\SteamLibrary\steamapps\common\Godot Engine\godot.windows.opt.tools.64.exe'
if (-not (Test-Path -LiteralPath $godot -PathType Leaf)) { throw 'Check Steam library path' }
```

保留 Steam Godot 4.8 及系统默认工具。仓库已带 `thirdparty/lua` 的 Lua 5.4.8 源码，直接复用。无需安装全局 Lua 或使用 PATH 中的 Lua 5.1。

## 2. 固定构建依赖

从 [godot-cpp 官方仓库](https://github.com/godotengine/godot-cpp) 选择支持 Godot 4.8 API 的提交。在 Core 构建中固定完整提交哈希，记录来源、许可和 API 版本。保留仅构建 Lua 宿主测试的路径，避免它依赖 Godot。

最低目标为 Godot 4.8，Core 的 `.gdextension` 在 `[configuration]` 中声明 `compatibility_minimum = "4.8"`。低于 4.8 的版本不保证兼容。若 Steam 已升级到更高次版本，分别验证当前 Steam 版本和 4.8 基线，避免仅凭新版运行结果推断最低版本可用。

## 3. 验证安装

在临时目录验证引擎版本并导出 API 描述。保留输出管道，等待 Steam 版 EXE 退出后再读取文件。

```powershell
$ErrorActionPreference = 'Stop'
$check = Join-Path $env:TEMP ("GodotBridge-check-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $check | Out-Null
Push-Location -LiteralPath $check
try {
    & $godot --version | Out-String
    if ($LASTEXITCODE -ne 0) { throw 'Godot version failed' }
    & $godot --headless --dump-extension-api | Out-String
    if ($LASTEXITCODE -ne 0) { throw 'Godot API export failed' }
    $header = (Get-Content -LiteralPath 'extension_api.json' -Raw | ConvertFrom-Json -AsHashtable -Depth 100).header
    $header | Format-List
    if ($header.version_major -ne 4 -or $header.version_minor -lt 8 -or
        $header.version_status -ne 'stable') { throw 'Expected stable Godot 4.x with minor >= 8' }
    if ($header.version_minor -gt 8) { Write-Warning 'Test the 4.8 baseline separately' }
    Join-Path $check 'extension_api.json'
} finally {
    Pop-Location
}
```

## 4. 复查现有 Lua 适配器

在项目根目录使用 VS 2026 自带的 CMake 和 CTest。系统默认 CMake 4.1.2 缺少项目预设使用的 `Visual Studio 18 2026` 生成器。以下命令用独立临时目录，避免影响其他人的 `build\`。

```powershell
Set-Location -LiteralPath 'D:\MineCode\GodotBridge'
$bin = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$out = Join-Path $env:LOCALAPPDATA ("GodotBridge\build-checks\" + [guid]::NewGuid().ToString('N'))
& "$bin\cmake.exe" --version
& "$bin\cmake.exe" --preset windows-msvc -B $out
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
& "$bin\cmake.exe" --build $out --config Release --target gb_test_lua_host
if ($LASTEXITCODE -ne 0) { throw 'Lua host build failed' }
& "$bin\ctest.exe" --test-dir $out -C Release -R '^lua_adapter_basic$' --no-tests=error --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'Lua test failed' }
git status --short
```

当前 `tests/unit/lua_host_main.cpp` 用模拟宿主加载 DLL，覆盖 ABI、实例隔离、属性、方法、部分异常和销毁。继续使用上面的 PowerShell 会话运行 Godot 集成验收。把路径改为本机的 Godot 4.8 和 Python 3.8 以上解释器。

```powershell
$godot = 'E:\SteamLibrary\steamapps\common\Godot Engine\godot.windows.opt.tools.64.exe'
$python = Join-Path $HOME '.local\bin\python3.12.exe'
& "$bin\cmake.exe" --preset windows-msvc -B $out -DGB_BUILD_CORE=ON -DGB_BUILD_GODOT_INTEGRATION_TESTS=ON "-DGB_GODOT_EXECUTABLE=$godot" "-DPython3_EXECUTABLE=$python"
if ($LASTEXITCODE) { throw 'Integration configure failed' }
& "$bin\cmake.exe" --build $out --config Release --target gb_core gb_lang_lua gb_test_lua_host
if ($LASTEXITCODE) { throw 'Build failed' }
& "$bin\ctest.exe" --test-dir $out -C Release --no-tests=error --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed' }
& .\examples\lua\deploy_bridge.ps1 -BuildDir $out
```

部署前关闭使用示例 DLL 的编辑器。实际项目复制整个 `examples/lua/addons/godot_bridge` 到 `res://addons/godot_bridge`。第一次打开等待扫描结束，关闭并重开项目，再选择 **Bridge Lua** 和 **Lua Node**，把脚本保存到默认的 `res://scripts/` 下。

### Godot 4.8 Steam 已知限制

- 首次打开项目时，创建脚本对话框可能只列出 GDScript。对话框初始化时枚举语言，首次扫描发现的扩展会在下次打开项目时提前加载。
- 仅有类声明和返回语句的 Lua 文件无法提供当前扫描接口需要的成员声明。保留模板里的 `_ready` 方法或添加导出属性。
- 原生 `--headless --import` 在退出时曾有 9/59 次访问冲突，根因未确认。默认集成测试在临时项目中启动无头编辑器，等待主场景进入索引、扫描空闲至少 500 毫秒，检查 Lua 加载和扩展登记，再运行场景和编辑器用例。此流程通过不代表原生导入退出问题已修复。单独复测原生路径可运行下列命令，非零退出仍会使测试失败。

```powershell
& $python tests\integration\run.py $godot "$out\bin\Release\gb_core.dll" "$out\bin\Release\gb_lang_lua.dll" --use-import
```

## 5. 开发顺序

1. **接通 Core 和 Lua 插件。** 检查 `sdk/c/include/godotbridge/godotbridge.h`、`languages/lua/plugin.json`、`languages/lua/native/` 和 `languages/lua/runtime/`。新增最小 `gb_core` GDExtension，按清单加载 `gb_lang_lua.dll` 并调用 `gb_plugin_init`。核对 ABI、表大小和必需函数。Core 独立于 Lua VM，未启用插件时也能启动。注册失败时回滚。
2. **让 Godot 识别脚本。** 注册 `Bridge Lua`、`BridgeLuaScript`、加载器和保存器。让 `res://scripts/Character.lua` 可以直接作为 Node 的脚本资源保存和重开。按需补充公开属性、方法签名和默认值的描述，避免把角色字段写死在 Core。若扩展 ABI，按兼容规则同步清单和测试。
3. **接通实例与编辑器。** 将每份 Lua 实例表绑定到已有 owner，转发属性、方法、返回值、错误和生命周期。每帧只由 Godot 触发一次处理回调。编辑器用占位实例展示导出属性，普通脚本不运行游戏逻辑。卸载时让旧句柄失效，释放 Lua 引用、模块和插件。
4. **交付可打开的示例。** 在 `examples/lua/` 补齐 `project.godot`、主场景、测试入口和插件部署步骤。两个 Node 直接挂已有 `scripts/Character.lua`，GDScript 只负责调用和检查结果。提供从干净构建目录生成并部署 Core、Lua DLL、清单和扩展配置的命令。

## 6. 验收

先跑最小场景。两个节点都使用默认值，A、B 的 `health` 均为 100。执行 `A.call("receive_hit", 50)` 后，**A 为 50，B 为 100**，且 `A.call("describe")` 返回 `unnamed:50`。现有纯 Lua 角色直接扣血。护甲减伤到 60 属于后续 C# 与 Lua 联合用例 X1。

随后逐项验证下表。在独立场景副本测试属性保存和缺失依赖，避免更改默认值或破坏正常示例。

| 用例 | 通过条件 |
|---|---|
| A1 生命周期 | 两个实例首次入树各触发一次 `_ready`，连续多帧逐帧核对 `_process` 次数 |
| A2 编辑器 | 在编辑器中挂载脚本，修改 A 的 `health` 和 `title`，保存重开后 A 保留修改，B 仍为默认值。确认编辑器未运行普通游戏逻辑 |
| A3 调用与诊断 | 从 GDScript 验证合法和非法参数、声明整数范围外的输入、Lua 异常。非法调用保持状态，报告源路径、方法及可用行号，后续合法调用仍成功 |
| A4 失效处理 | 卸下、重挂、调用旧回调，再释放节点。旧实例不可访问，另一个节点工作正常 |
| A5 重复装卸 | 在 Godot 中创建和销毁场景 100 次，记录活跃实例、Lua 引用及连接数，清理后回到基线 |
| A6 缺失依赖 | 在测试副本中移走 Lua 插件 DLL 再启动，记录具体缺失路径和恢复方法，Core 与 GDScript 仍可运行 |

在 `tests/integration/` 提供可重复运行的无头测试，成功退出码为 0，失败返回非零。检查错误输出和退出日志。编辑器挂载与 Inspector 保存重开需单独核实。没有实际执行的项目标为未测，并写明原因。其他语言、完整双语言 G1/G2 和跨语言 X1/X2 均留待后续阶段。

## 7. 回报格式

```text
Steam 标准版 Godot：实际完整版本、EXE 绝对路径、4.8 基线结果及其他实测版本的结果
Godot API 导出：结果、extension_api.json 路径
依赖：godot-cpp 提交、Lua 版本、插件 ABI、下载来源与校验结果
Lua 宿主：CMake 版本、lua_adapter_basic 实际执行数和结果
交付物：改动文件、构建和部署命令、示例路径、无头与编辑器复现步骤
实测：A/B 生命值、describe 返回值、A1–A6 逐项状态、日志和退出码
阻塞项：失败命令、关键错误和仍需处理的事项
```

# 在 Windows 构建并验证 Lua 对照组

[文档中心](../README.md) · [下一步：编写适配器](../adapter-guide.md)

先用已实现的 Lua 插件区分环境故障和新适配器错误。以下命令在仓库根目录的同一个 PowerShell 7.4 或更高版本的会话中执行。首次测试不需要系统 Lua、编辑器或 .NET。

## 先跑独立宿主

安装 Visual Studio 2026 的 C++ 桌面工作负载和 Windows SDK，使用含 `Visual Studio 18 2026` 生成器的 CMake。根预设指定了这个生成器，仅满足 CMake 版本下限可能仍然无法配置。下面以 Community 版为例，其他版本调整 `$bin`。

```powershell
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$bin = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$env:Path = "$bin;$env:Path"
$out = Join-Path $env:LOCALAPPDATA ("GodotBridge/build-checks/" + [guid]::NewGuid().ToString("N"))
cmake --version
cmake --preset windows-msvc -B $out -DGB_BUILD_CORE=OFF -DGB_BUILD_GODOT_INTEGRATION_TESTS=OFF
cmake --build $out --config Release --target gb_test_lua_host --parallel 8
ctest --test-dir $out -C Release -R '^lua_adapter_basic$' --no-tests=error --output-on-failure
```

看到 `lua_adapter_basic ... Passed` 后可以直接做[最小插件练习](../adapters/first-plugin.md)。此路径只需要仓库内的 `thirdparty/lua/src`、SDK 与宿主。若找不到源文件，先检查工作区是否完整。

## 运行完整测试

需额外准备标准版 Godot 4.8 x64、Python 3.8 以上和对应 godot-cpp。这里使用 Python 3.12，修改 `$godot` 指向实际引擎 EXE。完整构建需包含 [Core 引擎访问代码](../../core/src/interop/engine.cpp)、[生成器](../../tools/generate_engine_api.py)和[生成器测试](../../tests/unit/engine_api.py)。[Core 的构建规则](../../core/CMakeLists.txt)固定 godot-cpp 提交，本地目录缺失时会尝试联网获取。

```powershell
$godot = 'E:/SteamLibrary/steamapps/common/Godot Engine/godot.windows.opt.tools.64.exe'
$python = (Get-Command python3.12.exe).Source
if (!(Test-Path -LiteralPath $godot)) { throw 'Set $godot to the Godot 4.8 executable' }
cmake --preset windows-msvc -B $out -DGB_BUILD_CORE=ON -DGB_BUILD_GODOT_INTEGRATION_TESTS=ON "-DGB_GODOT_EXECUTABLE=$godot" "-DPython3_EXECUTABLE=$python"
cmake --build $out --config Release --target gb_core gb_lang_lua gb_test_lua_host --parallel 8
ctest --test-dir $out -C Release -N
ctest --test-dir $out -C Release --no-tests=error --output-on-failure
```

检查列表中包含 `lua_adapter_basic`、`engine_api_generation`、`lua_godot_integration`。集成测试自动创建独立项目副本并放入新编译的 DLL，无需覆盖自己的示例工程。详细日志位于 `$out/Testing/Temporary/LastTest.log`。参见[验收指南](../delivery.md)。

## 手动运行示例

只在希望更新本地 Lua 示例时执行。先关闭正在使用这些 DLL 的编辑器和游戏。命令会更新示例中的两份 DLL 和语言清单。

```powershell
./examples/lua/deploy_bridge.ps1 -BuildDir $out
```

打开 [examples/lua/project.godot](../../examples/lua/project.godot)，等待扫描完成。首次安装后若缺少脚本语言，重开项目。运行主场景应输出 `LUA_BASIC_PASS`。查看[项目使用说明](lua-quick-start.md)和[诊断入口](../delivery.md#按症状定位)。

# 开发一门新的脚本语言适配器

[文档中心](README.md) · [ABI 0.4](adapters/abi.md) · [验收与排错](delivery.md) · [交付清单](adapters/checklist.md)

**第一个目标**　让同一份新语言脚本挂到两个已有 Node 上。A 和 B 的生命值初始均为 100。调用 A 的 `receive_hit(50)` 后，A 返回 `unnamed:50`，B 仍为 100。这个目标不依赖跨语言继承、热重载或完整的 API 生成。

先跑[独立宿主](guides/build.md#先跑独立宿主)，再用[最小插件练习](adapters/first-plugin.md)理解函数表。下文以虚构的 **X** 为代号，统一使用 `x`、`Bridge X`、`BridgeXScript`、`.x` 和 `gb_lang_x`。示例名称在接入时需换成真实语言标识。

## 1. 新增一门语言，从哪里开始

先决定脚本如何声明整数 `health`、字符串 `title` 和两个公开方法。对照 [Character.lua](../examples/lua/scripts/Character.lua) 实现同样的行为，再加一个 [Counter](../examples/lua/scripts/Counter.lua) 测试首次入树和逐帧调用。保持 Godot 侧的公开名一致，方便复用断言。

| 你需要实现 | 建议位置 | 可复用的现有代码 |
|---|---|---|
| 语言清单、原生入口、VM 生命周期 | `languages/x/` | [Lua 清单](../languages/lua/plugin.json) · [插件入口](../languages/lua/native/plugin.cpp) |
| 编辑器声明、运行时类型转换 | `languages/x/native/` | [扫描器](../languages/lua/native/source_scan.cpp) · [值转换](../languages/lua/native/value.cpp) |
| 节点绑定、回调转发、资源加载 | 在 Core 登记新槽位 | [通用脚本类](../core/src/script/script_classes.cpp) · [实例桥接](../core/src/script/script_instance.cpp) |
| 示例项目和测试 | `examples/x/`、`tests/fixtures/x/` | [示例入口](../examples/lua/Main.gd) · [临时工程驱动](../tests/integration/run.py) |

## 2. 构建适配器并协商 ABI

在[根构建配置](../CMakeLists.txt)的 Lua 子目录旁登记 `add_subdirectory(languages/x)`。下列是 `languages/x/CMakeLists.txt` 的起点，文件名与运行时链接目标按实际工程补充。

```cmake
add_library(gb_lang_x SHARED native/plugin.cpp)
target_link_libraries(gb_lang_x PRIVATE gb_sdk_c)
if(MSVC)
    target_compile_options(gb_lang_x PRIVATE /utf-8)
endif()
set_target_properties(gb_lang_x PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME gb_lang_x)
```

用目标语言的 SDK 或运行时库链接这个插件，保持 Core 无需链接该 VM。通过 [C 头文件](../sdk/c/include/godotbridge/godotbridge.h)导出 `gb_plugin_init`。按[接口约定](adapters/abi.md)填入九个必需函数。先在独立宿主中验证一轮加载、两个实例、失败输入、恢复、逆序释放。此时不需要 Godot 节点。

## 3. 让 Godot 找到并绑定 X

在 [language_slots.inc](../core/src/script/language_slots.inc) 增加一行，保留现有 Lua 槽位。

```cpp
GB_LANGUAGE(BridgeXScript, "x", "Bridge X", "x")
```

创建 `languages/x/plugin.json`。`extension` 不含点，库路径相对于清单。务必同时核对插件实际返回的版本。

```json
{
  "id": "x",
  "display_name": "Bridge X",
  "script_type": "BridgeXScript",
  "extension": "x",
  "abi": { "major": 0, "minor": 4 },
  "entry": "gb_plugin_init",
  "libraries": { "windows-x86_64": "bin/windows-x86_64/gb_lang_x.dll" },
  "capabilities": []
}
```

运行完整配置后，用 `cmake --build $out --config Release --target gb_core gb_lang_x` 重新编译。将产物和清单放到测试项目的对应位置。

```text
res://addons/godot_bridge/
├── godot_bridge.gdextension
├── bin/windows-x86_64/gb_core.dll
└── languages/x/
    ├── plugin.json
    └── bin/windows-x86_64/gb_lang_x.dll
```

部署 VM 所需的附加依赖。保留现有 Lua 插件便于做共存验证。[现有部署脚本](../examples/lua/deploy_bridge.ps1)只复制 Lua 和 Core，不能自动部署 X。当前 Core 在编译期建立资源类，单独复制清单与 DLL 无法新增语言。

运行 `print(BridgeCore.get_languages())`，检查 X 的 `loaded` 为真。Godot 先注册槽位，再扫描清单，加载 DLL 后才匹配 ID、脚本类型和扩展名。菜单能选到 X 只证明注册完成。详见[启动图](reference/lua-runtime.md#启动与绑定)。

## 4. 分开实现声明和执行

**编辑器**　为 `scan_source` 实现只读分析。逐条调用声明访问器，按 `kind` 填写属性或方法。属性给出类型名、名称、默认值和行号，方法给出类型名、名称、显式参数数和行号。不能为了展示 Inspector 执行脚本中的顶层业务代码。用一个只有方法的脚本确认仍能取得类名。

**运行时**　`load_module` 读取模块，`create_instance` 接收已有 owner 和实例句柄。每个节点独立保存可变状态。通过 `has_method` 探测可选生命周期，再由 `invoke_declared` 按名称调用。实现 `get_property`、`set_property`，统一处理默认值和类型错误。不要自行再派发一遍 `_process`。

**编译型语言**　先写出原始路径、编译产物和类型入口的对应关系。当前模块缓存按路径与源码复用，修改外部依赖可能不改变主脚本内容。首轮先验证停止游戏后重建并重启。增量失效和运行中换库要另设用例。

**替换 Lua 特例**　检查 [BridgeLanguage 模板与关键字](../core/src/script/script_classes.cpp)、[IDE 文件筛选](../examples/lua/addons/godot_bridge/solution.gd) 与 [脚本路径规则](../core/src/reflection/script_path.cpp)。创建 X 文件时应使用本语言的模板和命名规则，同时保留 Lua 行为。测试空类、只有方法、只有属性、辅助模块和语法错误。

## 5. 跑通两个调用方向

1. **Godot 调用 X**。给 `Main` 下的 `CharacterA`、`CharacterB` 挂同一份 X 脚本。复制[最小回归场景](adapters/checklist.md#最小回归场景)，将 `language_id` 改为 `x`。正确结果是 `ADAPTER_PASS` 和退出码 0。脚本缺失、状态串用、旧句柄仍有效均应失败。
2. **X 调用 Godot**。包一层 `engine_access`，先读写已有 Node2D 的 position，然后处理输入单例、原生方法、向量运算和失效对象。对照[移动夹具](../tests/fixtures/lua/Api.lua)与[复杂值夹具](../tests/fixtures/lua/Variants.lua)。保留相同输入和断言，替换语言语法。
3. **验证错误边界**。让同一实例先接受合法值，再触发错误类型、越界和主动异常。检查源位置、状态未变和下一次合法调用。对比 [Checked.lua](../tests/fixtures/lua/Checked.lua)，其中 int32 约束由测试脚本显式实现。

## 6. 回收资源并提交验证记录

先使旧实例无效，再解除 VM 引用。模块在最后一个资源引用释放时才可卸载。对后台 GC 的语言，要安排在允许访问 Godot 的线程回收宿主句柄。分别验证重挂、节点销毁、VM 关闭和初始化后未绑定任何节点便退出的情况。

按[验收指南](delivery.md)连续装卸场景并与 Lua 共存测试。现在的 `tests/integration/run.py` 含 Lua 专有目录、类名、DLL 名和诊断字符串。把这些参数提取到新测试或独立夹具中，复用 Godot 断言，确保 CTest 列表确实出现 X 的测试。最后填写[适配任务单](adapters/checklist.md)。任何未验证能力继续标为未测。

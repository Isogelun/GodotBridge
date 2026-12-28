# 语言适配验收与排错

[文档中心](README.md) · [接入教程](adapter-guide.md) · [交付记录模板](adapters/checklist.md) · [未来多语言用例](design/roadmap.md)

先执行[完整构建](guides/build.md#运行完整测试)。当前[默认集成驱动](../tests/integration/run.py)针对 Lua，其他语言必须给出自己的用例和实际执行记录。`ctest -N` 用于核对清单，真正的测试要去掉 `-N`。

## Basic

同一脚本挂到 CharacterA 和 CharacterB，初始生命值均为 100。只让 A 受击 50。检查 A = 50、B = 100、A 的描述为 `unnamed:50`。先验这一条，再扩展下表。测试夹具可以换语法，输入、输出和生命周期观察点保持一致。

| 用例 | 必须观察的结果 | 现有依据 |
|---|---|---|
| 独立宿主 | 主版本错误、短表、不完整宿主均能退出，未越界写表。正常路径创建和释放对象 | [模拟宿主](../tests/unit/lua_host_main.cpp) |
| A1 生命周期 | 两个实例各执行一次 ready，连续 8 帧各计数 8 次 | [运行时](../tests/integration/runtime.gd) |
| A2 编辑器 | 修改 A 后保存、重开仍为 73，B 保持 100，插件游戏实例数为 0 | [编辑器](../tests/integration/editor.gd) |
| A3 异常恢复 | 错误输入不改变原状态，错误包含源文件和方法行号，后续合法调用成功 | [检查脚本](../tests/fixtures/lua/Checked.lua) |
| A4 失效回调 | 换脚本时代次改变，旧回调守卫拒绝旧句柄，不影响另一个节点 | [生命周期断言](../tests/integration/runtime.gd) |
| A5 释放 | 100 次创建销毁后实例、模块和引用回到初始基线，另行记录 VM 堆变化 | [统计实现](../core/src/runtime/runtime.cpp) |
| A6 依赖缺失 | 只在测试副本移走语言库，诊断指出文件，Core 与 GDScript 仍可用 | [临时工程](../tests/integration/run.py) |
| 编辑器创建 | 内置模板、关闭模板、特殊文件名、自定义模板，保存重开仍可挂载 | [创建测试](../tests/integration/editor.gd) |
| 引擎双向调用 | 验证属性回写、方法、单例访问、向量与容器往返、显式断开信号、过期对象拒绝访问 | [移动](../tests/fixtures/lua/Api.lua) · [复杂值](../tests/fixtures/lua/Variants.lua) |
| 新语言共存 | 交替停用两个适配器并确认另一方继续执行，单独验证跨节点调用 | 待第二门语言接入 |

## 按症状定位

| 现象 | 最先检查 |
|---|---|
| CTest 只列出一项 | 是否配置了 `GB_BUILD_CORE=ON`、`GB_BUILD_GODOT_INTEGRATION_TESTS=ON` 和真实 Godot EXE |
| 菜单没有 X | `language_slots.inc`、是否重建并部署 Core、主扩展名或资源类型冲突、首次扫描是否完成 |
| 有语言选项却无法执行 | `BridgeCore.get_languages()` 中的 `loaded`、清单相对路径、DLL 依赖、入口名、ABI 与启动日志 |
| 加载正常但无法挂载 | 脚本根目录、排除目录、声明类型名、owner 是否为 Node 或其子类 |
| Inspector 没属性 | 检查 `scan_source` 和声明访问器，确认占位实例收到声明，避免通过执行脚本填补声明 |
| 方法返回空值 | 查看 `BridgeCore.get_last_error()`，区分正常空返回、方法缺失和已报告的脚本异常 |
| 节点释放后统计未清零 | 对照初始化基线，分别检查资源缓存、脚本实例数、插件引用和 `variant_handles` |
| 导入阶段偶发异常 | 区分默认的等待扫描流程与 `--use-import`，参阅[原生导入记录](archive/windows-lua-handoff.md) |

## 提交证据

报告测试项目、引擎完整版本、插件 ABI、构建配置、命令、退出码、预期诊断和实际计数。将缺失平台、未测能力及复现输入写入[交付清单](adapters/checklist.md)。两门语言共存通过后再按[跨语言 X1](design/roadmap.md#x1)验证虚分发。该用例有护甲，预期为 60。

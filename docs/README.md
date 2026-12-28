# GodotBridge 文档中心

**[第一次读源码？从 Godot 节点到一门新语言](reference/how-godotbridge-works.md)**　跟踪 CharacterA 受击和 Node2D 移动两条调用链，再看 C# 适配推演与源码阅读顺序。

[项目首页](../README.md) · **[从零开发语言适配器](adapter-guide.md)** · [提交前验收](delivery.md)

当前实现以 [C SDK 头文件](../sdk/c/include/godotbridge/godotbridge.h)和实际测试为准。文档按读者任务组织。首次贡献无需通读历史决策和规划。

## 新开发者阅读顺序

| 顺序 | 文档 | 读完后应能交付 |
|---|---|---|
| 1 | [准备工具链并跑通 Lua](guides/build.md) | 一份能证明本机环境正常的测试输出 |
| 2 | [最小插件练习](adapters/first-plugin.md) | 一个独立编译、可被测试宿主调用的 ABI 示例 |
| 3 | [接入一门新语言](adapter-guide.md) | 清单、槽位、声明、运行时对象及最小场景 |
| 4 | [验收与排错](delivery.md) | 区分宿主、编辑器、引擎和跨语言能力的测试证据 |
| 5 | [复制提交任务单](adapters/checklist.md) | 开发环境、接口决定、结果与未测范围 |

## 按问题查阅

| 问题 | 权威入口 |
|---|---|
| 仅想挂载 Lua，或者配置外部 IDE | [Lua 使用指南](guides/lua-quick-start.md) |
| 语言能选却无法执行，或 Inspector 没有属性 | [注册与运行时绑定](reference/lua-runtime.md#启动与绑定) · [两种实例](reference/lua-runtime.md#编辑和运行) |
| 字符串和 Variant 什么时候释放 | [ABI 与所有权](adapters/abi.md) · [对象失效图](reference/lua-runtime.md#释放与失效) |
| 调用引擎原生属性、方法、单例、信号 | [引擎 API 与版本更新](reference/engine-api.md) · [双向调用时序](reference/lua-runtime.md#双向调用) |
| Lua 为什么这样实现，哪里有测试依据 | [Lua 适配复盘与引用](adapters/lua-case-study.md) · [真实测试入口](../tests/CMakeLists.txt) |

## 规划和历史资料

`design/` 收录目标设计。`archive/` 保留历史交接资料。二者都不作为当前 SDK 必需接口清单。

- [设计总览](design/overview.md) · [系统架构](design/architecture.md) · [选型与取舍](design/decisions.md)
- [仓库目标布局](design/project-structure.md) · [游戏开发体验与 CLI 草案](design/game-workflow.md)
- [语言接口与类型模型](design/language-model.md) · [跨语言元数据样例](design/examples/character.json) · [里程碑与继承测试](design/roadmap.md)
- [Windows 首轮 Lua 交接记录](archive/windows-lua-handoff.md)

## 文档维护约定

SDK 表布局变化时同步 [ABI 参考](adapters/abi.md)、[最小练习](adapters/first-plugin.md)及[测试清单](delivery.md)。新增适配器在 `adapters/` 记录差异和证据，通用流程只在实操教程维护。新能力先在设计区标明目标，实际通过的行为再进入实现参考。变更路径时更新相对链接、锚点和源码注释引用。

### 旧文档迁移索引

| 原路径（相对 docs） | 当前入口 |
|---|---|
| `quick-start.md` | [`guides/lua-quick-start.md`](guides/lua-quick-start.md) |
| `phase-one.md` | [`reference/lua-runtime.md`](reference/lua-runtime.md) |
| `engine-api.md` | [`reference/engine-api.md`](reference/engine-api.md) |
| `adapter-checklist.md` | [`adapters/checklist.md`](adapters/checklist.md) |
| `lua-adaptation-review.md` | [`adapters/lua-case-study.md`](adapters/lua-case-study.md) |
| `architecture.md` | [`design/architecture.md`](design/architecture.md) |
| `design-decisions.md` | [`design/decisions.md`](design/decisions.md) |
| `project-structure.md` | [`design/project-structure.md`](design/project-structure.md) |
| `game-workflow.md` | [`design/game-workflow.md`](design/game-workflow.md) |
| `delivery.md` | [`design/roadmap.md`](design/roadmap.md) |
| `adapter-guide.md` | [`design/language-model.md`](design/language-model.md) |
| `examples/character.json` | [`design/examples/character.json`](design/examples/character.json) |
| `windows-setup-handoff.md` | [`archive/windows-lua-handoff.md`](archive/windows-lua-handoff.md) |

`adapter-guide.md` 和 `delivery.md` 继续作为源码注释的固定入口。原有的提案与长期用例分别保留在上表的语言模型和路线文档中。

# GodotBridge

让标准版 Godot 通过 GDExtension 使用其他脚本语言。当前已在 Windows x64 的 Steam Godot 4.8 上验证 Lua 5.4.8。C#、C++ 游戏脚本、TypeScript 和跨语言继承仍在设计阶段。

**[开发新语言适配器](docs/adapter-guide.md)** · [运行 Lua 示例](docs/guides/lua-quick-start.md) · [文档中心](docs/README.md)

## 先选一条路径

| 你想完成什么 | 第一步 | 如何确认 |
|---|---|---|
| 在游戏里使用 Lua | [部署并运行示例](docs/guides/lua-quick-start.md) | 输出 `LUA_BASIC_PASS`，两个角色生命值为 50 和 100 |
| 第一次贡献适配器 | [构建独立宿主](docs/guides/build.md#先跑独立宿主) → [最小插件练习](docs/adapters/first-plugin.md) | 不启动 Godot 就能验证函数表和实例隔离 |
| 给新语言接入编辑器和节点 | [实操教程](docs/adapter-guide.md) → [验收指南](docs/delivery.md) | 检查注册、保存重开、双向调用和释放 |
| 维护核心与引擎绑定 | [当前架构图](docs/reference/lua-runtime.md#运行架构) · [ABI 0.4](docs/adapters/abi.md) · [引擎 API](docs/reference/engine-api.md) | 核对接口边界和三项 CTest |
| 评估后续语言 | [Lua 复盘与引用](docs/adapters/lua-case-study.md) · [多语言设计总览](docs/design/overview.md) | 区分已验证的行为和目标方案 |

## 代码在哪里

```text
core/               Godot 扩展、语言槽位、脚本资源、实例和引擎访问
sdk/c/              Core 与原生插件共享的 C ABI
languages/lua/      Lua 插件、声明扫描器和内嵌运行时
tools/              Godot 引擎 API 表生成器
examples/lua/       示例游戏、编辑器插件与部署脚本
tests/              独立宿主、生成器回归与 Godot 集成测试
docs/               使用指南、适配教程、实现参考、设计和历史记录
```

目前每种语言需要在 [Core 槽位表](core/src/script/language_slots.inc)登记并重新编译 Core。插件自身通过 `gb_plugin_init` 导出 C 函数表。完整工作区包含生成脚本与测试夹具，首次构建前请[检查依赖](docs/guides/build.md)。

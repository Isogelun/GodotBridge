# 目录结构与模块分工

[文档中心](../README.md) · [新语言实操教程](../adapter-guide.md)

> **目标设计**　保留多语言规划和接口提案。当前可调用入口见 [ABI 0.4](../adapters/abi.md)，已落地的测试见[验收指南](../delivery.md)。

[首页](../../README.md) · [架构原理](architecture.md) · [游戏项目工作流](game-workflow.md) · [语言适配](language-model.md)

维护 GodotBridge 时会遇到三棵目录树。**框架仓库**保存可维护的源码，**插件发行包**交付给游戏开发者，**游戏项目**保存场景、业务脚本和可再生成的本地缓存。三者不能按同一套规则提交或打包。

> 当前实现包含 `core/`、`sdk/c/`、`languages/lua/`、`tools/generate_engine_api.py`、`examples/lua/` 与 `tests/`。编辑器插件当前位于 `examples/lua/addons/godot_bridge/`，Lua 运行时辅助脚本已编入 DLL。下文展示长期布局，实际文件见[复用边界](../reference/lua-runtime.md#2-哪些代码应复用)。

## 框架仓库

官方插件与 Core 在同一仓库共同演进。第三方插件可以独立维护，只依赖已发布的 SDK 和目标平台工具链。

```text
GodotBridge/
├── core/                            Godot 加载的 GDExtension
│   ├── include/                     Core 内部头文件
│   ├── src/
│   │   ├── godot/                   扩展入口、初始化层级、Godot 类型注册
│   │   ├── script/                  语言、脚本资源、实例、加载器、保存器
│   │   ├── runtime/                 插件发现、ABI 协商、帧调度与退出
│   │   ├── reflection/              类型键、类表、继承校验与方法槽
│   │   ├── object/                  ObjectID、实例代次、引用与失效处理
│   │   ├── dispatch/                普通调用、虚方法调用、父类调用
│   │   ├── interop/                 Variant、Callable、信号与跨语言转换
│   │   └── diagnostics/             错误位置、调用栈、运行时计数
│   └── CMakeLists.txt
├── sdk/                             向插件作者发布的接口
│   ├── c/include/godotbridge/       C ABI、句柄、值、状态码、双向函数表
│   ├── cpp/include/godotbridge/     C++ 封装、所有权辅助类
│   └── examples/                    最小外部插件，不引用 Core 私有头
├── languages/                       官方语言适配器，详见下节
│   ├── csharp/
│   ├── lua/
│   ├── cpp/
│   └── typescript/
├── tools/                           开发与构建工具，优先 TypeScript + Bun
│   ├── cli/                         gbridge 命令入口和诊断输出
│   ├── metadata/                    声明格式、版本校验、公开名映射
│   ├── codegen/
│   │   ├── parser/                  读取 Godot extension_api.json
│   │   ├── model/                   统一引擎 API 模型
│   │   ├── generators/              遍历类型、生成任务与输出清单
│   │   └── templates/               多语言共用模板与声明规则
│   ├── build/                       增量依赖图、构建版本、清单切换
│   └── packaging/                   按平台组装发行包、依赖与许可声明
├── editor/addons/godot_bridge/      编辑器插件源码
│   ├── plugin.cfg
│   ├── plugin.gd                    启用、禁用与语言管理面板
│   ├── inspector/                   属性提示与错误定位
│   ├── templates/                   新建脚本模板
│   └── export/                      导出清单与依赖收集
├── examples/                        可直接打开的示例项目
│   ├── hello_world/
│   ├── csharp/
│   ├── lua/
│   ├── cpp/
│   ├── typescript/
│   └── mixed_language/              同一场景中的跨语言角色
├── tests/
│   ├── unit/                        签名、方法表、句柄代次、数值边界
│   ├── fixtures/                    固定输入与预期输出
│   ├── integration/                 标准 Godot 场景和无头运行
│   ├── compatibility/               引擎、插件 ABI 与平台组合
│   └── benchmarks/                  方法调用、数组转换、帧调度
├── thirdparty/godot-cpp/            固定到验证过的提交
├── cmake/                           平台、依赖和构建辅助模块
├── docs/                            设计、适配指南和验收用例
├── .github/workflows/               构建、测试与发行检查
├── CMakeLists.txt                   聚合各目标，允许单独构建 Core
├── CMakePresets.json                可共享的构建预设
├── CONTRIBUTING.md                  贡献指南
├── LICENSE                          维护者确认许可后加入
└── README.md
```

### 各语言插件内部

```text
languages/
├── csharp/
│   ├── native/                      nethost、hostfxr、托管入口加载
│   ├── managed/                     托管句柄、异常、加载上下文、主线程调度
│   ├── generators/                  Roslyn 分析与代理生成
│   ├── bindings/                    Godot API 的 C# 映射规则和手写补充
│   └── sdk/                         MSBuild targets 与 NuGet 打包
├── lua/
│   ├── native/                      Lua C API、栈保护、userdata 与注册表
│   ├── runtime/                     class、export、super 与协程支持
│   ├── analyzer/                    公开声明、注解和源码定位
│   └── bindings/                    Lua 绑定规则与 LuaLS 声明模板
├── cpp/
│   ├── compiler/                    Clang 或 MSVC 编译与链接驱动
│   ├── reflection/                  脚本标记、公开成员与 Clang AST
│   ├── runtime/                     模块加载、实例工厂与安全卸载
│   ├── bindings/                    包装已有节点的 C++ 脚本基类
│   └── codegen/                     注册入口、虚方法与父类转发代码
└── typescript/
    ├── native/                      C ABI 入口及 JS 对象句柄管理
    ├── compiler/                    TS 分析、转译、模块解析与源码映射
    ├── runtime/
    │   ├── backend/                 创建上下文、调用、帧调度和停止接口
    │   └── bun/                     进程内 Bun 宿主验证
    ├── bindings/                    JS 绑定、代理模块与类型映射
    └── codegen/                     godot.d.ts 和项目声明生成
```

**两个容易放错的位置**

- `sdk/cpp/` 给用 C++ 编写语言插件的开发者使用。`languages/cpp/` 给希望把 `Player.cpp` 挂在节点上的游戏开发者使用。只开发 Lua 适配器时可以依赖前者，无需安装后者。
- `tools/codegen/` 理解 Godot 方法签名和统一类型。如何把签名写成 C#、Lua、C++ 或 TS 由对应语言负责。`bindings/` 放手写规则、模板和特殊实现，机器生成的整套 API 放构建目录。

## 依赖方向与构建目标

| 目标名草案 | 允许依赖 | 保持独立的部分 |
|---|---|---|
| `gb_sdk_c` | C 标准类型与公开头文件 | Godot 内部头、STL、任何 VM |
| `gb_sdk_cpp` | `gb_sdk_c`、C++20 | Core 私有实现、游戏脚本模块 |
| `gb_core` | godot-cpp、`gb_sdk_c` | Core 应能在没有 .NET、Lua、Bun 时构建和加载 |
| `gb_lang_<id>` | SDK、该语言运行时及配套绑定 | 其他语言插件的实现和私有对象布局 |
| `gbridge` | 项目配置、类型模型、工具适配器 | 游戏运行时无需启动 CLI 或加载开发工具 |
| `GameScripts` | 当前项目的 C++ 脚本 API 与生成代理 | 用户无需实现 Core 的 GDExtension 入口 |

工具链可以调用 Roslyn、Clang 等专用程序。给 Core 增加一门语言时，先检查能否只新增插件、生成规则和测试。如果必须给分发器写 `if language == ...`，先确认 SDK 缺失的是哪种通用能力。

## 插件发行包

以下以 Windows x64 和 C#、Lua 两个已选语言为例。发行目录建议由打包工具生成。实际文件名待构建目标确定。

```text
addons/godot_bridge/
├── plugin.cfg
├── plugin.gd
├── godot_bridge.gdextension          只有 Core 是引擎扩展入口
├── bin/windows-x86_64/
│   └── gb_core.dll
├── languages/
│   ├── csharp/
│   │   ├── plugin.json               语言 ID、ABI、目标平台与依赖
│   │   ├── bin/windows-x86_64/gb_lang_csharp.dll
│   │   └── managed/                  托管桥接程序集和宿主配置
│   └── lua/
│       ├── plugin.json
│       ├── bin/windows-x86_64/gb_lang_lua.dll
│       └── runtime/                  Lua 运行时辅助模块
├── editor/                           编辑器面板、模板与导出工具
└── licenses/                         随包分发的第三方声明
```

游戏开发者把此目录放入[游戏项目](game-workflow.md#游戏目录)。导出工具依据清单显式收集 Core 动态加载的库及其传递依赖，不能假定 Godot 会自动发现它们。目标平台需要真实文件路径的动态库和托管组件应按加载器要求部署，并在导出后验证位置。客户端不携带未启用的语言、编译器、SDK 和编辑器插件。

## 改动应该落在哪里

| 需求 | 主改位置 | 需要同步检查 |
|---|---|---|
| 新增语言 X | `languages/x/` 和插件清单 | 独立插件示例、A1 至 A6、平台依赖 |
| 暴露一种新的 Godot 数学类型 | `tools/codegen/model/` 和各语言 `bindings/` | 精度、复制行为、往返测试、IDE 声明 |
| 修复父类调用重复进入覆盖方法 | `core/src/dispatch/` 及对应代理生成器 | [X1](roadmap.md#x1) 和 [X3](roadmap.md#x3-反方向继承) 的调用次数 |
| 修复卸下脚本后的延迟回调 | `core/src/object/`、`interop/` 和插件回调释放逻辑 | A4、A5、X2 与销毁顺序 |
| 为 SDK 增加函数 | `sdk/c/`、`sdk/cpp/` 和宿主服务表 | 旧版插件、结构大小、能力协商与错误信息 |
| 修复发布包缺库 | `tools/packaging/`、`editor/addons/godot_bridge/export/` | 无开发 SDK 的干净环境启动 |

### 以 X1 为例拆分第一批提交

1. Core 开发者在 `tests/unit/` 用两个测试适配器实现一次虚调用与一次父类调用。这里可以先不启动真实 VM。
2. 工具开发者用 [character.json](examples/character.json) 检查类型键、方法槽、签名和两个公开属性。初期直接读取该示例，避免并行维护多个不一致的副本。
3. C# 和 Lua 开发者分别在自己的语言目录实现对象绑定、显式父类入口及覆盖方法。把用户可读的脚本放进 `examples/mixed_language/scripts/`。
4. 集成开发者在 `tests/integration/` 启动同一示例场景，按 [X1](roadmap.md#x1) 断言两个角色的最终状态。若为自动化测试补充无头入口，明确返回成功或失败退出码，避免只打印日志后一直等待。

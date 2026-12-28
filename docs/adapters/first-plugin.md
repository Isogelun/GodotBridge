# 最小插件练习：让两个实例各自保存生命值

[文档中心](../README.md) · [上一步：准备工具链](../guides/build.md#先跑独立宿主) · [下一步：接入真实语言](../adapter-guide.md#2-构建适配器并协商-abi)

练习使用仓库的 [C SDK](../../sdk/c/include/godotbridge/godotbridge.h)。只需 C++20 和 CMake。先用一个固定的 Character 对象看清 ABI 如何连接宿主、模块和实例，再用你的语言对象替换它。示例不会登记新语言、改动游戏或依赖 Lua、Godot、.NET。

## 运行

在仓库根目录执行。Windows 使用安装了 C++ 工作负载的 VS 2026 和支持该生成器的 CMake，环境设置见[构建指南](../guides/build.md)。

```powershell
$exercise = Join-Path $env:LOCALAPPDATA ("GodotBridge/build-checks/gb-contract-" + [guid]::NewGuid().ToString("N"))
cmake -S docs/adapters/example -B $exercise -G "Visual Studio 18 2026" -A x64
cmake --build $exercise --config Release
ctest --test-dir $exercise -C Release -V --no-tests=error
```

成功时输出 `ADAPTER_CONTRACT_PASS` 和 `adapter_contract ... Passed`。失败时查看输出中的断言行号。此目标独立于根项目 CTest。

| 阅读位置 | 关注点 |
|---|---|
| [独立构建文件](example/CMakeLists.txt) | 同一份插件实现生成共享库和测试可执行文件。宿主直接链接实现，便于断点调试 |
| [插件实现](example/plugin.cpp) | 查找 `gb_plugin_init`，对照九个必需入口。一个 Context 持有模块状态，两个 Character 分开分配 |
| [测试宿主](example/host.cpp) | 先模拟版本冲突，再创建两个实例。拒绝错误类型后，合法伤害仍能执行。最后销毁实例、释放模块、关闭上下文 |

## 如何读懂一次调用

宿主传入 `GB_InvokeRequest`，其中方法名由地址和字节长度组成。`receive_hit` 长度为 11。`invoke` 检查方法名、参数数目和类型后，只修改 `obj` 指向的角色。测试通过 `get_property` 分别观察 A 为 50 和 B 为 100。随后对 B 使用 `set_property` 写入 73，验证属性路径独立工作。

试做一个小改动：在测试宿主的 `api.destroy_instance(ctx, b)` 之前，新增一次 B 受到 10 点伤害的调用。检查 B 变为 63 而 A 保持 50。再把方法名改成不存在的名称，检查返回 `GB_ERROR_NOT_FOUND` 且数据未变。

## 从练习过渡到正式插件

- 示例只接受完整的同版本表。正式插件应按容量处理可选尾部，参考 [Lua 的协商代码](../../languages/lua/native/plugin.cpp) 和 [ABI 参考](abi.md)。
- 练习固定一个模块、一个整数属性和一个方法。目标语言需要解析或编译真实源码、反射成员、保存 VM 引用并报告可定位的异常。完整双节点场景还要求 `title` 和 `describe`。
- 这里的 owner 和实例句柄是模拟值。宿主未提供引擎服务，也没有通过动态装载验证 DLL 的符号和依赖。通过本练习不能声明已支持 Godot。继续完成[语言槽位与清单](../adapter-guide.md#3-让-godot-找到并绑定-x)和[真实场景验收](../delivery.md)。

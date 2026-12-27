cmake_minimum_required(VERSION 3.24)
project(GodotBridge LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Core 与语言插件都静态链接 CRT，与 godot-cpp 的默认一致；部署到游戏项目的 DLL 不依赖 VC 运行库。
# 必须在创建任何目标之前设置，保证首次配置和后续配置得到相同结果。
if(MSVC AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "MSVC runtime library")
endif()

# Core 与插件之间不跨模块传递 STL、异常或 godot-cpp 对象布局，见 docs/adapter-guide.md。
add_subdirectory(sdk/c)

# 语言插件按项目需要启用；首批只实现 Lua。
add_subdirectory(languages/lua)

# Core 是 Godot 加载的 GDExtension，需要 godot-cpp。只构建语言插件和宿主测试时可关闭。
option(GB_BUILD_CORE "Build the Core GDExtension against godot-cpp (requires Python 3)" ON)
option(GB_BUILD_GODOT_INTEGRATION_TESTS "Add headless Godot integration tests (requires a Godot 4.8 executable)" OFF)
set(GB_GODOT_EXECUTABLE "" CACHE FILEPATH "Path to the Godot 4.8 executable used by the integration tests")

if(GB_BUILD_CORE)
    add_subdirectory(core)
endif()

enable_testing()
add_subdirectory(tests)

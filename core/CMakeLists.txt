# gb_core：Godot 加载的 Core GDExtension。
#
# Core 不链接任何语言运行时，只通过 sdk/c 的 C ABI 调用语言插件。
#
# 第三方依赖：godot-cpp v10（MIT），来源 https://github.com/godotengine/godot-cpp，
# 固定到下面的提交并按 Godot 4.8 的 API 生成绑定。源码位于 thirdparty/godot-cpp；
# 若该目录不存在，则用相同提交浅克隆到构建目录。

set(GB_GODOTCPP_COMMIT "7d69bf214ce5f4bd2a75ce9047f606bdd536e679")
set(GB_GODOT_API_VERSION "4.8")

set(GB_GODOTCPP_DIR "${CMAKE_SOURCE_DIR}/thirdparty/godot-cpp" CACHE PATH "godot-cpp source directory")

if(NOT EXISTS "${GB_GODOTCPP_DIR}/CMakeLists.txt")
    include(FetchContent)
    FetchContent_Declare(godot-cpp
        GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
        GIT_TAG ${GB_GODOTCPP_COMMIT}
        GIT_SHALLOW ON)
    FetchContent_Populate(godot-cpp)
    set(GB_GODOTCPP_DIR ${godot-cpp_SOURCE_DIR})
endif()

# 固定提交：检出内容与记录的提交不一致时拒绝配置，避免绑定与实测版本不一致。
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${GB_GODOTCPP_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${GB_GODOTCPP_DIR}" rev-parse HEAD
        OUTPUT_VARIABLE GB_GODOTCPP_HEAD
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE GB_GODOTCPP_GIT_RESULT)
    if(GB_GODOTCPP_GIT_RESULT EQUAL 0 AND NOT GB_GODOTCPP_HEAD STREQUAL GB_GODOTCPP_COMMIT)
        message(FATAL_ERROR "thirdparty/godot-cpp is at ${GB_GODOTCPP_HEAD}, expected ${GB_GODOTCPP_COMMIT}")
    endif()
endif()

# 绑定生成器需要 Python 3。Windows 应用商店的 python.exe 占位程序没有任何输出，
# 优先使用 uv 等安装在 ~/.local/bin 下的解释器。
if(NOT Python3_EXECUTABLE)
    file(GLOB _gb_python_candidates "$ENV{USERPROFILE}/.local/bin/python3*.exe")
    list(SORT _gb_python_candidates COMPARE NATURAL ORDER DESCENDING)
    if(_gb_python_candidates)
        list(GET _gb_python_candidates 0 _gb_python_candidate)
        execute_process(COMMAND "${_gb_python_candidate}" -c "import sys; sys.exit(0 if sys.version_info >= (3, 4) else 1)"
            RESULT_VARIABLE _gb_python_result OUTPUT_QUIET ERROR_QUIET)
        if(_gb_python_result EQUAL 0)
            set(Python3_EXECUTABLE "${_gb_python_candidate}" CACHE FILEPATH "Python 3 interpreter for binding generation")
        endif()
    endif()
endif()

set(GODOTCPP_API_VERSION "${GB_GODOT_API_VERSION}" CACHE STRING "Godot API version used to generate godot-cpp bindings")
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
set(GODOTCPP_CUSTOM_API_FILE "" CACHE FILEPATH "Override the Godot API JSON for both generators")
if(GODOTCPP_CUSTOM_API_FILE)
    set(_api "${GODOTCPP_CUSTOM_API_FILE}")
else()
    string(REPLACE "." "-" _suffix "${GODOTCPP_API_VERSION}")
    set(GODOTCPP_GDEXTENSION_DIR "gdextension" CACHE PATH "Godot API directory")
    get_filename_component(_dir "${GODOTCPP_GDEXTENSION_DIR}" ABSOLUTE BASE_DIR "${GB_GODOTCPP_DIR}")
    set(_api "${_dir}/extension_api-${_suffix}.json")
endif()
set(GB_API_FILE "${_api}" PARENT_SCOPE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_api}")
file(READ "${_api}" _json)
string(JSON _major GET "${_json}" header version_major)
string(JSON _minor GET "${_json}" header version_minor)
unset(_json)
if(NOT _major EQUAL 4 OR _minor LESS 8)
    message(FATAL_ERROR "GodotBridge requires Godot 4.8+ (4.x)")
endif()
set(GB_GODOT_API_VERSION "${_major}.${_minor}")
set(_gen "${CMAKE_CURRENT_BINARY_DIR}/bindings")
set(_script "${CMAKE_SOURCE_DIR}/tools/generate_engine_api.py")
add_custom_command(OUTPUT "${_gen}/engine_api.inc" "${_gen}/engine_api.json"
    COMMAND Python3::Interpreter "${_script}" "${_api}" "${_gen}"
    DEPENDS "${_script}" "${_api}" VERBATIM)
set(GODOTCPP_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory("${GB_GODOTCPP_DIR}" "${CMAKE_BINARY_DIR}/godot-cpp" EXCLUDE_FROM_ALL)

file(GLOB_RECURSE GB_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(gb_core SHARED ${GB_CORE_SOURCES} "${_gen}/engine_api.inc" "${_gen}/engine_api.json")
target_include_directories(gb_core PRIVATE "${_gen}")
target_link_libraries(gb_core PRIVATE godot-cpp gb_sdk_c)
target_include_directories(gb_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(MSVC)
    # 自己的代码保持 /W4；godot-cpp 的头文件按第三方处理，不报告其中的警告。
    target_compile_options(gb_core PRIVATE
        /W4 /utf-8 /external:W0
        "/external:I${GB_GODOTCPP_DIR}/include"
        "/external:I${GB_GODOTCPP_DIR}/gdextension"
        "/external:I${CMAKE_BINARY_DIR}/godot-cpp/gen/include")
else()
    target_compile_options(gb_core PRIVATE -Wall -Wextra)
endif()

set(GB_CORE_GODOT_VERSION "${GB_GODOT_API_VERSION}" CACHE STRING "compatibility_minimum written into godot_bridge.gdextension")
target_compile_definitions(gb_core PRIVATE
    GB_GODOTCPP_COMMIT="${GB_GODOTCPP_COMMIT}"
    GB_GODOT_API_VERSION="${GB_GODOT_API_VERSION}")

set_target_properties(gb_core PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME gb_core)

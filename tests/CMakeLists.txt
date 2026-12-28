add_executable(gb_test_lua_host unit/lua_host_main.cpp)
target_link_libraries(gb_test_lua_host PRIVATE gb_sdk_c)
target_compile_options(gb_test_lua_host PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8>)

add_dependencies(gb_test_lua_host gb_lang_lua)

add_test(NAME lua_adapter_basic
    COMMAND gb_test_lua_host
        $<TARGET_FILE:gb_lang_lua>
        ${CMAKE_SOURCE_DIR}/tests/fixtures/lua
        ${CMAKE_SOURCE_DIR}/examples/lua/scripts)

if(GB_BUILD_GODOT_INTEGRATION_TESTS)
    if(NOT GB_BUILD_CORE OR NOT EXISTS "${GB_GODOT_EXECUTABLE}")
        message(FATAL_ERROR "Godot integration tests require GB_BUILD_CORE and a valid GB_GODOT_EXECUTABLE")
    endif()
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_test(NAME engine_api_generation
        COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/unit/engine_api.py" "${GB_API_FILE}")
    add_test(NAME lua_godot_integration
        COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/run.py
            "${GB_GODOT_EXECUTABLE}" $<TARGET_FILE:gb_core> $<TARGET_FILE:gb_lang_lua> --api "${GB_API_FILE}")
endif()

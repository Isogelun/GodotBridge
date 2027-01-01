# gb_lang_lua：Lua 语言插件的原生适配器。
#
# 第三方依赖：Lua 5.4.8，来源 https://www.lua.org/ftp/lua-5.4.8.tar.gz，
# MIT 许可，源码位于 thirdparty/lua，未作修改。

set(GB_LUA_DIR ${CMAKE_SOURCE_DIR}/thirdparty/lua/src)
set(GB_LUA_SOURCES
    lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldblib.c ldebug.c ldo.c
    ldump.c lfunc.c lgc.c linit.c liolib.c llex.c lmathlib.c lmem.c loadlib.c
    lobject.c lopcodes.c loslib.c lparser.c lstate.c lstring.c lstrlib.c ltable.c
    ltablib.c ltm.c lundump.c lutf8lib.c lvm.c lzio.c)
list(TRANSFORM GB_LUA_SOURCES PREPEND ${GB_LUA_DIR}/)

add_library(gb_lua STATIC ${GB_LUA_SOURCES})
target_compile_definitions(gb_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
target_include_directories(gb_lua PUBLIC ${GB_LUA_DIR})

# 把运行时 Lua 脚本转成字节数组，随动态库一起分发。file(READ) 不会自动登记依赖。
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS runtime/gb_runtime.lua)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/runtime/gb_runtime.lua GB_RUNTIME_HEX HEX)
string(REGEX REPLACE "(..)" "0x\\1," GB_RUNTIME_BYTES "${GB_RUNTIME_HEX}")
string(REGEX REPLACE ",$" "" GB_RUNTIME_BYTES "${GB_RUNTIME_BYTES}")
set(GB_RUNTIME_BYTES_FILE ${CMAKE_CURRENT_BINARY_DIR}/gb_runtime_bytes.c)
configure_file(native/runtime_bytes.c.in ${GB_RUNTIME_BYTES_FILE} @ONLY)

add_library(gb_lang_lua SHARED
    native/debugger.cpp
    native/plugin.cpp
    native/source_scan.cpp
    native/value.cpp
    ${GB_RUNTIME_BYTES_FILE})
target_link_libraries(gb_lang_lua PRIVATE gb_lua gb_sdk_c)
target_compile_options(gb_lang_lua PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8>)

set_target_properties(gb_lang_lua PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME gb_lang_lua)

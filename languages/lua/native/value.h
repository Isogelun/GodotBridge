#pragma once

#include <godotbridge/godotbridge.h>

struct lua_State;

namespace gb::lua {

/* 把 ABI 值压入 Lua 栈。Godot 对象尚无跨语言传递规则，返回 GB_ERROR_CAPABILITY_MISSING。 */
GB_Status push_value(lua_State *L, const GB_Value &value);

/* 读取栈上指定位置的值。脚本返回 nil 视为 GB_TYPE_VOID。 */
GB_Status read_value(lua_State *L, int index, GB_Value &out);

}

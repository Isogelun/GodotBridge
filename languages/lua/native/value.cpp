#include "value.h"

#include <cmath>
#include <lua.hpp>
#include <lauxlib.h>

namespace gb::lua {

GB_Status push_value(lua_State *L, const GB_Value &value)
{
    switch (value.type) {
    case GB_TYPE_NIL:
        lua_pushnil(L);
        return GB_OK;
    case GB_TYPE_BOOL:
        lua_pushboolean(L, value.data.bool_value ? 1 : 0);
        return GB_OK;
    case GB_TYPE_INT:
        lua_pushinteger(L, static_cast<lua_Integer>(value.data.int_value));
        return GB_OK;
    case GB_TYPE_FLOAT:
        lua_pushnumber(L, static_cast<lua_Number>(value.data.float_value));
        return GB_OK;
    case GB_TYPE_STRING:
        if (value.data.string.data == nullptr && value.data.string.len != 0) {
            return GB_ERROR_INVALID_ARGUMENT;
        }
        lua_pushlstring(L, value.data.string.data, static_cast<size_t>(value.data.string.len));
        return GB_OK;
    case GB_TYPE_OBJECT:
        return GB_ERROR_CAPABILITY_MISSING;
    case GB_TYPE_VOID:
    default:
        return GB_ERROR_TYPE_MISMATCH;
    }
}

GB_Status read_value(lua_State *L, int index, GB_Value &out)
{
    const int type = lua_type(L, index);
    out = GB_Value{};
    switch (type) {
    case LUA_TNIL:
    case LUA_TNONE:
        out.type = GB_TYPE_VOID;
        return GB_OK;
    case LUA_TBOOLEAN:
        out.type = GB_TYPE_BOOL;
        out.data.bool_value = lua_toboolean(L, index) ? 1 : 0;
        return GB_OK;
    case LUA_TNUMBER:
        if (lua_isinteger(L, index)) {
            out.type = GB_TYPE_INT;
            out.data.int_value = static_cast<int64_t>(lua_tointeger(L, index));
        } else {
            out.type = GB_TYPE_FLOAT;
            out.data.float_value = static_cast<double>(lua_tonumber(L, index));
        }
        return GB_OK;
    case LUA_TSTRING: {
        size_t len = 0;
        const char *data = lua_tolstring(L, index, &len);
        out.type = GB_TYPE_STRING;
        out.data.string = GB_Str{data, static_cast<uint64_t>(len)};
        return GB_OK;
    }
    default:
        return GB_ERROR_TYPE_MISMATCH;
    }
}

}

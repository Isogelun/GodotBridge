#pragma once

struct lua_State;

namespace gb::lua {
void install_debugger(lua_State *state);
}

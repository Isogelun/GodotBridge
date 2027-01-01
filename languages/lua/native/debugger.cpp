#include "debugger.h"

#include <lua.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>

namespace gb::lua {
namespace {

// Store settings in the VM registry, away from user globals and other VMs.
char breakpoints_key;
char stepping_key;

void show_locals(lua_State *state, lua_Debug *frame)
{
    for (int i = 1; const char *name = lua_getlocal(state, frame, i); ++i) {
        if (*name != '(') {
            // Don't invoke user __tostring metamethods while paused.
            const char *value = lua_tostring(state, -1);
            if (lua_isboolean(state, -1)) value = lua_toboolean(state, -1) ? "true" : "false";
            std::fprintf(stderr, "%s = %.256s\n", name, value ? value : luaL_typename(state, -1));
        }
        lua_pop(state, 1);
    }
}

void on_line(lua_State *state, lua_Debug *frame)
{
    if (!lua_getinfo(state, "S", frame) || std::strncmp(frame->source, "@res://", 7) != 0) return;
    lua_rawgetp(state, LUA_REGISTRYINDEX, &stepping_key);
    const bool step = lua_toboolean(state, -1);
    lua_pop(state, 1);
    if (!step) {
        lua_rawgetp(state, LUA_REGISTRYINDEX, &breakpoints_key);
        lua_pushfstring(state, "%s:%d", frame->source + 1, frame->currentline);
        lua_rawget(state, -2);
        const bool stop = lua_toboolean(state, -1);
        lua_pop(state, 2);
        if (!stop) return;
    }

    std::fprintf(stderr, "[Lua] %s:%d\n", frame->source + 1, frame->currentline);
    for (;;) {
        std::fputs("lua (locals, stack, step, continue, detach)> ", stderr);
        std::fflush(stderr);
        char buffer[80];
        const char *input = std::fgets(buffer, sizeof(buffer), stdin);
        const std::string_view command = input ? std::string_view(input, std::strcspn(input, "\r\n")) : "detach";
        if (command == "detach") {
            lua_sethook(state, nullptr, 0, 0);
            return;
        }
        if (command == "step" || command == "continue") {
            lua_pushboolean(state, command == "step");
            lua_rawsetp(state, LUA_REGISTRYINDEX, &stepping_key);
            return;
        }
        if (command == "locals") show_locals(state, frame);
        if (command == "stack") {
            luaL_traceback(state, state, nullptr, 0);
            std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
            lua_pop(state, 1);
        }
    }
}
} // namespace

void install_debugger(lua_State *state)
{
#ifdef _MSC_VER
    char *spec = nullptr;
    if (_dupenv_s(&spec, nullptr, "GB_LUA_BREAKPOINTS") != 0) return;
    const std::unique_ptr<char, decltype(&std::free)> storage(spec, std::free);
#else
    const char *spec = std::getenv("GB_LUA_BREAKPOINTS");
#endif
    if (!spec || !*spec) return;
    lua_newtable(state);
    std::string_view paths(spec);
    while (!paths.empty()) {
        const auto end = paths.find(';');
        const auto entry = paths.substr(0, end);
        lua_pushlstring(state, entry.data(), entry.size());
        lua_pushboolean(state, true);
        lua_rawset(state, -3);
        if (end == std::string_view::npos) break;
        paths.remove_prefix(end + 1);
    }
    lua_rawsetp(state, LUA_REGISTRYINDEX, &breakpoints_key);
    lua_sethook(state, on_line, LUA_MASKLINE, 0);
}
} // namespace gb::lua

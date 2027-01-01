-- GodotBridge Lua 运行时辅助。
-- 脚本通过宿主访问由 API JSON 生成的成员。
--
-- 类表保存方法，_gbExports 保存 export 声明的默认值，_gbBase 指向直接父类。
-- 每个实例是一张始终为空的表，属性值保存在其元表持有的 _gbStorage 中，
-- 因此所有写入都会经过 __newindex，并按 export 默认值的种类检查。

local runtime = {}
local engine, variant = ...
local GET, SET, CALL, GLOBAL, NEW, INDEX, ASSIGN, OP = 0, 1, 2, 3, 4, 5, 6, 7
local STRINGIFY, UTILITY, CALLBACK = 9, 10, 12
local function invoke(...)
    local _, value = engine(...)
    return value
end

local class_proxy
local class_names = setmetatable({}, { __mode = "k" })
local function member(target, receiver, name)
    if type(name) ~= "string" then return invoke(INDEX, target, "", name) end
    local kind, value = engine(GET, target, name)
    if kind == "enum" then return class_proxy(target .. "." .. name) end
    if kind == "method" then
        return function(...)
            -- Value methods use dot calls so v.dot(v) keeps its argument.
            if type(target) ~= "userdata" and rawequal(receiver, (...)) then
                return invoke(CALL, target, name, select(2, ...))
            end
            return invoke(CALL, target, name, ...)
        end
    end
    return value
end

variant.__metatable = "Godot Variant"
variant.__index = function(v, key) return member(v, v, key) end
variant.__newindex = function(v, key, value)
    if type(key) == "string" then
        engine(SET, v, key, value)
    else
        engine(ASSIGN, v, "", key, value)
    end
end
variant.__tostring = function(v) return invoke(STRINGIFY, v, "") end
variant.__len = function(v) return invoke(CALL, v, "size") end
variant.__unm = function(v) return invoke(OP, nil, "unm", v) end
variant.__bnot = function(v) return invoke(OP, nil, "bnot", v) end
for k, op in pairs({add="+", sub="-", mul="*", div="/", mod="%", pow="^",
        eq="==", lt="<", le="<=", band="&", bor="|", bxor="~", shl="<<", shr=">>"}) do
    variant["__" .. k] = function(a,b) return invoke(OP, nil, op, a, b) end
end

class_proxy = function(key)
    local function create(...) return invoke(NEW, key, "", ...) end
    local proxy = {}
    class_names[proxy] = key
    return setmetatable(proxy, {
        __call = function(_, ...) return create(...) end,
        __index = function(proxy, name)
            if name == "new" then return create end
            return member(key, proxy, name)
        end,
        __newindex = function(_, name, v) engine(SET, key, name, v) end,
    })
end

local function resolve(key)
    local kind, value = engine(GLOBAL, nil, key)
    if kind == "class" then return class_proxy(key) end
    if kind == "utility" then return function(...) return invoke(UTILITY, nil, key, ...) end end
    return value
end

local constants = { PI = math.pi, TAU = 2 * math.pi, INF = math.huge, NAN = 0/0 }
-- Cookies are unique across the VM, including detached and recycled instances.
-- Only the instance owns its callbacks. The reverse index must not keep it alive.
local callback_owners = setmetatable({}, { __mode = "v" })
local next_callback = 0
function runtime.release_callback(id)
    local callbacks = callback_owners[id]
    if not callbacks then return end
    local entry = callbacks[id]
    entry.refs = entry.refs - 1
    if entry.refs == 0 then
        callbacks[entry.fn], callbacks[entry.name], callbacks[id] = nil, nil, nil
        callback_owners[id] = nil
    end
end

local function callable(self, fn)
    local mt = getmetatable(self)
    assert(mt and mt.instance and type(fn) == "function", "expected a script instance and function")
    local callbacks = mt.callbacks
    local entry = callbacks[fn]
    if not entry then
        next_callback = next_callback + 1
        entry = { id = next_callback, name = "@callback_" .. next_callback, fn = fn, refs = 0 }
        callbacks[fn], callbacks[entry.id] = entry, entry
        callbacks[entry.name] = function(_, ...) return fn(...) end
        callback_owners[entry.id] = callbacks
    end
    -- Reserve before allocating userdata: GC can finalize another wrapper for fn.
    entry.refs = entry.refs + 1
    local ok, value = pcall(invoke, CALLBACK, mt.instance, entry.name, entry.id)
    if not ok then
        runtime.release_callback(entry.id)
        error(value, 2)
    end
    -- Older 0.5 hosts keep the original per-instance lifetime.
    return value or invoke(NEW, "Callable", "", self, entry.name)
end
runtime.callable = callable

function runtime.global(env, key)
    if _G[key] ~= nil or type(key) ~= "string" then return _G[key] end
    if constants[key] then return constants[key] end
    local value
    if key == "Godot" then
        value = setmetatable({
            callable = callable,
            load = function(path, ...) return invoke(CALL, "ResourceLoader", "load", path, ...) end,
            get = function(v, k) return invoke(INDEX, v, "", k) end,
            set = function(v, k, x) engine(ASSIGN, v, "", k, x) end,
            op = function(op, ...) return invoke(OP, nil, op, ...) end
        }, {__index = function(_, name) return constants[name] or resolve(name) end})
    else
        value = resolve(key)
    end
    rawset(env, key, value)
    return value
end

-- One cache per VM. Only project text modules can be loaded, including from a PCK.
local modules, loading = {}, {}
local function require_project(name)
    assert(type(name) == "string" and name ~= "", "expected a Lua module name")
    local path
    if name:sub(1, 6) == "res://" then
        path = name:sub(7)
    else
        path = name:gsub("%.", "/") .. ".lua"
    end
    if path:sub(-4) ~= ".lua" or path:find("[:\\%z]") or path:find("//", 1, true)
        or path:sub(1,1) == "/" or path:find("..", 1, true) or ("/"..path):find("/./", 1, true) then
        error("invalid Lua module path: " .. name, 2)
    end
    path = "res://" .. path
    if modules[path] ~= nil then return modules[path] end
    if loading[path] then error("circular require: " .. path, 2) end
    loading[path] = true
    local ok, result = pcall(function()
        local file = invoke(CALL, "FileAccess", "open", path, 1)
        if not file then error("cannot open " .. path) end
        local source = file.get_as_text()
        file.close()
        local chunk = assert(load(source, "@" .. path, "t", runtime.environment()))
        return chunk()
    end)
    loading[path] = nil
    if not ok then error("require " .. path .. ": " .. tostring(result), 2) end
    if result == nil then result = true end
    modules[path] = result
    return result
end

local SIGNAL, RESOURCE = {}, {}
function runtime.environment()
    return setmetatable({
        class = runtime.class, export = runtime.export, require = require_project,
        signal = function(...) return SIGNAL end,
    }, { __index = runtime.global })
end

local EXPORT_MARKER = "__gb_export"
local FIELD_BASE = "_gbBase"
local FIELD_EXPORTS = "_gbExports"
local FIELD_STORAGE = "_gbStorage"

local function find_export(cls, name)
    while cls do
        local exports = rawget(cls, FIELD_EXPORTS)
        if exports and exports[name] ~= nil then
            return true, exports[name]
        end
        cls = rawget(cls, FIELD_BASE)
    end
    return false, nil
end

local function find_member(cls, name)
    while cls do
        local value = rawget(cls, name)
        if value ~= nil then
            return value
        end
        cls = rawget(cls, FIELD_BASE)
    end
    return nil
end

local function class_index(cls, name)
    local found, default = find_export(cls, name)
    if found then
        return default
    end
    return find_member(cls, name)
end

local function class_newindex(cls, name, value)
    if type(value) == "table" and rawget(value, EXPORT_MARKER) then
        rawget(cls, FIELD_EXPORTS)[name] = value.default
    else
        rawset(cls, name, value)
    end
end

local function instance_index(self, name)
    local metatable = getmetatable(self)
    local value = rawget(metatable[FIELD_STORAGE], name)
    if value ~= nil then
        return value
    end
    local declared = class_index(metatable._gbClass, name)
    if rawequal(declared, RESOURCE) then return nil end
    if rawequal(declared, SIGNAL) then return invoke(NEW, "Signal", "", self, invoke(NEW, "StringName", "", name)) end
    if declared ~= nil then return declared end
    return member(metatable.instance, self, name)
end

-- 返回值能否写入默认值为 default 的导出属性，以及默认值种类的名称。整数属性只接受整数。
local function check_default(default, value)
    if rawequal(default, RESOURCE) then
        return value == nil or (type(value) == "userdata" and value.is_class("Resource")), "a Resource or nil"
    end
    if type(default) == "userdata" then
        local function kind(v) return invoke(UTILITY, nil, "typeof", v) end
        return type(value) == "userdata" and kind(value) == kind(default), "the declared Godot type"
    end
    if type(default) == "number" then
        if math.type(default) == "integer" then
            return math.type(value) == "integer", "an integer"
        end
        return type(value) == "number", "a number"
    end
    return type(default) == type(value), "a " .. type(default)
end

local function instance_newindex(self, name, value)
    local metatable = getmetatable(self)
    local found, default = find_export(metatable._gbClass, name)
    if found then
        local accepted, kind = check_default(default, value)
        if not accepted then
            error(string.format("property '%s' expects %s", name, kind), 2)
        end
    elseif type(name) == "string" and find_member(metatable._gbClass, name) == nil then
        local kind = engine(GET, metatable.instance, name)
        if kind == "value" then
            engine(SET, metatable.instance, name, value)
            return
        end
    end
    rawset(metatable[FIELD_STORAGE], name, value)
end

function runtime.class(name, base)
    if type(name) ~= "string" then
        error("class: name must be a string", 2)
    end
    if type(base) == "string" then base = nil end -- Native base is checked by Core.
    if base ~= nil and type(base) ~= "table" then
        error("class: base must be a class or nil", 2)
    end
    local cls = { [FIELD_EXPORTS] = {} }
    if base ~= nil then
        cls[FIELD_BASE] = base
    end
    setmetatable(cls, { __index = class_index, __newindex = class_newindex })
    return cls
end

function runtime.export(default)
    if class_names[default] == "Resource" then default = RESOURCE end
    return { [EXPORT_MARKER] = true, default = default }
end

function runtime.new_instance(cls, instance)
    local metatable = {
        instance = instance,
        __index = instance_index,
        __newindex = instance_newindex,
        _gbClass = cls,
        callbacks = {},
        [FIELD_STORAGE] = {},
    }
    local current = cls
    while current do
        for name, default in pairs(rawget(current, FIELD_EXPORTS)) do
            if type(default) == "userdata" and rawequal(default, class_index(cls, name)) then
                local kind = invoke(UTILITY, nil, "typeof", default)
                if kind == resolve("TYPE_ARRAY") or kind == resolve("TYPE_DICTIONARY") then
                    metatable[FIELD_STORAGE][name] = default.duplicate(true)
                end
            end
        end
        current = rawget(current, FIELD_BASE)
    end
    return setmetatable({}, metatable)
end

-- 返回 found, default。default 在 found 为 false 时为 nil。
function runtime.find_export(cls, name)
    return find_export(cls, name)
end

-- 只把函数当作方法，导出属性不会被当作方法返回。
function runtime.find_method(self, name)
    local mt = getmetatable(self)
    local value = mt.callbacks[name] or find_member(mt._gbClass, name)
    if type(value) == "function" then
        return value
    end
    return nil
end

-- 供原生适配器写入属性，与脚本写入经过同一套检查。
function runtime.set_value(self, name, value)
    instance_newindex(self, name, value)
end

return runtime

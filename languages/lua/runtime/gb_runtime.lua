-- GodotBridge Lua 运行时辅助。
-- 提供给脚本的入口只有 class 和 export；其余函数供原生适配器通过注册表调用。
--
-- 类表保存方法，_gbExports 保存 export 声明的默认值，_gbBase 指向直接父类。
-- 每个实例是一张始终为空的表，属性值保存在其元表持有的 _gbStorage 中，
-- 因此所有写入都会经过 __newindex，并按 export 默认值的种类检查。

local runtime = {}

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
    if type(value) == "table" and value[EXPORT_MARKER] then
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
    return class_index(metatable._gbClass, name)
end

-- 返回值能否写入默认值为 default 的导出属性，以及默认值种类的名称。整数属性只接受整数。
local function check_default(default, value)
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
    end
    rawset(metatable[FIELD_STORAGE], name, value)
end

function runtime.class(name, base)
    if type(name) ~= "string" then
        error("class: name must be a string", 2)
    end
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
    return { [EXPORT_MARKER] = true, default = default }
end

function runtime.new_instance(cls)
    local metatable = {
        __index = instance_index,
        __newindex = instance_newindex,
        _gbClass = cls,
        [FIELD_STORAGE] = {},
    }
    return setmetatable({}, metatable)
end

-- 返回 found, default。default 在 found 为 false 时为 nil。
function runtime.find_export(cls, name)
    return find_export(cls, name)
end

-- 只把函数当作方法，导出属性不会被当作方法返回。
function runtime.find_method(cls, name)
    local value = find_member(cls, name)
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

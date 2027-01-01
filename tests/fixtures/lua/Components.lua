local Components = class("Components", "Node2D")
Components.hits = export(0)
Components.items = export(Array())
Components.config = export(Dictionary())
Components.asset = export(Resource)
Components.damaged = signal("damage", "target")

function Components:hit()
    self.hits = self.hits + 1
end

function Components:watch(timer, flags)
    local callback = Callable(self, StringName("hit"))
    assert(timer.timeout.connect(callback, flags) == 0)
    return callback
end

function Components:unwatch(timer)
    timer.timeout.disconnect(Callable(self, StringName("hit")))
end

function Components:watch_alias(timer)
    local cb = Callable(self:get_node("."), StringName("hit"))
    assert(cb == Callable(self, "hit"))
    assert(timer.timeout.connect(cb, Object.CONNECT_DEFERRED) == 0)
    return cb
end

function Components:target_callback(target)
    return Callable.create(target, "hit")
end

local observed = setmetatable({}, { __mode = "v" })
function Components:closure(timer, flags)
    local fn = function() self.hits = self.hits + 1 end
    observed[1] = fn
    local cb = Godot.callable(self, fn)
    assert(timer.timeout.connect(fn, flags) == 0)
    assert(timer.timeout.is_connected(cb))
    return cb
end

function Components:closure_alive()
    collectgarbage("collect")
    collectgarbage("collect")
    return observed[1] ~= nil
end

function Components:watch_bound(timer)
    local fn = function(amount) self.hits = self.hits + amount end
    observed[1] = fn
    assert(timer.timeout.connect(Godot.callable(self, fn).bind(3)) == 0)
end

function Components:churn(timer, count)
    local weak = setmetatable({}, { __mode = "v" })
    for i = 1, count do
        local fn = function() self.hits = self.hits + i end
        weak[i] = fn
        assert(timer.timeout.connect(fn) == 0)
        timer.timeout.disconnect(fn)
    end
    collectgarbage("collect")
    collectgarbage("collect")
    assert(next(weak) == nil, "disconnected closures still retained")
    return collectgarbage("count")
end

function Components:watch_function(timer)
    local fn = function() self.hits = self.hits + 10 end
    assert(timer.timeout.connect(fn) == 0 and timer.timeout.is_connected(fn))
    timer.timeout.disconnect(fn)
    assert(timer.connect(StringName("timeout"), Godot.callable(self, fn)) == 0)
end

function Components:probe()
    self.items.append(3)
    self.config.wave = 2
    local waves = require("scripts.waves")
    assert(waves == require("res://scripts/waves.lua") and waves.spawn == Vector2(42, 23))
    for i = 1, 2 do
        local ok, err = pcall(require, "scripts.cycle")
        assert(not ok and err:find("circular require", 1, true))
    end
    assert(not pcall(require, "res://../invalid.lua"))
    assert(not pcall(require, "scripts.missing"))
    assert(Godot.TAU == TAU and TAU == 2 * math.pi and load("return 7")() == 7)
    assert(Godot.load("res://Main.tscn").is_class("PackedScene"))
    self.damaged.emit(3, self)
    self:add_user_signal("wave_started")
    local received = false
    self.wave_started.connect(function() received = true end)
    self.wave_started.emit()
    assert(received)
    self:remove_user_signal("wave_started")
    return true
end

return Components

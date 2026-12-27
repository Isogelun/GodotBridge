-- 生命周期与调用参数示例：统计 ready 和 process 的调用次数。
-- export 的默认值决定属性类型：整数属性只接受整数，0.0 声明浮点属性。

local Counter = class("Counter")

Counter.ready_count = export(0)
Counter.frame_count = export(0)
Counter.clock = export(0.0)
Counter.label = export("")

function Counter:_ready()
    self.ready_count = self.ready_count + 1
end

function Counter:_process(delta)
    self.frame_count = self.frame_count + 1
    self.clock = self.clock + delta
end

-- damage 必须是整数；传入字符串或小数时属性保持原值。
function Counter:receive_hit(damage)
    self.ready_count = self.ready_count + damage
    return self.ready_count
end

function Counter:set_label(text)
    self.label = text
    return self.label
end

function Counter:advance(dt)
    self.clock = self.clock + dt
    return self.clock
end

-- 用于验证脚本异常的诊断信息：错误应包含源路径、方法名和行号。
function Counter:fail()
    error("intentional failure in Counter:fail", 0)
end

function Counter:describe()
    return "ready=" .. self.ready_count .. " frames=" .. self.frame_count .. " label=" .. self.label
end

return Counter

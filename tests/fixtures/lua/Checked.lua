local Checked = class("Checked")
Checked.value = export(0)

-- Lua 和 Godot 原生整数都是 int64。此方法单独声明并检查 int32 输入范围。
function Checked:set_value(value)
    if math.type(value) ~= "integer" then
        error("expected integer")
    end
    if value < -2147483648 or value > 2147483647 then
        error("outside int32 range")
    end
    self.value = value
    return self.value
end

function Checked:fail()
    error("intentional failure")
end

return Checked

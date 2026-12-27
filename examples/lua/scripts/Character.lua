-- 单语言基础示例：只用一个整数属性 health 和普通方法 receive_hit。
-- 对应 docs/adapter-guide.md 第 1 节要求的最小验证脚本。

local Character = class("Character")

Character.health = export(100)
Character.title = export("unnamed")

function Character:receive_hit(damage)
    self:take_damage(damage)
end

function Character:take_damage(damage)
    self.health = self.health - damage
end

function Character:describe()
    return self.title .. ":" .. self.health
end

return Character

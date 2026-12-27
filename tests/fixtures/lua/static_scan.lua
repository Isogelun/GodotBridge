-- 静态扫描器测试：注释、字符串和嵌套块中的伪声明不应被识别。
-- Scanned.health = export(999)
local Inner = class("Inner")
Inner.health = export(7)

local Scanned = class("Scanned")
Scanned.health = export(100)
Scanned.title = export(1000)
Scanned.title = export("a\nb")
Scanned.ratio = export(2.5)
Scanned.enabled = export(true)
Scanned.computed = export(some_call())
Scanned.negative = export(-3)
Scanned.negfloat = export(-1.5)
Scanned.escaped = export("q\"uote\x21\u{4e2d}\0z")

function Scanned:receive_hit(damage, amount) end

local function helper() end
function Scanned:safe()
    return "safe"
end

if true then
    Scanned.hidden = export(1)
end

local text = "Scanned.fake = export(1)"
local long = [[
Scanned.fake2 = export(2)
]]
Scanned.negfloat = export(-1.5)
--[==[ Scanned.fake3 = export(3) ]==]

return Scanned

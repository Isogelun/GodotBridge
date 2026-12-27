-- 方法在执行中主动报错，位于第 4 行。
local Boomer = class("Boomer")
function Boomer:explode()
    error("boom")
end

function Boomer:safe()
    return "safe"
end

return Boomer

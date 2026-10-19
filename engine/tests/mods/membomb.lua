-- must be STOPPED by the 32 MB cap
local t = {}
vb.on_tick(function() for i = 1, 1e6 do t[#t + 1] = string.rep("x", 1000) .. i end end)

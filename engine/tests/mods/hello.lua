-- the smallest mod: a line on screen, a log line, a timer and a command
local x, y, z = vb.player.pos()
print("hello from a mod at", math.floor(x), math.floor(z), "hour", vb.hour())
vb.say("hello from a lua mod")
vb.after(1, function() print("one second later") end)
vb.on_command("hi", function(arg) return "hi " .. arg end)
local frames = 0
vb.on_tick(function(dt) frames = frames + 1; if frames == 30 then print("30 ticks") end end)

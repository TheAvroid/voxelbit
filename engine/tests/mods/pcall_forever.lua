-- must be STOPPED even though it catches the clock's error
vb.on_tick(function() while true do pcall(function() while true do end end) end end)

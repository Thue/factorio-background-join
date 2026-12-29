-- Shows how the game runs, and changes its event handlers and commands all the time, as some mods do: a player must get those of the tick of the map.
local function work() storage.n = (storage.n or 0) + 1 end
local function register() script.on_event(defines.events.on_tick, storage.on and work or nil) end
script.on_init(function() storage.on = false; register() end)
script.on_load(register)
script.on_nth_tick(7, function() storage.on = not storage.on; register() end)
script.on_nth_tick(5, function(e) log("TICK " .. e.tick .. " n=" .. (storage.n or 0)) end)
script.on_event(defines.events.on_player_joined_game, function(e) log("JOINED " .. game.get_player(e.player_index).name .. " at " .. e.tick) end)

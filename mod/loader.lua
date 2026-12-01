-- Compiled after the original gamelogic.lua (tools/build_mod.sh). Loads the mod
-- itself from its own file, data/scripts_common/mario_mod.lua, so the launcher
-- can update the mod without touching the game's scripts.
local ok, err = _G.pcall(loadLuaFile, commonScriptPath .. "/mario_mod.lua", "")
g_marioLoader = ok and "ok" or ("failed: " .. _G.tostring(err))

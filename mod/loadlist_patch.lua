-- Compiled after the original data/images/base/loadlist.lua (tools/build_mod.sh):
-- loads every player character's sprite sheets (made by tools/render/make_sheet.py:
-- <ID>_SHEET_1 = moves, <ID>_SHEET_2 = propeller suit) and the player-setup
-- sheet AB Mario.exe writes (CONFIG_SHEET: sprite names encode players/characters)
-- with the in-game sprites, so they exist whenever a level is loaded.
-- (Plain loop: this environment has no bare ipairs.)
local list = assetLoadList and assetLoadList.base and assetLoadList.base.INGAME
if list then
  local ids = { "MARIO", "LUIGI", "YTOAD", "BTOAD" }
  for i = 1, 4 do
    list[#list + 1] = { ids[i] .. "_SHEET_1.dat", 0 }
    list[#list + 1] = { ids[i] .. "_SHEET_2.dat", 0 }
  end
  list[#list + 1] = { "CONFIG_SHEET.dat", 0 }
end

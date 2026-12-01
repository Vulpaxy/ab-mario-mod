-- Compiled after the original data/images/base/loadlist.lua (tools/build_mod.sh):
-- loads the four players' character sprite sheets and the player-setup sheet
-- AB Mario.exe writes (CONFIG_SHEET: sprite names encode players/characters)
-- with the in-game sprites, so they exist whenever a level is loaded.
-- SLOT<n>_SHEET_1/2.dat are copies of the chosen characters' <ID>_SHEET_1/2.dat
-- (made by tools/render/make_sheet.py; they name the character's own .png), which
-- the launcher writes before each start, so only four characters' textures load
-- however many characters there are.
-- (Plain loop: this environment has no bare ipairs.)
local list = assetLoadList and assetLoadList.base and assetLoadList.base.INGAME
if list then
  for i = 1, 4 do
    list[#list + 1] = { "SLOT" .. i .. "_SHEET_1.dat", 0 }
    list[#list + 1] = { "SLOT" .. i .. "_SHEET_2.dat", 0 }
  end
  list[#list + 1] = { "CONFIG_SHEET.dat", 0 }
end

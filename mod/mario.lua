-- Platformer Mario for Angry Birds levels.
-- Built into data/scripts_common/mario_mod.lua, which mod/loader.lua (compiled
-- after the original gamelogic.lua) loads; see tools/build_mod.sh.
--
-- Actions: move, run (keep running at full speed to build up a sprint), jump
--          (hold for higher), spin jump on the ground / twirl in mid-air
--          (brief stall, then float), ground pound (down in the air), wall
--          jump (jump while touching a wall). Bindings for keyboard and
--          controllers are set in AB Mario.exe's controls menu (see KEYS).
-- Keys to avoid: C is the game's level-complete cheat, S toggles audio,
-- Shift+X / Shift+Z / Shift+C are debug combos.
-- Stomp pigs by landing on them. Log: <game>\data\mario_log.lua (string keys only).
--
-- Engine rules learned in the block test:
--  * the standard library is only reachable through _G;
--  * saveLuaFile(name, globalName, false) writes only string-keyed fields;
--  * this Box2D ignores setVelocity on a sleeping body, so wake it with an impulse;
--  * following an object needs the camera setup the bird-launch code does.

local G = _G
local pcall, pairs, type, tostring, math = G.pcall, G.pairs, G.type, G.tostring, G.math
if not pcall then pcall = function(f, ...) return true, f(...) end end

---------------------------------------------------------------- tuning
-- Horizontal values are NSMBW's own player speed table (main.dol 0x2EAF00 on the
-- USA Rev 2 disc; layout from the NSMBW decomp's sSpeedData), converted:
-- NSMBW is 16 units/tile at 60 fps, here a tile (red bird = mushroom) is 2.25
-- units, so 1 unit/frame = 8.4375 u/s and 1 unit/frame^2 = 506.25 u/s^2.
local T = {
  walkSpeed   = 12.66, -- NSMBW low speed 1.5
  runSpeed    = 18.98, -- NSMBW medium speed 2.25
  slowAccel   = 35.4,  -- NSMBW 0.07: accel while below walk speed
  groundAccel = 17.7,  -- NSMBW 0.035: accel above walk speed
  airAccel    = 17.7,
  groundDecel = 25.3,  -- NSMBW no-input 0.05
  skidDecel   = 75.9,  -- NSMBW turn 0.15
  jumpSpeed   = 18.4,  -- initial upward speed (gravity is ~20); x1.22 for the 1.5x Mario
  runJumpBonus= 2,     -- extra jump speed at full run
  jumpCut     = 5,     -- releasing jump caps upward speed to this
  coyoteTime  = 0.10,  -- may still jump this long after leaving ground
  jumpBuffer  = 0.12,  -- a press this long before landing still jumps
  stompBounce = 12,
  stompBounceHeld = 19.5,
  maxFall     = 30,
  killY       = 60,    -- below this (y grows downward) Mario respawns
  -- sprint (P-meter): hold run at full run speed on the ground to charge it
  sprintSpeed = 25.31, -- NSMBW high (full dash) speed 3.0
  sprintCharge= 0.5,   -- seconds at run speed before the dash kicks in
  -- spin jump
  spinJumpFrac= 0.85,  -- spin jump height relative to a normal jump
  spinFall    = 7,     -- max fall speed while spinning (floaty)
  spinTime    = 0.35,  -- how long a mid-air twirl floats after its stall
  airSpinLift = 1,     -- slight upward drift during the twirl stall
  twirlStall  = 0.4,   -- mid-air twirl: hold almost still this long (steer freely), then float
  twirlTurn   = 0.22,  -- seconds for the twirl's single turn (TWIRL frames)
  twirlCooldown = 1.5, -- seconds between mid-air twirls (any number per jump)
  -- propeller suit (NSMBW): launch, slow drift, drill
  propRiseSpeed = 26,  -- upward speed while rising
  propRiseTime  = 0.45,-- seconds of rising (~6 tiles)
  propFall      = 5,   -- max fall speed while drifting under the propeller
  propAirAccel  = 26,  -- steering while drifting
  propSpinHover = 0.25,-- a spin while drifting holds height this long
  propSpinCD    = 0.3,
  propDrillSpeed= 34,
  -- triple jump (NSMBW): jump again right after landing while moving
  chainWindow = 0.15,  -- seconds after landing that the next jump chains
  chainSpeed  = 0.6,   -- need at least this fraction of walk speed to chain
  chainBoost  = { 1.0, 1.12, 1.28 },   -- jump speed multiplier for jumps 1/2/3
  flipTime    = 0.6,   -- seconds for the third jump's somersault (JUMP3 frames)
  -- carrying birds like NSMBW shells: press run next to one, release run to throw
  carryReach  = 2.6,   -- pick-up distance from the point in front of Mario's chest
  throwSpeed  = 28,    -- horizontal throw speed (Mario's own speed is added)
  throwUp     = 4,     -- slight upward toss
  throwPose   = 0.25,  -- seconds the throw frame shows
  spinTurns   = 4,     -- visual rotations per second while spinning
  -- wall jump
  wallSlide   = 6,     -- max fall speed while pressing into a wall
  wallJumpX   = 18.98, -- NSMBW wall kick speedF 2.25 (decomp initializeState_WallJump)
  wallJumpY   = 17,
  wallLock    = 0.18,  -- seconds of locked steering after a wall jump
  wallStick   = 0.15,  -- wall contact counts this long after the last touch
  -- ground pound
  poundHang   = 0.25,  -- freeze + flip before dropping
  poundSpeed  = 38,
  poundRadius = 6,     -- units around the landing point that get hit (1.5x Mario)
  poundDamage = 60,    -- strength removed from blocks underneath
  -- pigs: game strengths are small 4, medium 10, helmet 15, large 20,
  -- grandpa 30, king 100 - a stomp kills a normal pig, a pound does twice that
  stompDamage = 10,
  -- players vs players (NSMBW): bounce off heads, pound/drill knocks down, carry
  playerSquish = 0.35, -- s squashed after being jumped on
  playerStun   = 0.9,  -- s knocked down by a ground pound / drill
  stunPush     = 14,   -- downward speed given when knocked down
  knockSide    = 9,    -- sideways speed away from the pounder when knocked down
  throwGrace   = 0.8,  -- s after a throw / wriggling free: those two don't bounce on each other
  playerThrowX = 28,   -- throwing a player: same speeds as throwing a bird
  playerThrowUp = 4,
  birdKnockSide = 13,  -- sideways speed when a thrown bird knocks a player over
  poundPigDamage = 20, -- ground pound / propeller drill
  poundPush   = 9,     -- outward/upward speed given to things in range
  poundShake  = 0,     -- camera shake; 0 = none (user preference; Eagle uses 100)
}

local PLAYER_NAME = "MARIO_PLAYER"   -- object names: MARIO_PLAYER1..4
local BASE_DEF = "WoodBlock5"
-- Each character's sprites are installed side by side (<ID>_SHEET_1/2; the game
-- loads the four players' through SLOT1..4, see loadlist_patch.lua);
-- names: <ID>_<STATE>_<R|L>_<n>. Players use their own character's prefix (S.char).
local FRAMES = type(MARIO_FRAMES) == "table" and MARIO_FRAMES or {}   -- from mario_frames.lua
local CHAR_IDS = { "MARIO", "LUIGI", "YMARIO", "PLUIGI", "RTOAD", "OTOAD", "YTOAD", "GTOAD", "BTOAD", "PTOAD",
                   "WARIO", "WALUIGI", "RWARIO", "GWALUIGI", "PEACH", "DAISY", "ROSALINA", "TOADETTE" }   -- from WARIO on: optional mods (README)
-- recoloured characters (tools/render/make_recolors.py) use their original's
-- voice; Wario and Waluigi's mod has none: plain sound effects (plain_*.wav)
local VOICE = { YMARIO = "mario", PLUIGI = "luigi",
                RTOAD = "btoad", OTOAD = "btoad", GTOAD = "btoad", PTOAD = "btoad",
                WARIO = "plain", WALUIGI = "plain", RWARIO = "plain", GWALUIGI = "plain",
                -- Peach, Daisy, Rosalina: their mods' own voices (peach_*.wav ...)
                TOADETTE = "ytoad",   -- her mod keeps Yellow Toad's voice
              }

-- One fixed set of internal game keys per player. AB Mario.exe (tools/mario_pad)
-- maps each player's own keyboard/controller bindings onto their set and keeps
-- remapped physical keys away from the game. Must match kGameVk in mario_pad.cpp.
local function keyset(l, r, run, jump, spin, pound, prop)
  return { left = { l }, right = { r }, run = { run }, jump = { jump }, spin = { spin },
           pound = { pound }, prop = { prop } }
end
local KEYSETS = {
  keyset("LEFT", "RIGHT", "SHIFT", "SPACE", "E", "DOWN", "V"),
  keyset("J", "L", "U", "I", "O", "K", "M"),
  keyset("F", "H", "R", "T", "Y", "G", "N"),
  keyset("1", "3", "4", "5", "6", "2", "7"),
}
local KEYS = KEYSETS[1]            -- the active player's keys (swapped per player)
local S                            -- the active player's state (see "state" below)

---------------------------------------------------------------- sounds
-- WAVs made by tools/sound/make_sounds.py from the user's NSMBW sound archive,
-- in <game>/data/audio/sfx; registered the way the game registers its own.
local SOUND_CLIPS = { "player_jump", "player_jump2", "player_jump3", "player_pound",
                      "player_walljump", "player_skid", "player_land", "player_spinjump",
                      "player_twirl", "player_stomp1", "player_stomp2", "player_stomp3",
                      "player_stomp4", "player_stomp5", "player_stomp6", "player_stomp7",
                      "player_throw", "player_prop", "player_propspin",
                      "player_drill", "player_drilland", "player_throwplayer",
                      "player_knocked", "player_stompplayer" }
local soundsReady = false

-- every character's clips are installed as <id>_<clip>.wav (mario_jump2.wav...)
local function setupSounds()
  if soundsReady or not createAudio then return end
  soundsReady = true
  local sets = {}
  for i = 1, #CHAR_IDS do
    if not VOICE[CHAR_IDS[i]] then sets[#sets + 1] = CHAR_IDS[i]:lower() end
  end
  sets[#sets + 1] = "plain"
  for i = 1, #sets do
    local id = sets[i]
    for _, c in pairs(SOUND_CLIPS) do
      local clip = c:gsub("^player_", id .. "_")
      pcall(createAudio, { fileName = "/sfx/" .. clip, extension = "wav", clipName = clip })
    end
  end
end

-- "player_jump2" -> the active player's character's clip, e.g. "luigi_jump2"
local function sfx(name)
  local char = S and S.char or "MARIO"
  local id = VOICE[char] or char:lower()
  if playAudio then pcall(playAudio, (name:gsub("^player_", id .. "_")), 1, false) end
end

---------------------------------------------------------------- logging
g_marioLog = {}
G.g_marioLog = g_marioLog
local logCount, logDirty, stepsSinceSave = 0, true, 0

local function log(msg)
  if logCount < 400 then
    logCount = logCount + 1
    g_marioLog[("l%03d"):format(logCount)] = msg
    logDirty = true
  end
end

local function flushLog()
  stepsSinceSave = stepsSinceSave + 1
  if logDirty and stepsSinceSave >= 30 and saveLuaFile then
    stepsSinceSave, logDirty = 0, false
    pcall(saveLuaFile, "mario_log.lua", "g_marioLog", false)
  end
end

local logged = {}
local function logOnce(key, msg)
  if not logged[key] then logged[key] = true; log(msg) end
end

local function num(v) return type(v) == "number" and v or 0 end

local function anyHeld(t, names)
  if type(t) ~= "table" then return false end
  for i = 1, #names do if t[names[i]] then return true end end
  return false
end

---------------------------------------------------------------- state
-- S is the active player's state; P holds every player's. The movement code
-- below works on S; stepAll() swaps S/KEYS for each player in turn.
local P = {}
local NP = 1                  -- number of players (from the launcher's config sheet)
local CHARS = { "MARIO" }     -- character per player
local lastLevel
local gatherAll = false        -- set when player 1 falls off: everyone respawns at the slingshot

local function newState(i)
  return {
    idx = i, name = PLAYER_NAME .. i, char = CHARS[i] or "MARIO",
    key = nil, spawnCooldown = (i - 1) * 0.15, cameraReady = false,
    groundTimer = 0,          -- >0 while recently touching ground
    still = 0,                -- consecutive steps with ~zero vertical speed
    buffer = 0,               -- jump buffer timer
    jumping = false,          -- rising from a jump (for the jump cut)
    lastVy = 0,
    pendingBounce = nil,      -- set by a stomp, applied in the next step
    snapshot = 0,
    pmeter = 0,               -- seconds spent at full run speed
    sprinting = false,
    spinTimer = 0,            -- >0 while floating from a spin
    airSpinUsed = false,
    angle = 0,                -- visual rotation (spin / pound flip)
    pound = nil,              -- nil | "hang" | "fall"
    poundTimer = 0,
    stallTimer = 0,           -- twirl stall
    twirlTimer = 0,           -- twirl turn animation
    spinJump = false,         -- spinTimer came from a ground spin jump (vs. a twirl)
    wallSide = 0,             -- -1 wall on the left, 1 on the right, 0 none
    wallTimer = 0,
    blocked = 0,              -- steps pushing toward a side without moving
    lockTimer = 0,            -- steering locked after a wall jump
    lockDir = 0,
    lastTargetVx = 0,
    face = 1,                 -- 1 right, -1 left
    animT = 0,                -- animation clock (frames advance with speed)
    poundLand = 0,            -- show the landing pose this long
    lastSprite = nil,
  }
end
P[1] = newState(1)
S = P[1]

-- The launcher passes the setup as sprite names in CONFIG_SHEET (the game can
-- tell whether a sprite exists): CFG_PLAYERS_<n>, CFG_P<i>_<ID>.
local function spriteExists(name)
  if not (G.res and G.res.getSpriteBounds) then return false end
  local ok, w = pcall(G.res.getSpriteBounds, "", name)
  return ok and type(w) == "number" and w > 0
end

local function readConfig()
  NP, CHARS = 1, { "MARIO" }
  for n = 4, 1, -1 do
    if spriteExists("CFG_PLAYERS_" .. n) then NP = n; break end
  end
  for i = 1, NP do
    CHARS[i] = CHARS[i] or CHAR_IDS[i]
    for c = 1, #CHAR_IDS do
      if spriteExists("CFG_P" .. i .. "_" .. CHAR_IDS[c]) then CHARS[i] = CHAR_IDS[c] end
    end
  end
  local desc = {}
  for i = 1, NP do desc[i] = "P" .. i .. "=" .. CHARS[i] end
  log("players: " .. NP .. " (" .. G.table.concat(desc, " ") .. ")")
end

---------------------------------------------------------------- definition
-- the standing physics box, and the player's current one: half as tall while
-- "low" (crouching or ground pounding - NSMBW shrinks the hitbox the same way)
local function stdBox()
  return type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
end

function bodyBox()
  local b = stdBox()
  if S and S.low then return { w = b.w, h = b.h / 2 } end
  return b
end

-- One definition per character ("PLAYERDEF_<ID>"): its base and damage sprites
-- are that character's own idle frame. (A shared definition made the game's
-- collision/damage code flash Mario frames on Luigi and the Toads.) "_LOW" is
-- the same with a half-height box.
local function ensureDefinition(low)
  local defs = type(blockTable) == "table" and blockTable.blocks
  if type(defs) ~= "table" then return BASE_DEF end
  local name = "PLAYERDEF_" .. (S.char or "MARIO") .. (low and "_LOW" or "")
  if defs[name] then return name end
  local base = defs[BASE_DEF]
  if type(base) ~= "table" then return BASE_DEF end
  local first = (S.char or "MARIO") .. "_IDLE_R_0"
  local d = {}
  for k, v in pairs(base) do d[k] = v end
  d.friction, d.restitution = 0, 0
  d.strength = 1e9
  d.onCollision = nil
  -- the character's sprite sheet (<ID>_SHEET_1, loaded via the loadlist patch) and
  -- a fixed physics box in units, so the box doesn't change with the frame shown
  local box = type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
  d.sprite, d.width, d.height = first, box.w, low and box.h / 2 or box.h
  if type(base.damageSprites) == "table" then         -- damage levels show this character
    d.damageSprites = {}
    for k, v in pairs(base.damageSprites) do
      local c = {}
      if type(v) == "table" then for kk, vv in pairs(v) do c[kk] = vv end end
      c.sprite = first
      d.damageSprites[k] = c
    end
  end
  defs[name] = d
  log("added " .. name .. " (copy of " .. BASE_DEF .. ")")
  return name
end

---------------------------------------------------------------- camera
-- Mario's own camera. The game's doItAllCamera blends a slingshot view and a
-- castle view and keeps panning back to the slingshot bird, which fights a
-- follow target near the slingshot. This one writes the same outputs the game's
-- camera does (screen = world-space view centre, worldScale = zoom, then
-- setWorldScale + repositionScreen, which applies the level's limits).
local CAM_VIEW_MARIOS = 9      -- level height on screen, in Mario heights
local CAM_LOOKAHEAD = 0.12     -- fraction of the view width ahead of Mario
local CAM_LOOK_RATE = 1.0      -- how fast the look-ahead side changes (full swap ~2 s)
local CAM_EASE = 6             -- per second

local function marioCamera(dt)
  local saved = S
  S = P[1] or S                                          -- the camera follows player 1
  local ok, err = pcall(function()
    marioCameraP1(dt)
  end)
  S = saved
  if not ok then logOnce("camerr" .. tostring(err), "camera error: " .. tostring(err)) end
end

function marioCameraP1(dt)
  local w = objects and objects.world
  local o = S.key and w and w[S.key]
  if type(o) ~= "table" or type(screen) ~= "table" or not physicsToWorldTransform then
    logOnce("camskip1", ("camera skipped: mario=%s screen=%s p2w=%s"):format(type(o), type(screen), type(physicsToWorldTransform)))
    return
  end
  if type(dt) ~= "number" or dt <= 0 or dt > 0.1 then dt = 1 / 60 end
  -- physics runs at 30 Hz, the camera at 60: predict Mario between steps from
  -- the velocity set last step, so the camera doesn't stair-step
  S.sinceStep = math.min((S.sinceStep or 0) + dt, 1 / 20)
  local px = num(o.x) + (S.camVx or 0) * S.sinceStep
  local py = num(o.y) + (S.camVy or 0) * S.sinceStep
  local ok, wx, wy = pcall(physicsToWorldTransform, px, py)
  if not ok or type(wx) ~= "number" then
    logOnce("camskip2", "camera skipped: physicsToWorldTransform -> " .. tostring(ok) .. " " .. tostring(wx))
    return
  end
  S.camLog = (S.camLog or 0) + 1
  if S.camLog == 1 or S.camLog == 300 then                 -- two samples per level
    log(("cam: mario(%.1f,%.1f) -> world(%.0f,%.0f) screen(%.0f,%.0f) scale %.2f dt %.3f fn=%s"):format(
      num(o.x), num(o.y), wx, num(wy), num(screen.x), num(screen.y), num(worldScale), dt,
      tostring(cameraFunction == marioCamera)))
  end
  local box = type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
  local marioPx = box.h * (type(physicsToWorld) == "number" and physicsToWorld or 20)
  local sh = type(screenHeight) == "number" and screenHeight or 768
  local sw = type(screenWidth) == "number" and screenWidth or 1024
  local scale = sh / (marioPx * CAM_VIEW_MARIOS)
  if type(minWorldScale) == "number" and scale < minWorldScale then scale = minWorldScale end
  -- look ahead only in the direction he's actually moving (not just facing),
  -- and slide over gradually so turning around doesn't swing the camera
  local vx = S.camVx or 0
  if vx > 3 then S.lookTarget = 1 elseif vx < -3 then S.lookTarget = -1 end
  S.look = S.look or 0
  local lt = S.lookTarget or 0
  S.look = S.look + math.max(-CAM_LOOK_RATE * dt, math.min(CAM_LOOK_RATE * dt, lt - S.look))
  local tx = wx + S.look * CAM_LOOKAHEAD * sw / scale
  local ty = wy - 0.1 * sh / scale
  local k = math.min(1, dt * CAM_EASE)
  if not S.camInit then screen.x, screen.y, S.camInit = tx, ty, true end
  screen.x = screen.x + (tx - screen.x) * k
  screen.y = screen.y + (ty - screen.y) * k
  worldScale = (type(worldScale) == "number" and worldScale or scale)
  worldScale = worldScale + (scale - worldScale) * k
  if type(animationScreen) == "table" then animationScreen.x, animationScreen.y = screen.x, screen.y end
  animationWorldScale, animationWorldScale2 = worldScale, worldScale
  if setWorldScale then pcall(setWorldScale, worldScale) end
  if repositionScreen then pcall(repositionScreen) end
  -- the view only moves when screen.left/top are recomputed and passed to the
  -- engine's setTopLeft; the game's defaultCamera(dt) does exactly that
  if defaultCamera then pcall(defaultCamera, dt) end
  logOnce("camera", ("Mario camera on (zoom %.2f)"):format(scale))
end

-- Game events often reassign cameraFunction (doItAllCamera, level-start pan,
-- pan back to the slingshot bird). Wrap those globals so that while Mario is in
-- the level they run Mario's camera instead; otherwise the original runs.
local function marioActive()
  local w = objects and objects.world
  local p1 = P[1]
  return p1 ~= nil and p1.key ~= nil and type(w) == "table" and w[p1.key] ~= nil
end

-- game globals live in the scripts' environment (what getfenv(1) returns; the
-- game itself looks functions up this way), not in _G
local ENV = (G.getfenv and G.getfenv(1)) or G
for _, name in pairs({ "doItAllCamera", "levelStartCamera", "panToBirdCamera" }) do
  local orig = ENV[name]
  if type(orig) == "function" then
    ENV[name] = function(...)
      if marioActive() then return marioCamera(...) end
      return orig(...)
    end
  end
end

local function takeCamera(o)
  cameraTargetObject = nil                               -- nothing for the game camera to chase
  cameraFunction = marioCamera                           -- re-asserted every step
end

---------------------------------------------------------------- spawning
-- player 1's body while they're alive and in the level (nil otherwise)
local function leaderBody(w)
  local p1 = P[1]
  local o = p1 and p1.key and w[p1.key]
  if type(o) == "table" and num(o.y) <= T.killY then return o end
end

local spawnSolid              -- surfaceY, defined further down
local function spawnPoint(w)
  -- Players 2-4 come back next to player 1, in a row at their height: the
  -- first free spot of right, left, 2 right, 2 left... (not inside a wall or
  -- another player), so nobody lands on anyone's head.
  local box = type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
  local lead = (S.idx or 1) > 1 and leaderBody(w)
  if lead then
    local lx, ly, gap = num(lead.x), num(lead.y), box.w + 0.6
    local slots = { 1, -1, 2, -2, 3, -3 }
    local first = ((S.idx or 2) - 2) % #slots           -- P2 tries right first, P3 left, P4 2 right
    for k = 0, #slots - 1 do
      local x = lx + slots[(first + k) % #slots + 1] * gap
      local blocked = false
      if spawnSolid then
        for _, dx in pairs({ -box.w / 2 + 0.2, 0, box.w / 2 - 0.2 }) do
          if spawnSolid(w, x + dx, ly - box.h / 2 + 0.2, ly + box.h / 2 - 0.4) then blocked = true; break end
        end
      end
      if not blocked then return x, ly - 0.3 end
    end
    return lx, ly - box.h - 0.5                         -- no room beside them: just above
  end
  -- On top of the slingshot (physics units; the game puts birds at base.y - 2),
  -- so the player always starts somewhere sensible and can't be stuck off-level.
  local sb = slingShotBasePosition
  if type(sb) == "table" and type(sb.x) == "number" and (sb.x ~= 0 or num(sb.y) ~= 0) then
    local box = type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
    -- players side by side above the slingshot
    return sb.x + ((S.idx or 1) - 1) * (box.w + 0.6), num(sb.y) - 2 - box.h / 2 - 1
  end
  local minx
  for _, o in pairs(w) do
    if type(o) == "table" and type(o.x) == "number"
       and not (type(o.name) == "string" and o.name:find(PLAYER_NAME, 1, true))
       and (not minx or o.x < minx) then minx = o.x end
  end
  if minx then return minx - 5 + ((S.idx or 1) - 1) * 2.7, -15 end
end

local function spawn(w)
  local x, y = spawnPoint(w)
  if not x then return end
  local def = ensureDefinition()
  local ok, res = pcall(createObject, blockTable, def, S.name, x, y)
  if not (ok and res) and def ~= BASE_DEF then
    log("createObject " .. def .. " failed (" .. tostring(res) .. "), using " .. BASE_DEF)
    def = BASE_DEF
    ok, res = pcall(createObject, blockTable, def, S.name, x, y)
  end
  if not (ok and res) then
    log("createObject failed: " .. tostring(res))
    return
  end
  local key = type(res) == "string" and res or S.name
  log(("spawned %s as %s at (%.1f, %.1f) in %s"):format(def, key, x, y, tostring(levelName)))
  return key
end

---------------------------------------------------------------- collisions
-- Called (via the blockCollision wrapper) for every collision the engine reports.
-- Damage through the game's inflictDamage (dies via the normal deadBlocks path
-- when strength runs out). It only picks the damaged sprite, so show it too -
-- otherwise a hurt helmet pig looks untouched.
-- The engine runs the game's removeBlocks (which pops whatever is in
-- deadBlocks) only after physics damage, and armour (a helmet pig's defence)
-- soaks a stomp's contact - so a pig our hit took to 0 could sit there forever.
-- Run removeBlocks ourselves after the physics step (not inside the collision
-- callback, where removing bodies isn't safe).
local pendingDeaths = {}

local function hurt(o, amount)
  local before = num(o.strength)
  inflictDamage(o, amount)
  if num(o.strength) > 0 then
    if o.damageSprite and setSprite then pcall(setSprite, o.name, o.damageSprite) end
  elseif o.name then
    pendingDeaths[o.name] = o
  end
  if o.levelGoal then
    log(("hit %s: %g -> %g"):format(tostring(o.name), before, num(o.strength)))
    stepsSinceSave = 30                                 -- save the log on the next step
  end
end

local function flushDeaths()
  if G.next(pendingDeaths) == nil then return end
  local w = objects and objects.world
  local any = false
  for name, o in pairs(pendingDeaths) do
    if type(w) == "table" and w[name] and type(deadBlocks) == "table" then
      deadBlocks[name] = o
      any = true
    end
  end
  pendingDeaths = {}
  if any and removeBlocks then
    local ok, err = pcall(removeBlocks)
    if not ok then logOnce("rberr" .. tostring(err), "removeBlocks failed: " .. tostring(err)) end
  end
end

-- the level's ground and other fixed blocks (static collider, immovable /
-- staticGround material, no mass): never broken by the player's moves
function isTerrain(o, def)
  local ct = type(blockTable) == "table" and blockTable.collider_types
  if type(def) == "table" then
    if ct and ct.static ~= nil and def.collider == ct.static then return true end
    if def.materialName == "immovable" or def.materialName == "staticGround" then return true end
  end
  if o.materialName == "immovable" or o.materialName == "staticGround" then return true end
  return num(o.mass) <= 0
end

-- the player state whose body is this object, if any
local function playerOf(name)
  for i = 1, #P do
    if P[i].key and P[i].key == name then return P[i] end
  end
end

-- a sound in another player's voice (sfx uses the active player's character)
local function sfxAs(pv, name)
  local saved = S
  S = pv
  sfx(name)
  S = saved
end

-- knock a player over (ground pound, drill, thrown bird): down for a while,
-- shoved into the ground and sideways (dir), with their "ouch"
function knockDown(pv, dir, side)
  if pv.carriedBy or (pv.stun or 0) > 0 then return false end
  pv.stun, pv.pushDown, pv.knockDir, pv.knockSide = T.playerStun, true, dir, side
  sfxAs(pv, "player_knocked")
  return true
end

-- landing on another player (NSMBW): a normal landing squashes them and you
-- bounce off; a ground pound or propeller drill knocks them down
local function hitPlayer(pv, m, other)
  if S.carriedBy or pv.carriedBy or S.carry == pv.key or pv.carry == S.key then return end
  -- just thrown / just wriggled free: not a landing on the other one
  if (S.graceWith == pv.idx and (S.graceT or 0) > 0) or (pv.graceWith == S.idx and (pv.graceT or 0) > 0) then return end
  local box = bodyBox()
  local onTop = num(other.y) > num(m.y) + box.h / 2 - 0.4 and math.abs(num(other.x) - num(m.x)) < box.w * 0.95
  if not onTop or S.lastVy <= -2 or (S.stompCD or 0) > 0 then return end
  S.stompCD = 0.2
  S.pendingBounce = true
  if S.pound == "fall" or S.prop == "drill" then
    knockDown(pv, (num(other.x) >= num(m.x)) and 1 or -1)       -- away from the pounder
    S.pound, S.poundLand = nil, 0.15
    if S.prop == "drill" then S.prop = "float" end
    sfx("player_pound")
    log(S.name .. " pounded " .. pv.name)
  else
    pv.squish = T.playerSquish
    -- their "ouch"; characters without a voice: NSMBW's sound for jumping on a player
    sfxAs(pv, VOICE[pv.char] == "plain" and "player_stompplayer" or "player_knocked")
  end
end

-- Ropes snap when a player goes through them spin jumping (not the mid-air
-- twirl), ground pounding, rising on the propeller or drilling: rope segment
-- blocks (ExtraRope..., sprite *ROPE*) are destroyed, rope joints (type 5:
-- balloon strings and other tethers, no body of their own) are cut.
local ropeCache = {}
local function isRope(name)
  local r = ropeCache[name]
  if r == nil then
    local ok, def = pcall(getObjectDefinition, name)
    r = ok and type(def) == "table" and type(def.sprite) == "string" and def.sprite:find("ROPE", 1, true) ~= nil
    ropeCache[name] = r or false
  end
  return r
end

local function segDist(px, py, ax, ay, bx, by)
  local dx, dy = bx - ax, by - ay
  local l2 = dx * dx + dy * dy
  local t = l2 > 0 and math.max(0, math.min(1, ((px - ax) * dx + (py - ay) * dy) / l2)) or 0
  local qx, qy = ax + t * dx - px, ay + t * dy - py
  return math.sqrt(qx * qx + qy * qy)
end

local function breakRopes(w, m)
  if not ((S.spinTimer or 0) > 0 and S.spinJump or S.pound == "fall" or S.prop == "rise" or S.prop == "drill") then return end
  local box = bodyBox()
  local mx, my = num(m.x), num(m.y)
  local rx, ry = box.w / 2 + 0.4, box.h / 2 + 0.4
  for name, b in pairs(w) do
    if type(b) == "table" and name ~= S.key and not pendingDeaths[name]
       and math.abs(num(b.x) - mx) < rx + 1.5 and math.abs(num(b.y) - my) < ry + 1.5 and isRope(name) then
      hurt(b, 1e6)
      if num(b.strength) > 0 then b.strength = 0; pendingDeaths[name] = b end
      log(S.name .. " snapped rope " .. name)
    end
  end
  local joints = objects and objects.joints
  if type(joints) ~= "table" or not destroyJointDeferred then return end
  for jn, j in pairs(joints) do
    if type(j) == "table" and j.type == 5 and not j.marioCut then
      local a, b = w[j.end1], w[j.end2]
      if type(a) == "table" and type(b) == "table" then
        local ax, ay, bx, by = num(a.x) + num(j.x1), num(a.y) + num(j.y1), num(b.x) + num(j.x2), num(b.y) + num(j.y2)
        local d = math.min(segDist(mx, my, ax, ay, bx, by),
                           segDist(mx, my - box.h / 2, ax, ay, bx, by),
                           segDist(mx, my + box.h / 2, ax, ay, bx, by))
        if d < rx then
          j.marioCut = true
          pcall(destroyJointDeferred, j.name or jn)
          log(S.name .. " cut rope " .. tostring(j.name or jn))
        end
      end
    end
  end
end

-- The engine reports a contact only when it starts, so someone who came to rest
-- on a player's head (e.g. while the throw / break-free grace was running)
-- would just stand there. Check every step: feet on a player's head -> bounce.
local function standingOnPlayer(w, m, vy)
  if S.carriedBy or S.carry and S.carryP or vy < -1 then return end
  local box = bodyBox()
  local feet = num(m.y) + box.h / 2
  local std = stdBox()
  for i = 1, #P do
    local pv = P[i]
    local b = pv ~= S and pv.key and not pv.carriedBy and w[pv.key]
    if type(b) == "table" then
      local top = num(b.y) - (pv.low and std.h / 4 or std.h / 2)
      if math.abs(feet - top) < 0.6 and math.abs(num(b.x) - num(m.x)) < box.w * 0.9 then
        hitPlayer(pv, m, b)
        return
      end
    end
  end
end

local function onMarioCollision(other)
  local w = objects and objects.world
  local m = w and w[S.key]
  if type(m) ~= "table" or type(other) ~= "table" then return end
  local okd, odef = pcall(getObjectDefinition, other.name)
  if okd and type(odef) == "table" and isBirdDef(odef) then return end   -- birds don't count
  local pv = playerOf(other.name)
  if pv and pv ~= S then hitPlayer(pv, m, other); return end   -- players aren't walls/ground
  -- balloons that hold things up pop on any touch (side, head or standing on
  -- them): materials that float (negative forceY, like "balloon") and aren't
  -- bouncy - beach balls, trampolines, bouncy bubbles (rubber, restitution
  -- 0.95) stay. Plus the static balloons hanging in the air ("clouds" material).
  local def = okd and type(odef) == "table" and odef or {}
  local mat = def.materialName or other.materialName
  local mt = type(materials) == "table" and mat and materials[mat]
  local bounce = num(def.restitution ~= nil and def.restitution or (type(mt) == "table" and mt.restitution))
  local lifts = type(mt) == "table" and num(mt.forceY) < 0
  local staticBalloon = mat == "clouds" and tostring(other.definition or def.name or other.name or ""):find("Balloon", 1, true)
  if ((lifts and bounce < 0.5) or staticBalloon) and not other.levelGoal
     and inflictDamage and not pendingDeaths[other.name] then
    hurt(other, 1e6)
    if num(other.strength) > 0 then other.strength = 0; pendingDeaths[other.name] = other end
    log("popped " .. tostring(other.name))
    return
  end
  local dx, dy = num(other.x) - num(m.x), num(other.y) - num(m.y)
  local below = dy > 0.3                                -- y grows downward
  if below then S.groundTimer = T.coyoteTime end
  -- Anything touched that isn't underfoot can be a wall: tower planks, stone,
  -- pigs. (Centres can't be compared by angle: a tall plank's centre is often
  -- far above or below Mario.)
  if not below and math.abs(dx) > 0.2 then
    S.wallSide, S.wallTimer = (dx > 0) and 1 or -1, T.wallStick
  end
  -- head-bump: jumping up into something from below damages it (NSMBW bricks);
  -- once per jump so a single bump can't hit repeatedly
  local box = bodyBox()                  -- current body (half height while low)
  if dy < -box.h * 0.3 and math.abs(dx) < box.w / 2 + 1 and S.lastVy < -4
     and not S.bumped and inflictDamage and type(other.strength) == "number"
     and not isTerrain(other, okd and odef) then
    S.bumped = true
    hurt(other, other.levelGoal and T.stompDamage or T.poundDamage)
    S.pendingBonk = true
    log("head-bumped " .. tostring(other.name))
  end
  -- stomp: any landing on a pig (its centre below Mario's feet, so not one
  -- beside him), however gently - he always bounces off, never stands on it.
  -- A short cooldown keeps one landing from counting twice.
  local pr = (okd and type(odef) == "table" and type(odef.radius) == "number") and odef.radius or 1.5
  local onTop = num(other.y) > num(m.y) + box.h / 2 - 0.2 and math.abs(dx) < box.w / 2 + pr
  -- each pig is immune for a moment after a stomp: the bounce only starts on
  -- the next step, and a slow lift-off (slopes, a shifting pig) must not count
  -- as a second stomp
  S.pigCD = S.pigCD or {}
  if other.levelGoal and onTop and S.lastVy > -2 and (S.stompCD or 0) <= 0
     and (S.pigCD[other.name] or 0) <= 0 and inflictDamage then
    S.stompCD = 0.12
    S.pigCD[other.name] = 0.5
    -- dies through the normal path once its strength runs out (tougher pigs
    -- take more hits and show their bruised sprites meanwhile)
    local pounding = S.pound == "fall" or S.prop == "drill"
    if pounding then
      S.poundHits = S.poundHits or {}
      if not S.poundHits[other.name] then hurt(other, T.poundPigDamage) end
      S.poundHits[other.name] = true                    -- the landing shock won't hit it again
    else
      hurt(other, T.stompDamage)
    end
    S.pendingBounce = true
    -- NSMBW stomp sound climbs with each chained stomp (reset on landing)
    S.stompCombo = math.min((S.stompCombo or 0) + 1, 7)
    sfx("player_stomp" .. S.stompCombo)
    log("stomped " .. tostring(other.name))
  end
end

-- The engine takes physics damage off both objects before it reports a
-- collision. To it, a player is a heavy wooden block, so landing on a pig (or
-- walking on glass) did plank-sized damage on top of the stomp. Remember every
-- object's strength before each physics step and give back anything a player's
-- body took; stomps, head-bumps and pounds then deal their own damage.
local strengthSnap = {}

local function snapshotStrength()
  local w = objects and objects.world
  if type(w) ~= "table" then return end
  strengthSnap = {}
  for name, o in pairs(w) do
    if type(o) == "table" and type(o.strength) == "number" then strengthSnap[name] = o.strength end
  end
end

local origCollision = blockCollision
if type(origCollision) == "function" then
  blockCollision = function(a, b, ...)
    local saved = S
    for i = 1, #P do                                    -- route to whichever player was hit
      local p = P[i]
      if p.key and (a == p.key or b == p.key) then
        S = p
        local w = objects and objects.world
        local otherName = (a == p.key) and b or a
        local other = w and w[otherName]
        local before = strengthSnap[otherName]
        if type(other) == "table" and type(other.strength) == "number" and before and other.strength < before then
          other.strength = before                       -- undo the body's impact damage
          -- the engine already listed it as dead if that damage emptied it
          if before > 0 and type(deadBlocks) == "table" then deadBlocks[otherName] = nil end
        end
        local ok, err = pcall(onMarioCollision, other)
        if not ok then logOnce("cerr" .. tostring(err), "collision error: " .. tostring(err)) end
      end
    end
    S = saved
    return origCollision(a, b, ...)
  end
else
  log("blockCollision not found; stomps and collision ground checks disabled")
end

---------------------------------------------------------------- wall probe
-- Contacts alone miss walls made of loose blocks (Mario shoves them instead
-- of being stopped), so test points just beside his body against the real
-- shapes of level objects: boxes (rotated) and circles, sized like the game's
-- createObject does (definition width/height/radius, else sprite bounds).
local shapeCache, shapeLevel = {}, nil

function isBirdDef(def)
  local ct = type(blockTable) == "table" and blockTable.collider_types
  return def.group == "birds" or (ct ~= nil and ct.bird ~= nil and def.collider == ct.bird)
end

local function shapeOf(name, b)
  if shapeLevel ~= levelName then shapeCache, shapeLevel = {}, levelName end
  local s = shapeCache[name]
  if s ~= nil then return s end
  s = false
  -- other players aren't ground or walls for the probes (head bounces are the
  -- collision code's job; standing "on" a head glued thrown players there)
  if type(name) == "string" and name:find(PLAYER_NAME, 1, true) then
    shapeCache[name] = s
    return s
  end
  local ok, def = pcall(getObjectDefinition, name)
  if ok and type(def) == "table" and not isBirdDef(def) then   -- birds are never walls
    local scale = type(physicsScale) == "number" and physicsScale or 0.05
    local bw, bh
    if def.sprite and G.res and G.res.getSpriteBounds then
      local okb, w, h = pcall(G.res.getSpriteBounds, "", def.sprite)
      if okb and type(w) == "number" then bw, bh = w * scale, h * scale end
    end
    if def.type == "circle" then
      local r = def.radius or (bw and bw / 2)
      if r then s = { circle = true, r = r } end
    else
      local w, h = def.width or bw, def.height or bh
      if w and h then s = { w = w, h = h } end
    end
  end
  shapeCache[name] = s
  return s
end

-- Is the physics point (px, py) inside object b's shape?
function objectContains(name, b, px, py)
  if name == S.key or type(b) ~= "table" or type(b.x) ~= "number" then return false end
  local s = shapeOf(name, b)
  if not s then return false end
  local dx, dy = px - b.x, py - num(b.y)
  if s.circle then return dx * dx + dy * dy <= s.r * s.r end
  if math.abs(dx) >= s.w + s.h or math.abs(dy) >= s.w + s.h then return false end
  local a = num(b.angle)
  local c, sn = math.cos(a), math.sin(a)
  local lx, ly = dx * c + dy * sn, -dx * sn + dy * c
  return math.abs(lx) <= s.w / 2 and math.abs(ly) <= s.h / 2
end

local function solidAt(w, px, py)
  for name, b in pairs(w) do
    if objectContains(name, b, px, py) then return true end
  end
  return false
end

---------------------------------------------------------------- birds pass through
-- Mario gets his own collision category bit; every bird's mask drops that bit.
-- Box2D only lets two bodies touch if both masks allow it. (The game's own
-- masks are 16-bit, written as 65535 - bits.)
local MARIO_CATEGORY, BIRD_MASK = 0x8000, 0x7FFF
local birdsDone, birdsLevel, birdScan = {}, nil, 0

-- Birds keep their filter only until the engine rebuilds their body (switching
-- physics on to carry them, abilities, clones from Jay's split), so the mask is
-- re-applied to every bird each scan, and at once after those events (maskBird).
function maskBird(name)
  if name and setFilterMask then pcall(setFilterMask, name, BIRD_MASK) end
end

local function ignoreBirds(w)
  if birdsLevel ~= levelName then birdsDone, birdsLevel = {}, levelName end
  birdScan = birdScan - 1
  if birdScan > 0 then return end
  birdScan = 5                                           -- every 5 steps (~1/6 s)
  for name, b in pairs(w) do
    if type(b) == "table" and name ~= S.key then
      local isBird = birdsDone[name]                     -- cached: is this object a bird?
      if isBird == nil then
        local ok, def = pcall(getObjectDefinition, name)
        isBird = ok and type(def) == "table" and isBirdDef(def) or false
        birdsDone[name] = isBird
      end
      if isBird then
        maskBird(name)
        logOnce("birdmask", "birds set to pass through Mario (first: " .. tostring(name) .. ")")
      end
    end
  end
end

-- side: -1 left, 1 right. Three points along the body, above the feet.
---------------------------------------------------------------- slopes
-- A frictionless box catches its corner on ramps and slides down them when idle.
-- Measure the ground under and just ahead of Mario, then steer along it: climb
-- or hug slopes up to SLOPE_MAX (75 deg: well past NSMBW's 45, so the towers'
-- tilted planks and rubble are walkable), anything steeper is a wall.
local SLOPE_MAX = math.rad(75)

-- First solid y going down from y0 to y1 at x (nil if none). y grows downward.
local function surfaceY(w, x, y0, y1)
  local step, y = 0.25, y0
  while y <= y1 do
    if solidAt(w, x, y) then
      local lo, hi = y - step, y                       -- refine: lo empty, hi solid
      for _ = 1, 4 do
        local mid = (lo + hi) / 2
        if solidAt(w, x, mid) then hi = mid else lo = mid end
      end
      return hi
    end
    y = y + step
  end
end
spawnSolid = surfaceY

function followSlope(w, o, dir, nvx, nvy)
  local box = bodyBox()                  -- current body (half height while low)
  local feet = num(o.y) + box.h / 2
  local here = surfaceY(w, num(o.x), feet - 1.0, feet + 0.8)
  if not here then return nvx, nvy end
  if math.abs(nvx) < 0.5 and dir == 0 then             -- standing: don't slide down slopes
    return 0, 0
  end
  local s = nvx > 0 and 1 or -1
  local run = box.w / 2 + 0.4
  local ahead = surfaceY(w, num(o.x) + s * run, feet - 2.2, feet + 1.5)
  if not ahead then return nvx, nvy end
  local rise = here - ahead                            -- > 0: ground ahead is higher
  local angle = math.atan(math.abs(rise) / run)
  if angle > SLOPE_MAX then
    if rise > 0 then logOnce("steep", "slope too steep - treated as a wall") end
    return nvx, nvy                                    -- too steep: physics/walls handle it
  end
  local grade = math.abs(nvx) * math.abs(rise) / run
  if rise > 0.05 then
    logOnce("climb", ("climbing a %.0f deg slope"):format(math.deg(angle)))
    return nvx, math.min(nvy, -grade - 0.5)             -- go up the slope (a bit of lift clears corners)
  elseif rise < -0.05 then
    return nvx, math.max(nvy, grade)                    -- hug the slope going down
  end
  return nvx, nvy
end

local function wallBeside(w, o, side)
  local box = bodyBox()                  -- current body (half height while low)
  local px = num(o.x) + side * (box.w / 2 + 0.25)
  local y = num(o.y)
  return solidAt(w, px, y - box.h * 0.3) or solidAt(w, px, y) or solidAt(w, px, y + box.h * 0.25)
end

---------------------------------------------------------------- movement
local function approach(v, target, rate)
  if v < target then return math.min(v + rate, target) end
  return math.max(v - rate, target)
end

-- Ground pound landing: only what Mario lands ON is hit (NSMBW: a pound breaks
-- the block underneath, nothing beside it). Pigs underneath lose poundPigDamage
-- (unless the fall already hit them), blocks poundDamage; both break through
-- the game's normal deadBlocks path.
local function poundShock(o)
  local w = objects and objects.world
  if type(w) ~= "table" then return end
  local box = bodyBox()                  -- current body (half height while low)
  local fy = num(o.y) + box.h / 2 + 0.4                -- just under his feet
  local hit = 0
  for name, b in pairs(w) do
    if type(b) == "table" and name ~= S.key and num(b.mass) > 0 then
      local under = false
      for i = -1, 1 do
        if objectContains(name, b, num(o.x) + i * box.w / 3, fy) then under = true; break end
      end
      if under then
        local pv = playerOf(name)
        if pv and pv ~= S then                          -- landed on a player: knock them down
          if knockDown(pv, (num(b.x) >= num(o.x)) and 1 or -1) then   -- away from the pounder
            S.pendingBounce = true
            log(S.name .. " pounded " .. pv.name)
          end
        else
        local hits = S.poundHits or {}
        if inflictDamage and type(b.strength) == "number" and not (b.levelGoal and hits[name]) then
          hurt(b, b.levelGoal and T.poundPigDamage or T.poundDamage)
        end
        pcall(applyImpulse, name, 0, b.mass * T.poundPush * 0.5, num(b.x), num(b.y))   -- shove down
        hit = hit + 1
        end
      end
    end
  end
  S.poundHits = nil                                     -- next pound starts fresh
  if T.poundShake > 0 then cameraShake = T.poundShake end
  sfx("player_pound")
  log(("pound landed, hit %d objects"):format(hit))
end

---------------------------------------------------------------- carrying birds
-- NSMBW shell handling: press run next to a bird to pick it up, keep holding
-- run to carry it in front of Mario's chest, release run to throw it.
-- (Birds already ignore Mario's body, so holding one inside his reach is fine.)
---------------------------------------------------------------- thrown birds
-- A thrown bird works like a launched one: it keeps its own damage against
-- each material (its definition's damageFactors) and uses its ability the way a
-- tap would (the game's triggerSpecialty): right away for most birds, when it
-- hits something for Bomb (BOMB) and Bubbles (PUFFER), and after a second for
-- Matilda (GRENADE).
local abilityQueue = {}
local ABILITY_WAIT = { GRENADE = 1.0 }        -- seconds; default: next step
local ABILITY_ON_HIT = { BOMB = true, PUFFER = true }   -- Bomb, Bubbles: on impact
-- the Mighty Eagle (and the sardine that summons it) aren't throwable birds
local NO_ABILITY = { MIGHTY_EAGLE = true, SUMMON_MIGHTY_EAGLE = true }

local function queueAbility(w, name)
  local b = w[name]
  local okd, def = pcall(getObjectDefinition, name)
  if type(b) ~= "table" or not okd or type(def) ~= "table" then return end
  if def.damageFactors and not b.damageFactors then b.damageFactors = def.damageFactors end
  if def.materialName and not b.materialName then b.materialName = def.materialName end
  local spec = def.specialty or (def.onTriggerSpecialty and "CUSTOM")
  if not spec or NO_ABILITY[spec] or b.specialtyTriggered then return end   -- none, eagle, or already used
  abilityQueue[#abilityQueue + 1] = { name = name, spec = spec,
                                      t = ABILITY_WAIT[spec] or 0.05, onHit = ABILITY_ON_HIT[spec] }
  log("queued " .. tostring(spec) .. " for " .. name)
end

-- run the game's ability code on this bird without disturbing the slingshot
-- bird's state (triggerSpecialty retargets the camera/flyingBird for splits and
-- clears birdSpecialtyAvailable)
local function fireAbility(b, spec)
  if not triggerSpecialty then return end
  -- the game sets this only for the slingshot's flying bird; Hal's boomerang
  -- update adds to it every frame (nil there crashed the game)
  if type(b.angularVelocity) ~= "number" then b.angularVelocity = 0 end
  local fb, cam, ob, bs, bsa = flyingBird, cameraTargetObject, otherBirds, birdSpecialty, birdSpecialtyAvailable
  local ok, err = pcall(triggerSpecialty, b)
  flyingBird, cameraTargetObject, otherBirds, birdSpecialty, birdSpecialtyAvailable = fb, cam, ob, bs, bsa
  maskBird(b.name)
  birdScan = 0                                   -- mask new birds (Jay's split) on the next step
  log((ok and "ability " or "ability failed ") .. tostring(spec) .. " " .. tostring(b.name) .. (ok and "" or (": " .. tostring(err))))
end

local function stepAbilities(dt)
  local w = objects and objects.world
  if type(w) ~= "table" then abilityQueue = {}; return end
  local keep = {}
  for i = 1, #abilityQueue do
    local q = abilityQueue[i]
    local b = w[q.name]
    local held = false
    for k = 1, #P do held = held or P[k].carry == q.name end
    if type(b) == "table" and not held and not b.specialtyTriggered then
      q.t = q.t - dt
      if (q.onHit and b.hasCollided) or (not q.onHit and q.t <= 0) then
        fireAbility(b, q.spec)
      else
        keep[#keep + 1] = q
      end
    end
  end
  abilityQueue = keep
end

local function holdPoint(o)
  local box = bodyBox()                  -- current body (half height while low)
  return num(o.x) + S.face * (box.w / 2 + 0.9), num(o.y) - box.h * 0.1
end

-- The slingshot's bird belongs to the aiming/launch code: moving it while the
-- game still thinks it's loaded crashed the game. Release it the way a launch
-- does (no drag, slingshot empty, reload timer running), so the game slides the
-- next bird in as usual while a character carries this one.
local function inSlingshot(name)
  return name ~= nil and (name == currentBirdName
         or (type(selectedBird) == "table" and selectedBird.name == name))
end

local function takeFromSlingshot(name)
  if not inSlingshot(name) then return end
  if cancelBirdDrag then pcall(cancelBirdDrag) end
  selectedBird, birdSelected = nil, false
  birdReady, birdFired = false, true
  local delay = g_bird_reload_delay
  nextBirdTimer = (type(delay) == "number" and delay > 0) and delay or 1
  currentBirdName = nil
  log("took " .. name .. " from the slingshot")
end

local function findBird(w, o)
  local hx, hy = holdPoint(o)
  local best, bestD
  for name, b in pairs(w) do
    if name ~= S.key and type(b) == "table" and type(b.x) == "number" then
      local ok, def = pcall(getObjectDefinition, name)
      -- not one hopping over to the slingshot (its animation keeps moving it);
      -- the slingshot's own bird is fine: takeFromSlingshot releases it first
      if ok and type(def) == "table" and isBirdDef(def) and name ~= birdToSlingshotBirdName then
        local dx, dy = b.x - hx, num(b.y) - hy
        local d = dx * dx + dy * dy
        if d <= T.carryReach * T.carryReach and (not bestD or d < bestD) then best, bestD = name, d end
      end
    end
  end
  return best
end

-- a player you can pick up: next to you, on the ground or close, not busy
local function findPlayer(w, o)
  local box = stdBox()
  local best, bestD
  for i = 1, #P do
    local pv = P[i]
    local b = pv ~= S and pv.key and w[pv.key]
    if b and not pv.carriedBy and not pv.carry and (pv.carryingPlayer or false) == false then
      local dx, dy = num(b.x) - num(o.x), num(b.y) - num(o.y)
      if math.abs(dx) < box.w * 1.6 and math.abs(dy) < box.h * 0.7 then
        local d = dx * dx + dy * dy
        if not bestD or d < bestD then best, bestD = pv, d end
      end
    end
  end
  return best
end

local function unmaskPlayer(pv, delay) pv.unmaskT = delay or 0.3 end

function pickUpPlayer(w, o)
  if S.carriedBy or S.carry then return false end        -- held players can't grab anyone
  local pv = findPlayer(w, o)
  if not pv then return false end
  S.carry, S.carryP, pv.carriedBy = pv.key, pv, S.idx
  pv.pound, pv.prop, pv.crouching, pv.unmaskT = nil, nil, false, nil
  -- held overhead: no collisions with other players meanwhile
  if setFilterMask then pcall(setFilterMask, pv.key, 0xFFFF - MARIO_CATEGORY) end
  log(S.name .. " picked up " .. pv.name)
  return true
end

function carry(w, o, run, nvx, nvy, dt)
  local runPressed = run and not S.prevRun
  S.prevRun = run
  S.throwTimer = (S.throwTimer or 0) - dt
  if not S.carry and runPressed and not S.pound and not S.carriedBy then
    S.carry = findBird(w, o)
    if S.carry then
      takeFromSlingshot(S.carry)
      -- Object parameter 2 switches a bird's physics on: level load sets 0 for
      -- waiting birds (the game animates their hops), replaceBird sets 1 for the
      -- one loaded into the slingshot. Turn it on so the bird can be carried/thrown.
      if setObjectParameter then pcall(setObjectParameter, S.carry, 2, 1) end
      maskBird(S.carry)
      log("picked up " .. S.carry)
    end
  end
  if S.thrown and w[S.thrown] then                      -- confirm the throw really flies
    S.thrownT = S.thrownT - dt
    if S.thrownT <= 0 then
      local okv, tvx, tvy = pcall(getVelocity, S.thrown)
      log(("thrown %s after 0.2s: vel=(%.1f,%.1f)"):format(S.thrown, num(tvx), num(tvy)))
      S.thrown = nil
    end
  end
  if not S.carry then return end
  local b = w[S.carry]
  local pv = S.carryP
  if type(b) ~= "table" or (pv and (pv.carriedBy ~= S.idx or pv.key ~= S.carry)) then
    S.carry, S.carryP = nil, nil                        -- gone, or wriggled free
    return
  end
  if pv then                                            -- carrying a player
    if not run then                                     -- throw them
      pv.carriedBy, pv.tumble, pv.flipThrown = nil, 0.35, true   -- somersaults until landing
      pv.graceWith, pv.graceT = S.idx, T.throwGrace
      unmaskPlayer(pv, 0.35)
      local tvx, tvy = S.face * T.playerThrowX + nvx, -T.playerThrowUp
      local m = num(b.mass); if m <= 0 then m = 1 end
      pcall(setVelocity, S.carry, 0, 0)
      pcall(applyImpulse, S.carry, m * tvx, m * tvy, num(b.x), num(b.y))
      pcall(setVelocity, S.carry, tvx, tvy)             -- and make sure it's exactly that
      pv.groundTimer, pv.still = 0, 0
      log(S.name .. " threw " .. pv.name)
      S.carry, S.carryP, S.throwTimer = nil, nil, T.throwPose
      sfx("player_throwplayer")                         -- the throw voice (no shell kick)
      return
    end
    local box = stdBox()
    local hx, hy = num(o.x) + nvx * dt, num(o.y) - box.h * 0.98 + nvy * dt   -- overhead
    pcall(setPosition, S.carry, hx, hy)
    pcall(setVelocity, S.carry, nvx, nvy)
    pcall(setRotation, S.carry, 0)
    return
  end
  if not run then                                       -- throw
    local vx, vy = S.face * T.throwSpeed + nvx, -T.throwUp
    local m = num(b.mass); if m <= 0 then m = 1 end
    if setObjectParameter then pcall(setObjectParameter, S.carry, 2, 1) end   -- physics on
    -- same calls the slingshot launch uses: zero velocity, then an impulse
    pcall(setVelocity, S.carry, 0, 0)
    pcall(applyImpulse, S.carry, m * vx, m * vy, num(b.x), num(b.y))
    -- treat it like a launched bird (it deals damage and counts as used)
    b.shot, b.hasCollided = true, false
    maskBird(S.carry)
    queueAbility(w, S.carry)
    thrownBirds[#thrownBirds + 1] = { name = S.carry, by = S.idx, t = 0, hit = {} }
    S.thrown, S.thrownT = S.carry, 0.2
    log("threw " .. S.carry)
    S.carry, S.throwTimer = nil, T.throwPose
    sfx("player_throw")
    return
  end
  local hx, hy = holdPoint(o)
  hx, hy = hx + nvx * dt, hy + nvy * dt                 -- where Mario will be next step
  pcall(setPosition, S.carry, hx, hy)
  pcall(setVelocity, S.carry, nvx, nvy)
  pcall(setAngularVelocity, S.carry, 0)
  pcall(setRotation, S.carry, 0)
end

-- Pick the sprite for Mario's state (sheet from tools/render/make_sheet.py:
-- MARIO_<STATE>_<R|L>_<n>, counts in MARIO_FRAMES) and apply it with the
-- engine's setSprite whenever it changes.
local function showFrame(o, dt, grounded, onWall, dir, vx, nvx, nvy)
  if dir ~= 0 then S.face = dir end
  if S.lockTimer > 0 then S.face = S.lockDir end
  S.poundLand = S.poundLand - dt
  local speed = math.abs(nvx)
  local state, rate = "IDLE", 1.5                     -- rate: frames per second
  local face = S.face

  if S.flipThrown and ((grounded and (S.tumble or 0) <= 0) or S.pound or S.prop or S.stun > 0) then
    S.flipThrown = nil                                   -- landed (or doing something else)
    if S.forcePose == "JUMP3" then S.forcePose = nil end
  end
  if S.forcePose then
    state = S.forcePose                                  -- carried / squashed / knocked down / thrown
    if S.flipThrown and state == "JUMP3" then rate = 20 end   -- ~2.5 flips a second
    if S.carriedBy and S.forceRate then rate = S.forceRate end
  elseif S.propLift then
    state = "CARRY"                                      -- hanging on under the carried player's propeller
  elseif S.prop == "rise" then
    state, rate = "PROPRISE", 30                         -- fast spin going up
  elseif S.prop == "float" then
    state, rate = "PROPFLOAT", (S.propHover or 0) > 0 and 30 or 9
  elseif S.prop == "drill" then
    state, rate = "PROPDRILL", 36
  elseif S.pound == "hang" then
    state, rate = "POUNDHANG", (FRAMES.POUNDHANG or 1) / T.poundHang
  elseif S.pound == "fall" then
    state = "POUND"
  elseif S.poundLand > 0 then
    state = "POUNDLAND"
  elseif (S.twirlTimer or 0) > 0 then
    state = "TWIRL"                                      -- frame picked from progress below
  elseif S.spinTimer > 0 and S.spinJump then
    state, rate = "SPIN", T.spinTurns * (FRAMES.SPIN or 8)
  elseif (S.throwTimer or 0) > 0 then
    state = "THROW"
  elseif S.carry then
    if grounded and speed >= 0.4 then state, rate = "CARRYWALK", speed * 0.9
    else state = "CARRY" end
  elseif onWall and nvy > 0 then
    state, face = "WALL", -S.wallSide                  -- back to the wall
  elseif S.lockTimer > 0 then
    state = "WALLJUMP"
  elseif not grounded then
    if S.jumpKind == 3 then
      state = "JUMP3"                                    -- somersault, frame from progress below
    elseif S.jumpKind == 2 and nvy < 0 then
      state = "JUMP2"
    else
      state = nvy < 0 and "JUMP" or "FALL"
    end
  elseif S.crouching then
    state = "CROUCH"
  elseif dir ~= 0 and vx * dir < 0 and math.abs(vx) > 3 then
    state = "SKID"
  elseif speed < 0.4 then
    state = "IDLE"
  elseif S.sprinting then
    state, rate = "DASH", speed * 0.9
  elseif speed > T.walkSpeed + 0.5 then
    state, rate = "RUN", speed * 0.8
  else
    state, rate = "WALK", math.max(speed, 2) * 0.9
  end

  if state ~= S.lastState then
    if state == "SKID" then sfx("player_skid") end
    S.animT, S.lastState = 0, state
  end
  S.animT = S.animT + dt * rate
  local n = FRAMES[state] or 1
  local idx = math.floor(S.animT) % n
  if state == "POUNDHANG" then idx = math.min(math.floor(S.animT), n - 1) end
  if state == "TWIRL" then                               -- exactly one turn over twirlTurn
    idx = math.min(math.floor((1 - S.twirlTimer / T.twirlTurn) * n), n - 1)
  end
  if (S.twirlTimer or 0) > 0 then S.twirlTimer = S.twirlTimer - dt end
  if state == "JUMP3" and not S.flipThrown then          -- one flip, then hold the last frame
    S.flipT = (S.flipT or 0) + dt
    idx = math.min(math.floor(S.flipT / T.flipTime * n), n - 1)
  end
  local sprite = ("%s_%s_%s_%d"):format(S.char, state, face < 0 and "L" or "R", idx)
  -- The game's collision/damage code also changes an object's sprite (it sets
  -- damageSprite and redraws). Re-apply ours whenever it differs, not only when
  -- our frame changes, so nothing else can show for more than a step.
  local swapped = o.damageSprite ~= sprite
  o.damageSprite = sprite
  if sprite ~= S.lastSprite or swapped then
    -- the engine keeps its own copy of the sprite; setSprite (as Mighty Eagle
    -- uses) is what actually changes the picture
    if setSprite then pcall(setSprite, S.key, sprite) end
    S.lastSprite = sprite
    logOnce("sprite" .. state, "first " .. state .. " frame: " .. sprite)
  end
end

-- Swap the player's body for the low (half height) or standing one, keeping the
-- feet where they are and the speed. Standing up needs room above: if something
-- is in the way he stays low (ducking under it). Returns the body and whether
-- he's low now.
local function setLow(w, o, want)
  if (S.low or false) == want then return o, S.low or false end
  local box = stdBox()
  local feet = num(o.y) + (S.low and box.h / 4 or box.h / 2)
  if not want then                                       -- room to stand up?
    local top = feet - box.h + 0.15
    for i = -1, 1 do
      if solidAt(w, num(o.x) + i * box.w * 0.4, top) then return o, true end
    end
  end
  local vx, vy = getVelocity(S.key)
  if type(vx) == "table" then vx, vy = vx.x, vx.y end
  local x, y = num(o.x), feet - (want and box.h / 4 or box.h / 2)
  pcall(removeObject, S.key)
  local ok, res = pcall(createObject, blockTable, ensureDefinition(want), S.name, x, y)
  if not (ok and res) then
    log("body swap failed: " .. tostring(res))
    S.key, S.low = nil, false                            -- respawns next step
    return nil, false
  end
  S.key, S.low = type(res) == "string" and res or S.name, want
  if setFilterCategory then pcall(setFilterCategory, S.key, MARIO_CATEGORY) end
  pcall(setVelocity, S.key, num(vx), num(vy))
  S.lastSprite = nil                                     -- show the right frame on it
  logOnce("lowbody" .. tostring(want), (want and "low" or "standing") .. " body: " .. tostring(S.key))
  return w[S.key], want
end

local function step(dt)
  if type(dt) ~= "number" or dt <= 0 or dt > 0.1 then dt = 1 / 30 end
  setupSounds()
  S.stompCD = (S.stompCD or 0) - dt
  if S.pigCD then for k, v in pairs(S.pigCD) do S.pigCD[k] = (v > dt) and (v - dt) or nil end end

  local w = objects and objects.world
  if type(w) ~= "table" then return end

  -- (re)spawn
  local o = S.key and w[S.key]
  if not o or num(o.y) > T.killY then
    if S.idx == 1 and S.key then gatherAll = true end   -- player 1 fell: everyone restarts at the slingshot
    if o then pcall(removeObject, S.key) end
    S.key = nil
    S.spawnCooldown = S.spawnCooldown - dt
    if S.spawnCooldown > 0 then return end
    S.spawnCooldown = 1
    S.key, S.low = spawn(w), false
    o = S.key and w[S.key]
    if not o then return end
    if setFilterCategory then pcall(setFilterCategory, S.key, MARIO_CATEGORY) end
  end

  o.strength, o.defence = 1e9, 1e9                     -- unbreakable
  setAngularVelocity(S.key, 0)
  ignoreBirds(w)

  local vx, vy = getVelocity(S.key)
  if type(vx) == "table" then vx, vy = vx.x, vx.y end
  vx, vy = num(vx), num(vy)

  -- input
  local left  = anyHeld(keyHold, KEYS.left)
  local right = anyHeld(keyHold, KEYS.right)
  local run   = anyHeld(keyHold, KEYS.run)
  -- keyPressed is only true for one render frame and physics runs at 30 Hz,
  -- so presses are also detected as "held now, not held last step".
  local jumpHeld  = anyHeld(keyHold, KEYS.jump)
  local spinHeld  = anyHeld(keyHold, KEYS.spin)
  local poundHeld = anyHeld(keyHold, KEYS.pound)
  local jumpPressed  = (jumpHeld and not S.prevJump) or anyHeld(keyPressed, KEYS.jump)
  local spinPressed  = (spinHeld and not S.prevSpin) or anyHeld(keyPressed, KEYS.spin)
  local poundPressed = (poundHeld and not S.prevPound) or anyHeld(keyPressed, KEYS.pound)
  S.prevJump, S.prevSpin, S.prevPound = jumpHeld, spinHeld, poundHeld
  local propHeld = anyHeld(keyHold, KEYS.prop)
  local propPressed = (propHeld and not S.prevProp) or anyHeld(keyPressed, KEYS.prop)
  S.prevProp = propHeld
  S.twirlCD = (S.twirlCD or 0) - dt

  ------------------------------------------------ players vs players
  S.squish = math.max(0, (S.squish or 0) - dt)
  S.stun = math.max(0, (S.stun or 0) - dt)
  S.tumble = math.max(0, (S.tumble or 0) - dt)
  -- knocked down: stays down (no control) until the slide has stopped too
  if S.knocked then
    if S.stun <= 0 and (math.abs(vx) > 1 or math.abs(vy) > 1) then S.stun = dt end
    if S.stun <= 0 then S.knocked = nil end
  end
  S.graceT = math.max(0, (S.graceT or 0) - dt)
  if S.unmaskT then                                     -- collide with players again
    S.unmaskT = S.unmaskT - dt
    if S.unmaskT <= 0 then
      S.unmaskT = nil
      if setFilterMask then pcall(setFilterMask, S.key, 0xFFFF) end
    end
  end
  if S.carriedBy then                                   -- held overhead by another player
    local holder = P[S.carriedBy]
    if not (holder and holder.key and holder.carry == S.key) then
      S.carriedBy = nil; unmaskPlayer(S)
    elseif spinPressed or propPressed then              -- break free: spin, or their own propeller
      S.carriedBy, holder.carry, holder.carryP = nil, nil, nil
      S.graceWith, S.graceT = holder.idx, T.throwGrace
      unmaskPlayer(S, 0.3)
      log(S.name .. " broke free")
      if propPressed then
        -- fly off on their own propeller (the normal propeller code below starts it)
        S.propUsed, S.forcePose, spinPressed = false, nil, false
      else
        local m = num(o.mass); if m <= 0 then m = 1 end
        applyImpulse(S.key, 0, m * (-T.jumpSpeed - vy), num(o.x), num(o.y))
        setVelocity(S.key, vx, -T.jumpSpeed)
        S.jumping, S.groundTimer = true, 0
        sfx("player_twirl")
        return
      end
    else
      -- the holder flies on this player's propeller: show it spinning
      -- not on the ground while held (else a throw starts with ground friction)
      S.groundTimer, S.still, S.wasGrounded = 0, 0, false
      local hp = holder.propLift and holder.prop
      S.forcePose, S.angle = hp == "rise" and "PROPRISE" or hp == "float" and "PROPFLOAT" or "FALL", 0
      S.forceRate = hp == "rise" and 30 or hp == "float" and ((holder.propHover or 0) > 0 and 30 or 9) or nil
      showFrame(o, dt, false, false, 0, vx, vx, vy)
      S.lastVy = vy
      takeCamera(o)
      return
    end
  end
  if S.stun > 0 or S.squish > 0 or S.tumble > 0 then   -- squashed / knocked down / thrown: no control
    left, right, run, jumpHeld, spinHeld, poundHeld = false, false, false, false, false, false
    jumpPressed, spinPressed, poundPressed, propHeld, propPressed = false, false, false, false, false
    -- knocked down: lying on the ground; jumped on: briefly squashed; thrown: tumbling
    S.forcePose = S.stun > 0 and "KNOCKED" or S.squish > 0 and "SQUISH" or "JUMP3"
  elseif S.flipThrown then
    S.forcePose = "JUMP3"                               -- thrown: keeps flipping until landing
  else
    S.forcePose = nil
  end
  standingOnPlayer(w, o, vy)
  breakRopes(w, o)
  -- pick up a player: hold run + spin (NSMBW: hold run + shake the remote)
  if run and spinPressed and not S.carry and not S.pound and not S.prop and pickUpPlayer(w, o) then
    spinPressed = false
  end
  S.propSpinCD = (S.propSpinCD or 0) - dt

  -- ground: recent contact below, or vertical speed has stayed ~0
  if math.abs(vy) < 0.05 then S.still = S.still + 1 else S.still = 0 end
  if S.still >= 2 then S.groundTimer = T.coyoteTime end
  local grounded = S.groundTimer > 0
  -- On slopes he moves up/down while walking, so "vertical speed ~0" fails and
  -- he'd show air frames: also count solid ground right under his feet.
  if not grounded and not S.jumping and not S.prop and not S.pound and vy > -3
     and not (S.flipThrown and S.tumble > 0) then        -- just thrown: the thrower's head isn't ground
    local box = bodyBox()                  -- current body (half height while low)
    local feet = num(o.y) + box.h / 2
    if surfaceY(w, num(o.x), feet - 0.3, feet + 0.6) then
      grounded, S.groundTimer = true, T.coyoteTime
    end
  end
  S.groundTimer = S.groundTimer - dt
  if grounded then S.airSpinUsed = false end
  -- triple jump bookkeeping: a landing opens a short window to chain the next jump
  if grounded and not S.wasGrounded then
    S.landTimer, S.jumpKind, S.stompCombo, S.bumped = T.chainWindow, 0, 0, false
    if (S.lastVy or 0) > 4 and not S.pound then sfx("player_land") end
  elseif grounded then
    S.landTimer = (S.landTimer or 0) - dt
    if S.landTimer <= 0 then S.chain = 0 end
  end
  S.wasGrounded = grounded

  local nvx, nvy = vx, vy
  local dir = (right and 1 or 0) - (left and 1 or 0)
  -- crouch: hold down on the ground; no walking (slide to a stop), can still jump
  S.crouching = grounded and poundHeld and not S.pound
  -- low body while crouching or ground pounding (not the propeller drill);
  -- under something too low to stand up in, he stays crouched
  local nowLow
  o, nowLow = setLow(w, o, S.crouching or S.pound ~= nil or S.stun > 0)
  if not o then return end
  if nowLow and not S.pound and grounded then S.crouching = true end
  if S.crouching then dir = 0 end
  local onWall = false

  ------------------------------------------------ propeller suit
  -- carried player gone (thrown / wriggled free): their propeller goes with them
  if S.propLift and not S.carryP then S.prop, S.propLift, S.propHover = nil, nil, 0 end
  if grounded and not S.prop then S.propUsed = false end
  -- holding a player: the propeller button spins THEIR propeller and lifts both
  -- (NSMBW); holding a bird it does nothing
  local canProp = not S.carry or S.carryP ~= nil
  if propPressed and not S.propUsed and not S.pound and canProp then
    S.prop, S.propTimer, S.propUsed = "rise", T.propRiseTime, true
    S.propLift = S.carryP ~= nil or nil
    S.spinTimer, S.stallTimer, S.twirlTimer, S.jumping, S.groundTimer, S.still = 0, 0, 0, false, 0, 0
    S.chain, S.jumpKind = 0, 0
    sfx("player_prop")
    log("propeller")
  elseif S.prop == "float" and propPressed and S.propSpinCD <= 0 then
    S.propHover, S.propSpinCD = T.propSpinHover, T.propSpinCD     -- spin again: brief hover
    sfx("player_propspin")
  elseif S.prop == "float" and poundPressed and not S.propLift then
    S.prop, S.poundHits = "drill", nil                  -- down while drifting: drill
    sfx("player_drill")
  end
  if S.prop and grounded and S.prop ~= "rise" then     -- landed
    if S.prop == "drill" then
      poundShock(o)                                     -- breaks what's underneath
      sfx("player_drilland")
      S.poundLand = 0.2
    end
    S.prop, S.propLift = nil, nil
  end

  ------------------------------------------------ ground pound
  if S.prop then
    local maxSpeed = T.walkSpeed
    if S.prop == "rise" then
      nvy = -T.propRiseSpeed
      S.propTimer = S.propTimer - dt
      if S.propTimer <= 0 then S.prop = "float" end
    elseif S.prop == "float" then
      S.propHover = (S.propHover or 0) - dt
      if S.propHover > 0 then nvy = -0.5 elseif nvy > T.propFall then nvy = T.propFall end
    else                                                -- drill
      nvy, maxSpeed = T.propDrillSpeed, T.walkSpeed * 0.3
    end
    nvx = approach(vx, dir * maxSpeed, T.propAirAccel * dt)
  elseif not S.pound and poundPressed and not grounded then
    S.pound, S.poundTimer, S.poundHits = "hang", T.poundHang, nil
    S.spinTimer, S.jumping, S.sprinting, S.pmeter = 0, false, false, 0
    log("ground pound")
  end
  if S.prop then
    -- propeller handled above (rise / drift / drill)
  elseif S.pound == "hang" then
    nvx, nvy = 0, 0                                     -- freeze in the air
    S.angle = S.angle + (2 * math.pi / T.poundHang) * dt  -- one flip
    S.poundTimer = S.poundTimer - dt
    if S.poundTimer <= 0 then S.pound = "fall"; S.angle = 0; S.still = 0; S.groundTimer = 0 end
  elseif S.pound == "fall" then
    nvx, nvy = 0, T.poundSpeed
    if grounded then
      S.pound = nil
      S.poundLand = 0.25
      poundShock(o)
      nvy = -4                                          -- small recoil
    end
  else
  ------------------------------------------------ normal movement
    -- sprint charge
    if grounded then
      if run and dir ~= 0 and math.abs(vx) >= T.runSpeed * 0.95 and vx * dir > 0 then
        S.pmeter = S.pmeter + dt
        if S.pmeter >= T.sprintCharge and not S.sprinting then S.sprinting = true; log("sprint") end
      elseif not (S.sprinting and run and vx * dir > 0) then
        S.pmeter, S.sprinting = 0, false
      end
    end
    if not run then S.pmeter, S.sprinting = 0, false end

    -- right after a wall jump, keep pushing away from the wall
    if S.lockTimer > 0 then
      S.lockTimer = S.lockTimer - dt
      dir = S.lockDir
    end

    local maxSpeed = (S.sprinting and T.sprintSpeed) or (run and T.runSpeed) or T.walkSpeed
    if dir ~= 0 then
      local skidding = grounded and vx * dir < 0
      local accel = math.abs(vx) < T.walkSpeed and T.slowAccel or T.groundAccel   -- NSMBW: quicker from a standstill
      local rate = (skidding and T.skidDecel) or (grounded and accel) or T.airAccel
      nvx = approach(vx, dir * maxSpeed, rate * dt)
    elseif S.flipThrown and not grounded then
      nvx = vx                                          -- thrown: keeps the throw's speed in the air
    else
      nvx = approach(vx, 0, (grounded and T.groundDecel or T.airAccel * 0.25) * dt)
    end

    -- wall: collision at the side, or pushing toward a side but held back
    -- (loose blocks give a little, so compare against the speed we asked for)
    if not grounded and dir ~= 0 and S.lastTargetVx * dir > 1
       and vx * dir < S.lastTargetVx * dir * 0.5 then
      S.blocked = S.blocked + 1
    else
      S.blocked = 0
    end
    if S.blocked >= 2 then S.wallSide, S.wallTimer = dir, T.wallStick end
    -- geometry probe (works for loose pig-tower blocks); pressed side first
    if not grounded then
      local first = (dir ~= 0) and dir or S.face
      for _, side in pairs({ first, -first }) do
        if wallBeside(w, o, side) then
          S.wallSide, S.wallTimer = side, T.wallStick
          logOnce("probewall", "wall found by probe")
          break
        end
      end
    end
    S.wallTimer = S.wallTimer - dt
    if grounded or S.wallTimer <= 0 then S.wallSide = 0 end
    onWall = not grounded and S.wallSide ~= 0 and dir == S.wallSide

    -- jumps
    if jumpPressed then S.buffer = T.jumpBuffer else S.buffer = S.buffer - dt end
    local speedFrac = math.min(math.abs(vx) / T.sprintSpeed, 1)
    local jumpV = T.jumpSpeed + T.runJumpBonus * speedFrac
    if S.pendingBounce then
      nvy = -(jumpHeld and T.stompBounceHeld or T.stompBounce)
      S.pendingBounce, S.jumping, S.buffer, S.groundTimer = nil, jumpHeld, 0, 0
    elseif spinPressed and grounded then
      nvy = -jumpV * T.spinJumpFrac
      S.spinTimer, S.jumping, S.buffer, S.groundTimer, S.still = 99, false, 0, 0, 0
      S.spinJump, S.twirlTimer = true, 0
      S.chain, S.jumpKind = 0, 0
      sfx("player_spinjump")
      log("spin jump")
    elseif spinPressed and S.twirlCD <= 0 then
      -- twirl: one quick turn, stall in the air briefly, then a short float;
      -- as many as you like, twirlCooldown apart
      nvy = -T.airSpinLift
      S.stallTimer, S.twirlCD = T.twirlStall, T.twirlCooldown
      S.spinTimer, S.airSpinUsed, S.jumping = T.twirlStall + T.spinTime, true, false
      S.spinJump, S.twirlTimer = false, T.twirlTurn
      sfx("player_twirl")
    elseif S.buffer > 0 and grounded then
      local chain = 1
      if (S.landTimer or 0) > 0 and math.abs(vx) > T.walkSpeed * T.chainSpeed and (S.chain or 0) < 3 then
        chain = (S.chain or 0) + 1
      end
      S.chain, S.jumpKind, S.flipT = chain, chain, 0
      nvy = -jumpV * T.chainBoost[chain]
      -- jump2/jump3 already include NSMBW's 2nd/3rd jump effect + voice
      sfx(chain == 1 and "player_jump" or ("player_jump" .. chain))
      if chain == 3 then log("triple jump") end
      S.jumping, S.buffer, S.groundTimer, S.still, S.spinTimer = true, 0, 0, 0, 0
      S.bumped = false
    elseif S.buffer > 0 and S.wallSide ~= 0 then
      -- wall jump: kick away from the wall; refreshes the twirl
      nvx, nvy = -S.wallSide * T.wallJumpX, -T.wallJumpY
      S.lockTimer, S.lockDir = T.wallLock, -S.wallSide
      S.wallSide, S.wallTimer, S.blocked = 0, 0, 0
      S.jumping, S.buffer, S.spinTimer, S.stallTimer, S.airSpinUsed = true, 0, 0, 0, false
      S.pmeter, S.sprinting = 0, false
      sfx("player_walljump")
      logOnce("walljump", "wall jump")
    end
    if S.pendingBonk then                               -- hit something overhead: stop rising
      S.pendingBonk, S.jumping = nil, false
      if nvy < 2 then nvy = 2 end
    end
    if S.jumping then
      if nvy >= 0 then S.jumping = false
      elseif not jumpHeld and nvy < -T.jumpCut then nvy = -T.jumpCut; S.jumping = false end
    end

    -- spinning: floaty fall + visual rotation; ends on landing
    if S.spinTimer > 0 then
      if grounded and nvy >= 0 then S.spinTimer = 0 end
      S.spinTimer = S.spinTimer - dt
      if nvy > T.spinFall then nvy = T.spinFall end
      S.angle = S.angle + 2 * math.pi * T.spinTurns * dt * (vx < 0 and 1 or -1)
    else
      S.angle = 0
    end
    if S.stallTimer > 0 then                            -- twirl stall holds height
      S.stallTimer = S.stallTimer - dt
      nvy = -T.airSpinLift
    end
    if onWall and nvy > T.wallSlide then nvy = T.wallSlide end   -- wall slide
    if nvy > T.maxFall then nvy = T.maxFall end
  end
  S.lastTargetVx = nvx
  if S.pushDown then                                    -- knocked down by a pound: down and aside
    S.pushDown, S.knocked, nvx = nil, true, (S.knockDir or 1) * (S.knockSide or T.knockSide)
    if nvy < T.stunPush then nvy = T.stunPush end
  end

  if grounded and not S.pound and nvy > -1 then        -- not on a jump's first step
    nvx, nvy = followSlope(w, o, dir, nvx, nvy)
  end
  setRotation(S.key, 0)                                 -- frames show spins/flips now
  showFrame(o, dt, grounded, onWall, dir, vx, nvx, nvy)

  if math.abs(nvx - vx) > 1e-3 or math.abs(nvy - vy) > 1e-3 then
    local m = num(o.mass); if m <= 0 then m = 1 end
    applyImpulse(S.key, m * (nvx - vx), m * (nvy - vy), num(o.x), num(o.y))  -- wakes it
    setVelocity(S.key, nvx, nvy)
  end
  S.lastVy = nvy

  carry(w, o, run, nvx, nvy, dt)
  S.camVx, S.camVy, S.sinceStep = nvx, nvy, 0            -- for camera prediction
  takeCamera(o)

  S.snapshot = S.snapshot + 1
  if S.snapshot >= 60 then
    S.snapshot = 0
    log(("t=%.1f pos=(%.1f,%.1f) vel=(%.1f,%.1f) grounded=%s dt=%.3f"):format(
      num(g_time), num(o.x), num(o.y), nvx, nvy, tostring(grounded), dt))
  end
end

-- Heartbeat for AB Mario.exe: while Mario is playing, rewrite data\mario_state.lua
-- about twice a second. When it goes stale (menus, pause), the launcher switches
-- the controller to driving the mouse cursor.
g_marioState = { inLevel = true, beat = 0 }
G.g_marioState = g_marioState
local beatSteps = 0
local function heartbeat()
  beatSteps = beatSteps + 1
  if beatSteps < 15 or not (P[1] and P[1].key) or not saveLuaFile then return end
  beatSteps = 0
  g_marioState.beat = g_marioState.beat + 1
  pcall(saveLuaFile, "mario_state.lua", "g_marioState", false)
end

-- Run every player's step with S/KEYS swapped in. A new level re-reads the
-- launcher's setup and starts everyone fresh.
-- Players 2-4 can't leave the screen sideways (up/down is fine): push them
-- back inside the camera's view and stop sideways motion toward the edge.
local function keepOnScreen(st)
  local w = objects and objects.world
  local o = st.key and w and w[st.key]
  if type(o) ~= "table" or not screenToPhysicsTransform or type(screen) ~= "table" then return end
  local sw = type(screenWidth) == "number" and screenWidth or 1024
  local ok1, lx = pcall(screenToPhysicsTransform, 0, 0)
  local ok2, rx = pcall(screenToPhysicsTransform, sw, 0)
  if not (ok1 and ok2 and type(lx) == "number" and type(rx) == "number") or rx <= lx then return end
  local box = type(MARIO_BOX) == "table" and MARIO_BOX or { w = 2.1, h = 4.3 }
  local half = box.w / 2 + 0.2
  local x, side = num(o.x), 0
  if x < lx + half then side = -1 elseif x > rx - half then side = 1 end
  if side == 0 then return end
  local nx = side < 0 and lx + half or rx - half
  pcall(setPosition, st.key, nx, num(o.y))
  local vx, vy = getVelocity(st.key)
  if type(vx) == "table" then vx, vy = vx.x, vx.y end
  vx, vy = num(vx), num(vy)
  if vx * side > 0 then pcall(setVelocity, st.key, 0, vy) end
end

-- Thrown birds fly through players (collision filters), so check them here: a
-- thrown bird reaching another player knocks them over, back in the direction
-- it was flying. Each bird can hit each player once; not its thrower.
thrownBirds = {}

local function stepThrownBirds(dt)
  local w = objects and objects.world
  if type(w) ~= "table" then thrownBirds = {}; return end
  local box = stdBox()
  local keep = {}
  for _, tb in pairs(thrownBirds) do
    local b = w[tb.name]
    tb.t = tb.t + dt
    if type(b) == "table" and tb.t < 4 then
      keep[#keep + 1] = tb
      local bvx, bvy = getVelocity(tb.name)
      if type(bvx) == "table" then bvx, bvy = bvx.x, bvx.y end
      bvx, bvy = num(bvx), num(bvy)
      if bvx * bvx + bvy * bvy > 25 then                -- still flying
        for i = 1, #P do
          local pv = P[i]
          local o = pv.key and w[pv.key]
          if o and i ~= tb.by and not tb.hit[i] and math.abs(num(b.x) - num(o.x)) < box.w / 2 + 1.1
             and math.abs(num(b.y) - num(o.y)) < box.h / 2 + 1.1 then
            tb.hit[i] = true
            if knockDown(pv, bvx >= 0 and 1 or -1, T.birdKnockSide) then
              log(tb.name .. " knocked over " .. pv.name)
            end
          end
        end
      end
    end
  end
  thrownBirds = keep
end

local function stepAll(dt)
  if levelName ~= lastLevel then
    lastLevel = levelName
    abilityQueue, thrownBirds = {}, {}
    readConfig()
    P = {}
    for i = 1, NP do P[i] = newState(i) end
  end
  for i = 1, #P do
    S, KEYS = P[i], KEYSETS[i]
    local ok, err = pcall(step, dt)
    if not ok then logOnce("err" .. tostring(err), "step error (P" .. i .. "): " .. tostring(err)) end
  end
  if gatherAll then                     -- player 1 fell: send everyone else back too
    gatherAll = false
    for i = 2, #P do
      local st = P[i]
      if st.key then pcall(removeObject, st.key) end
      if st.carry then                  -- drop whatever they were holding
        if setObjectParameter then pcall(setObjectParameter, st.carry, 2, 1) end
        st.carry = nil
      end
      st.key, st.spawnCooldown = nil, 1 + (i - 1) * 0.15   -- reappear with player 1
    end
  end
  for i = 2, #P do pcall(keepOnScreen, P[i]) end
  pcall(snapshotStrength)                         -- before the next physics step
  local okD, errD = pcall(flushDeaths)
  if not okD then logOnce("derr" .. tostring(errD), "death error: " .. tostring(errD)) end
  local okT, errT = pcall(stepThrownBirds, dt)
  if not okT then logOnce("tberr" .. tostring(errT), "thrown bird error: " .. tostring(errT)) end
  local okA, errA = pcall(stepAbilities, dt)
  if not okA then logOnce("aberr" .. tostring(errA), "ability error: " .. tostring(errA)) end
  S, KEYS = P[1], KEYSETS[1]
end

local origStep = updatePhysicsStep
updatePhysicsStep = function(dt, ...)
  if origStep then origStep(dt, ...) end
  stepAll(dt)
  heartbeat()
  flushLog()
end

log("mario loaded")

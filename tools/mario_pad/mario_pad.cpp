// AB Mario launcher: players, characters, controls and input mapping (1-4 players).
//
// The mod reads one fixed set of internal game keys per player (kGameVk; must
// match KEYSETS in mod/mario.lua). This window lets you pick how many people
// play, who each plays as (no duplicates) and which device each uses (the
// keyboard and/or one controller, listed by name), and map each player's
// controls. It saves everything to mario_controls.ini, writes the setup into the
// game's CONFIG_SHEET (sprite names the mod checks at level start), starts
// AngryBirds.exe, and while the game window is in front:
//   * in levels: turns each player's bound keys/buttons into their game keys
//     and swallows physical keys that are bound or internal (so remapped keys
//     never reach the game twice and C, the level-complete cheat, can't leak);
//   * in menus/pause (the mod's heartbeat file goes stale): controllers move
//     the mouse cursor, jump clicks, pause = Escape; the keyboard is untouched.
// Controllers: Xbox-style pads through XInput, every other pad (Switch Pro,
// DualShock, DualSense, generic USB...) through the winmm joystick API, both at
// once. Each controller is identified by an id ("xi0".."xi3" for XInput slots,
// "joy:<VID>:<PID>:<n>" for others) so a player keeps their pad across restarts.
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winhttp.h>
#include <mmsystem.h>
#include <xinput.h>
#include <atomic>
#include <string>
#include <vector>
#include <algorithm>

namespace {

const int MAXP = 4;

// ---------------------------------------------------------------- actions
enum Action { A_LEFT, A_RIGHT, A_DOWN, A_JUMP, A_SPIN, A_RUN, A_PROP, A_PAUSE, ACTION_COUNT };
const wchar_t* kActionName[ACTION_COUNT] = { L"Left", L"Right", L"Ground pound (down)",
    L"Jump", L"Spin jump / twirl", L"Run / sprint", L"Propeller suit", L"Pause" };
const wchar_t* kIniKey[ACTION_COUNT] = { L"left", L"right", L"down", L"jump", L"spin", L"run", L"prop", L"pause" };
// internal game keys per player (Escape/pause is shared)
const WORD kGameVk[MAXP][ACTION_COUNT] = {
    { VK_LEFT, VK_RIGHT, VK_DOWN, VK_SPACE, 'E', VK_SHIFT, 'V', VK_ESCAPE },
    { 'J', 'L', 'K', 'I', 'O', 'U', 'M', VK_ESCAPE },
    { 'F', 'H', 'G', 'T', 'Y', 'R', 'N', VK_ESCAPE },
    { '1', '3', '2', '5', '6', '4', '7', VK_ESCAPE },
};

// ---------------------------------------------------------------- characters
// list order: the brothers, their recolours, then the Toads in rainbow order
// (from WARIO on they come from optional fan mods - README "Bonus characters" -
// and are listed only when their sprites are installed)
const wchar_t* kCharIds[] = { L"MARIO", L"LUIGI", L"YMARIO", L"PLUIGI",
                              L"RTOAD", L"OTOAD", L"YTOAD", L"GTOAD", L"BTOAD", L"PTOAD",
                              L"WARIO", L"WALUIGI", L"RWARIO", L"GWALUIGI", L"PEACH", L"DAISY", L"ROSALINA", L"TOADETTE" };
const wchar_t* kCharNames[] = { L"Mario", L"Luigi", L"Yellow Mario", L"Purple Luigi",
                                L"Red Toad", L"Orange Toad", L"Yellow Toad", L"Green Toad", L"Blue Toad", L"Purple Toad",
                                L"Wario", L"Waluigi", L"Red Wario", L"Green Waluigi", L"Peach", L"Daisy", L"Rosalina", L"Toadette" };
const int CHAR_COUNT = 18;
const int OPTIONAL_FROM = 10;
const wchar_t* kDefaultChars[] = { L"MARIO", L"LUIGI", L"YTOAD", L"BTOAD" };   // players 1-4 on a fresh install

// ---------------------------------------------------------------- pad inputs
enum { XI_DUP, XI_DDOWN, XI_DLEFT, XI_DRIGHT, XI_START, XI_BACK, XI_LS, XI_RS, XI_LB, XI_RB,
       XI_A, XI_B, XI_X, XI_Y, XI_LT, XI_RT, XI_COUNT };
const WORD kXiBit[14] = { XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT,
    XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB,
    XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
    XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y };
const wchar_t* kXiName[XI_COUNT] = { L"D-Up", L"D-Down", L"D-Left", L"D-Right", L"Start", L"Back",
    L"LS", L"RS", L"LB", L"RB", L"A", L"B", L"X", L"Y", L"LT", L"RT" };
enum { POV_UP = 101, POV_RIGHT, POV_DOWN, POV_LEFT };   // generic ids: 1..32 buttons, 101..104 hat

struct Bindings {
    std::vector<int> kb[ACTION_COUNT], xi[ACTION_COUNT], gen[ACTION_COUNT];
};

Bindings Defaults(int player) {
    Bindings b;
    if (player == 0) {                                  // keyboard defaults for player 1 only
        b.kb[A_LEFT] = { VK_LEFT, 'A' };   b.kb[A_RIGHT] = { VK_RIGHT, 'D' };
        b.kb[A_DOWN] = { VK_DOWN };        b.kb[A_JUMP] = { VK_SPACE, 'W', VK_UP };
        b.kb[A_SPIN] = { 'E' };            b.kb[A_RUN] = { VK_SHIFT, 'X' };
        b.kb[A_PROP] = { 'V' };            b.kb[A_PAUSE] = { VK_ESCAPE };
    }
    b.xi[A_LEFT] = { XI_DLEFT };  b.xi[A_RIGHT] = { XI_DRIGHT }; b.xi[A_DOWN] = { XI_DDOWN };
    b.xi[A_JUMP] = { XI_A };      b.xi[A_SPIN] = { XI_RT };      b.xi[A_PROP] = { XI_LT };
    b.xi[A_RUN] = { XI_B, XI_X, XI_Y, XI_RB };                  b.xi[A_PAUSE] = { XI_START };
    // generic: PlayStation numbering; on a Switch Pro this is A jump, ZR spin, ZL propeller,
    // B/Y/X/R run, + pause
    b.gen[A_LEFT] = { POV_LEFT }; b.gen[A_RIGHT] = { POV_RIGHT }; b.gen[A_DOWN] = { POV_DOWN };
    b.gen[A_JUMP] = { 2 };        b.gen[A_SPIN] = { 8 };          b.gen[A_PROP] = { 7 };
    b.gen[A_RUN] = { 1, 3, 4, 6 }; b.gen[A_PAUSE] = { 10 };
    return b;
}

struct PadState {
    bool xi[XI_COUNT] = {};
    bool gen[105] = {};
    bool stickL = false, stickR = false, stickD = false, stickU = false;
    int kind = 0;              // 0 not connected, 1 XInput, 2 generic
};

struct Pad {                   // a connected controller
    std::wstring id, name;
    PadState st;
};

// a player's device: the keyboard and/or one controller (by id)
struct PlayerDev {
    bool kb = false;
    std::wstring pad;          // "" = no controller
    std::wstring padName;      // remembered for display while unplugged
};

// ---------------------------------------------------------------- shared state
CRITICAL_SECTION g_lock;       // guards g_bind, g_dev, g_pads
Bindings g_bind[MAXP];
PlayerDev g_dev[MAXP];
std::vector<Pad> g_pads;       // last poll (worker writes, UI reads)
std::atomic<int> g_numPlayers{ 1 };
int g_char[MAXP] = { 0, 1, 6, 8 };   // = kDefaultChars
std::atomic<int> g_edit{ 0 };
std::atomic<bool> g_kbHeld[256];
enum Capture { CAP_NONE, CAP_KEY, CAP_PAD };
std::atomic<int> g_capture{ CAP_NONE };
std::atomic<int> g_captureAction{ 0 };
DWORD g_captureStart = 0;
const DWORD kCaptureMs = 6000;
std::atomic<DWORD> g_gamePid{ 0 };
std::atomic<bool> g_quit{ false };
std::atomic<bool> g_levelMode{ false };
HWND g_wnd = nullptr;
// g_dir: the launcher's folder. g_gameDir: the game copy - "Game" inside it (the
// tidy layout: launcher on top, game / bonus characters / settings in folders),
// or g_dir itself for older installs with everything in one folder.
std::wstring g_dir, g_gameDir, g_ini;
const UINT WM_REFRESH = WM_APP + 1;        // wp: 1 = save bindings
const UINT WM_PADS_CHANGED = WM_APP + 2;

int NormalizeVk(int vk) {
    switch (vk) {
        case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
        case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
        case VK_LMENU: case VK_RMENU: return VK_MENU;
    }
    return vk;
}

// ---------------------------------------------------------------- controller names
struct KnownPad { WORD vid, pid; const wchar_t* name; };
const KnownPad kKnown[] = {
    { 0x057E, 0x2009, L"Nintendo Switch Pro Controller" }, { 0x057E, 0x2006, L"Joy-Con (L)" },
    { 0x057E, 0x2007, L"Joy-Con (R)" }, { 0x057E, 0x0306, L"Wii Remote" }, { 0x057E, 0x0330, L"Wii U Pro Controller" },
    { 0x054C, 0x05C4, L"DualShock 4" }, { 0x054C, 0x09CC, L"DualShock 4" }, { 0x054C, 0x0CE6, L"DualSense" },
    { 0x054C, 0x0DF2, L"DualSense Edge" }, { 0x045E, 0x028E, L"Xbox 360 Controller" },
    { 0x045E, 0x02FF, L"Xbox One Controller" }, { 0x045E, 0x02EA, L"Xbox One Controller" },
    { 0x045E, 0x0B12, L"Xbox Series Controller" }, { 0x045E, 0x0B13, L"Xbox Series Controller" },
};

std::wstring OemName(WORD vid, WORD pid) {
    wchar_t key[160];
    swprintf(key, 160, L"System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_%04X&PID_%04X", vid, pid);
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        wchar_t buf[128] = {};
        DWORD sz = sizeof(buf);
        if (RegGetValueW(root, key, L"OEMName", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS && buf[0])
            return buf;
    }
    return L"";
}

std::wstring PadName(WORD vid, WORD pid, const wchar_t* fallback) {
    for (auto& k : kKnown) if (k.vid == vid && k.pid == pid) return k.name;
    std::wstring oem = OemName(vid, pid);
    if (!oem.empty()) return oem;
    return fallback && fallback[0] ? fallback : L"Controller";
}

bool IsXboxJoystick(WORD vid, const std::wstring& name) {
    std::wstring n = name;
    for (auto& c : n) c = (wchar_t)towlower(c);
    return vid == 0x045E || n.find(L"xbox") != std::wstring::npos || n.find(L"xinput") != std::wstring::npos;
}

// ---------------------------------------------------------------- pads
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XINPUT_STATE*);
XInputGetStateFn g_xget = nullptr;

void LoadXInput() {
    const wchar_t* dlls[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
    for (auto d : dlls)
        if (HMODULE m = LoadLibraryW(d))
            if ((g_xget = (XInputGetStateFn)GetProcAddress(m, "XInputGetState"))) return;
}

// joystick caps/names are slow to query: cache per winmm id
struct JoyInfo { bool valid = false; WORD vid = 0, pid = 0; std::wstring name; bool xbox = false; };
JoyInfo g_joyCache[16];
DWORD g_joyCacheTime = 0;

void RefreshJoyCache() {
    for (UINT id = 0; id < 16; ++id) {
        JOYCAPSW caps = {};
        JoyInfo ji;
        if (joyGetDevCapsW(id, &caps, sizeof(caps)) == JOYERR_NOERROR) {
            ji.valid = true;
            ji.vid = caps.wMid; ji.pid = caps.wPid;
            ji.name = PadName(ji.vid, ji.pid, caps.szPname);
            ji.xbox = IsXboxJoystick(ji.vid, ji.name);
        }
        g_joyCache[id] = ji;
    }
    g_joyCacheTime = GetTickCount();
}

// All connected controllers: XInput slots, plus every winmm joystick that isn't
// an Xbox pad already read through XInput.
void PollPads(std::vector<Pad>& out) {
    out.clear();
    bool anyXi = false;
    std::vector<std::wstring> xboxNames;
    if (GetTickCount() - g_joyCacheTime > 2000) RefreshJoyCache();
    for (UINT id = 0; id < 16; ++id) if (g_joyCache[id].valid && g_joyCache[id].xbox) xboxNames.push_back(g_joyCache[id].name);
    if (g_xget)
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
            XINPUT_STATE s = {};
            if (g_xget(i, &s) != ERROR_SUCCESS) continue;
            anyXi = true;
            Pad pad;
            pad.id = L"xi" + std::to_wstring(i);
            pad.name = (i < xboxNames.size() ? xboxNames[i] : std::wstring(L"Xbox controller"));
            PadState& p = pad.st;
            p.kind = 1;
            const XINPUT_GAMEPAD& g = s.Gamepad;
            for (int b = 0; b < 14; ++b) p.xi[b] = (g.wButtons & kXiBit[b]) != 0;
            p.xi[XI_LT] = g.bLeftTrigger > 60;
            p.xi[XI_RT] = g.bRightTrigger > 60;
            p.stickL = g.sThumbLX < -12000;  p.stickR = g.sThumbLX > 12000;
            p.stickD = g.sThumbLY < -20000;  p.stickU = g.sThumbLY > 20000;
            out.push_back(pad);
        }
    std::vector<std::wstring> used;           // same VID:PID twice -> :0, :1 ...
    for (UINT id = 0; id < 16; ++id) {
        const JoyInfo& ji = g_joyCache[id];
        if (!ji.valid || (anyXi && ji.xbox)) continue;
        JOYINFOEX j = {};
        j.dwSize = sizeof(j);
        j.dwFlags = JOY_RETURNALL;
        if (joyGetPosEx(id, &j) != JOYERR_NOERROR) continue;
        wchar_t base[48];
        swprintf(base, 48, L"joy:%04X:%04X", ji.vid, ji.pid);
        int n = 0;
        for (auto& u : used) if (u == base) ++n;
        used.push_back(base);
        Pad pad;
        pad.id = std::wstring(base) + L":" + std::to_wstring(n);
        pad.name = ji.name;
        PadState& p = pad.st;
        p.kind = 2;
        for (int b = 1; b <= 32; ++b) p.gen[b] = (j.dwButtons & (1u << (b - 1))) != 0;
        if (j.dwPOV != JOY_POVCENTERED && j.dwPOV <= 36000) {
            DWORD v = j.dwPOV;
            p.gen[POV_UP]    = v >= 31500 || v <= 4500;
            p.gen[POV_RIGHT] = v >= 4500 && v <= 13500;
            p.gen[POV_DOWN]  = v >= 13500 && v <= 22500;
            p.gen[POV_LEFT]  = v >= 22500 && v <= 31500;
        }
        p.stickL = j.dwXpos < 16000;  p.stickR = j.dwXpos > 49000;
        p.stickD = j.dwYpos > 52000;  p.stickU = j.dwYpos < 12000;
        out.push_back(pad);
    }
    // the same model twice gets numbered names
    for (size_t i = 0; i < out.size(); ++i) {
        int same = 0, idx = 0;
        for (size_t k = 0; k < out.size(); ++k) if (out[k].name == out[i].name) { ++same; if (k < i) ++idx; }
        if (same > 1) out[i].name += L" #" + std::to_wstring(idx + 1);
    }
}

const PadState* FindPad(const std::vector<Pad>& pads, const std::wstring& id) {
    if (id.empty()) return nullptr;
    for (auto& p : pads) if (p.id == id) return &p.st;
    return nullptr;
}

// ---------------------------------------------------------------- ini
std::vector<int> ParseList(const std::wstring& s) {
    std::vector<int> v; int cur = 0; bool have = false;
    for (wchar_t c : s + L",") {
        if (c >= L'0' && c <= L'9') { cur = cur * 10 + (c - L'0'); have = true; }
        else if (have) { v.push_back(cur); cur = 0; have = false; }
    }
    return v;
}

std::wstring JoinList(const std::vector<int>& v) {
    std::wstring s;
    for (size_t i = 0; i < v.size(); ++i) { if (i) s += L","; s += std::to_wstring(v[i]); }
    return s;
}

std::wstring IniGet(const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t buf[256];
    GetPrivateProfileStringW(sec, key, def, buf, 256, g_ini.c_str());
    return buf;
}

// the optional characters only count once their sprite sheets are installed
bool CharAvailable(int c) {
    if (c < OPTIONAL_FROM) return true;
    std::wstring dat = g_gameDir + L"\\data\\images\\base\\" + kCharIds[c] + L"_SHEET_1.dat";
    return GetFileAttributesW(dat.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void LoadSettings() {
    bool legacy = IniGet(L"p1_keyboard", L"jump", L"?") == L"?" && IniGet(L"keyboard", L"jump", L"?") != L"?";
    std::vector<Pad> pads;
    PollPads(pads);
    for (int p = 0; p < MAXP; ++p) {
        Bindings b = Defaults(p);
        const std::wstring pre = (p == 0 && legacy) ? L"" : L"p" + std::to_wstring(p + 1) + L"_";
        const std::wstring secs[3] = { pre + L"keyboard", pre + L"xinput", pre + L"generic" };
        std::vector<int>* lists[3] = { b.kb, b.xi, b.gen };
        for (int s = 0; s < 3; ++s)
            for (int a = 0; a < ACTION_COUNT; ++a) {
                std::wstring v = IniGet(secs[s].c_str(), kIniKey[a], L"?");
                if (v != L"?") lists[s][a] = ParseList(v);
            }
        g_bind[p] = b;
        std::wstring ps = L"player" + std::to_wstring(p + 1);
        std::wstring c = IniGet(ps.c_str(), L"char", kDefaultChars[p]);
        for (int i = 0; i < CHAR_COUNT; ++i) if (c == kCharIds[i]) g_char[p] = i;
        if (!CharAvailable(g_char[p]))                  // its optional mod isn't installed (any more)
            for (int i = 0; i < CHAR_COUNT; ++i) if (std::wstring(kDefaultChars[p]) == kCharIds[i]) g_char[p] = i;
        // device: the keyboard OR one controller (by id). Saved choice; else player 1
        // gets the keyboard and players 2-4 the controllers in order
        PlayerDev d;
        std::wstring pad = IniGet(ps.c_str(), L"pad", L"?");
        if (pad != L"?") {
            d.pad = pad;
            d.padName = IniGet(ps.c_str(), L"padname", L"");
        } else if (p > 0 && (size_t)(p - 1) < pads.size()) {
            d.pad = pads[p - 1].id; d.padName = pads[p - 1].name;
        }
        d.kb = d.pad.empty();                           // (old "keyboard + controller": the controller)
        g_dev[p] = d;
    }
    if (legacy) {                                       // older single-player character choice
        std::wstring c = IniGet(L"character", L"id", L"MARIO");
        for (int i = 0; i < CHAR_COUNT; ++i) if (c == kCharIds[i]) g_char[0] = i;
    }
    g_numPlayers = std::max(1, std::min(MAXP, _wtoi(IniGet(L"players", L"count", L"1").c_str())));
    // no two players share a character: later duplicates get the first free one
    for (int p = 1; p < MAXP; ++p)
        for (int q = 0; q < p; ++q)
            if (g_char[p] == g_char[q]) {
                for (int c = 0; c < CHAR_COUNT; ++c) {
                    bool used = !CharAvailable(c);
                    for (int r = 0; r < p; ++r) used |= g_char[r] == c;
                    if (!used) { g_char[p] = c; break; }
                }
                break;
            }
}

void SaveSettings() {
    EnterCriticalSection(&g_lock);
    Bindings copy[MAXP];
    PlayerDev dev[MAXP];
    for (int p = 0; p < MAXP; ++p) { copy[p] = g_bind[p]; dev[p] = g_dev[p]; }
    LeaveCriticalSection(&g_lock);
    for (int p = 0; p < MAXP; ++p) {
        const std::wstring pre = L"p" + std::to_wstring(p + 1) + L"_";
        const std::wstring secs[3] = { pre + L"keyboard", pre + L"xinput", pre + L"generic" };
        std::vector<int>* lists[3] = { copy[p].kb, copy[p].xi, copy[p].gen };
        for (int s = 0; s < 3; ++s)
            for (int a = 0; a < ACTION_COUNT; ++a)
                WritePrivateProfileStringW(secs[s].c_str(), kIniKey[a], JoinList(lists[s][a]).c_str(), g_ini.c_str());
        std::wstring ps = L"player" + std::to_wstring(p + 1);
        WritePrivateProfileStringW(ps.c_str(), L"char", kCharIds[g_char[p]], g_ini.c_str());
        WritePrivateProfileStringW(ps.c_str(), L"keyboard", dev[p].kb ? L"1" : L"0", g_ini.c_str());
        WritePrivateProfileStringW(ps.c_str(), L"pad", dev[p].pad.c_str(), g_ini.c_str());
        WritePrivateProfileStringW(ps.c_str(), L"padname", dev[p].padName.c_str(), g_ini.c_str());
        WritePrivateProfileStringW(ps.c_str(), L"device", nullptr, g_ini.c_str());   // old format
    }
    WritePrivateProfileStringW(L"players", L"count", std::to_wstring((int)g_numPlayers).c_str(), g_ini.c_str());
}

// ---------------------------------------------------------------- config sheet
// The mod can tell whether a sprite exists, so the setup is written as sprite
// names into CONFIG_SHEET.dat (KA3D/SPRT, big-endian, names without terminators;
// same layout as tools/render/spritedat.py): CFG_PLAYERS_<n>, CFG_P<i>_<ID>.
bool WriteConfigSheet() {
    std::vector<std::string> names;
    int n = g_numPlayers;
    names.push_back("CFG_PLAYERS_" + std::to_string(n));
    for (int p = 0; p < n; ++p) {
        std::string id;
        for (const wchar_t* c = kCharIds[g_char[p]]; *c; ++c) id += (char)*c;
        names.push_back("CFG_P" + std::to_string(p + 1) + "_" + id);
    }
    std::string body;
    auto u16 = [&](int v) { body += (char)((v >> 8) & 255); body += (char)(v & 255); };
    const std::string tex = "CONFIG_SHEET.png";
    u16(1); u16((int)tex.size()); body += tex;
    u16((int)names.size());
    for (auto& nm : names) { u16((int)nm.size()); body += nm; u16(0); u16(0); u16(4); u16(4); u16(2); u16(2); }
    auto be32 = [](uint32_t v) { std::string s(4, 0); s[0] = (char)(v >> 24); s[1] = (char)(v >> 16); s[2] = (char)(v >> 8); s[3] = (char)v; return s; };
    std::string sprt = "SPRT" + be32((uint32_t)body.size()) + body;
    std::string file = "KA3D" + be32((uint32_t)sprt.size()) + sprt;
    std::wstring path = g_gameDir + L"\\data\\images\\base\\CONFIG_SHEET.dat";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(f, file.data(), (DWORD)file.size(), &w, nullptr) && w == file.size();
    CloseHandle(f);
    return ok;
}

// The game loads four characters' sprite sheets through SLOT1..4_SHEET_1/2.dat
// (mod/loadlist_patch.lua): copy each player's character's .dat there (players
// always have four different characters, so unused slots are still distinct).
bool WriteSlotSheets() {
    std::wstring base = g_gameDir + L"\\data\\images\\base\\";
    std::wstring missing;
    for (int p = 0; p < MAXP; ++p)
        for (int n = 1; n <= 2; ++n) {
            std::wstring src = base + kCharIds[g_char[p]] + L"_SHEET_" + std::to_wstring(n) + L".dat";
            std::wstring dst = base + L"SLOT" + std::to_wstring(p + 1) + L"_SHEET_" + std::to_wstring(n) + L".dat";
            if (!CopyFileW(src.c_str(), dst.c_str(), FALSE) && p < g_numPlayers && missing.find(kCharNames[g_char[p]]) == std::wstring::npos)
                missing += std::wstring(L"\n- ") + kCharNames[g_char[p]];
        }
    if (missing.empty()) return true;
    MessageBoxW(g_wnd, (L"These characters' sprites aren't installed yet:" + missing +
                L"\n\nMake them with tools/render/make_sheet.py (and make_recolors.py for the recoloured characters), "
                L"or pick other characters.").c_str(), L"AB Mario", MB_ICONWARNING);
    return false;
}

// ---------------------------------------------------------------- output keys
bool g_down[MAXP][ACTION_COUNT] = {};   // worker thread only

void SendGameKey(int p, int a, bool down) {
    if (g_down[p][a] == down) return;
    g_down[p][a] = down;
    WORD vk = kGameVk[p][a];
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk == VK_SHIFT ? VK_LSHIFT : vk, MAPVK_VK_TO_VSC);
    bool ext = vk == VK_LEFT || vk == VK_RIGHT || vk == VK_DOWN;
    in.ki.dwFlags = (ext ? KEYEVENTF_EXTENDEDKEY : 0) | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof(in));
}

void ReleaseAll() { for (int p = 0; p < MAXP; ++p) for (int a = 0; a < ACTION_COUNT; ++a) SendGameKey(p, a, false); }

bool GameInFront() {
    DWORD pid = g_gamePid, fg = 0;
    if (!pid) return false;
    GetWindowThreadProcessId(GetForegroundWindow(), &fg);
    return fg == pid;
}

// ---------------------------------------------------------------- keyboard hook
HHOOK g_hook = nullptr;

bool IsManagedKey(int vk) {
    int n = g_numPlayers;
    for (int p = 0; p < n; ++p) for (int a = 0; a < ACTION_COUNT; ++a) if (kGameVk[p][a] == vk) return true;
    bool managed = false;
    EnterCriticalSection(&g_lock);
    for (int p = 0; p < n && !managed; ++p) {
        if (!g_dev[p].kb) continue;
        for (int a = 0; a < ACTION_COUNT && !managed; ++a)
            for (int k : g_bind[p].kb[a]) if (k == vk) { managed = true; break; }
    }
    LeaveCriticalSection(&g_lock);
    return managed;
}

LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto* k = (KBDLLHOOKSTRUCT*)lp;
        if (!(k->flags & LLKHF_INJECTED)) {
            int vk = NormalizeVk((int)k->vkCode);
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            if (vk < 256) g_kbHeld[vk] = down;
            if (g_capture == CAP_KEY && down) {
                EnterCriticalSection(&g_lock);
                auto& v = g_bind[g_edit].kb[g_captureAction];
                bool dup = false; for (int x : v) dup |= x == vk;
                if (!dup) v.push_back(vk);
                LeaveCriticalSection(&g_lock);
                g_capture = CAP_NONE;
                PostMessageW(g_wnd, WM_REFRESH, 1, 0);
                return 1;
            }
            // in levels the worker sends the game keys; menus get the keyboard untouched
            if (g_levelMode && GameInFront() && IsManagedKey(vk)) return 1;
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
}

// ---------------------------------------------------------------- worker
bool HeartbeatFresh() {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    std::wstring path = g_gameDir + L"\\data\\mario_state.lua";
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return false;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a, b;
    a.LowPart = fa.ftLastWriteTime.dwLowDateTime; a.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
    return b.QuadPart >= a.QuadPart && (b.QuadPart - a.QuadPart) < 15000000ULL;   // 1.5 s
}

void MouseButton(bool down) {
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &in, sizeof(in));
}

bool PadAction(const Bindings& b, const PadState& p, int a) {
    bool v = false;
    if (p.kind == 1) for (int x : b.xi[a]) v |= x < XI_COUNT && p.xi[x];
    if (p.kind == 2) for (int x : b.gen[a]) v |= x < 105 && p.gen[x];
    return v;
}

// Menu mode: any controller's move buttons glide the cursor (accelerating),
// jump clicks, pause sends Escape (back). Each pad uses its owner's bindings.
void MenuStep(const std::vector<Pad>& pads, double dt, bool& clickDown, double& heldFor) {
    bool l = false, r = false, u = false, d = false, jump = false, pause = false;
    EnterCriticalSection(&g_lock);
    for (auto& pad : pads) {
        const PadState& p = pad.st;
        int owner = 0;
        for (int q = 0; q < g_numPlayers; ++q) if (g_dev[q].pad == pad.id) { owner = q; break; }
        const Bindings& b = g_bind[owner];
        l |= p.stickL || PadAction(b, p, A_LEFT);
        r |= p.stickR || PadAction(b, p, A_RIGHT);
        d |= p.stickD || PadAction(b, p, A_DOWN);
        u |= p.stickU || p.xi[XI_DUP] || p.gen[POV_UP];
        jump |= PadAction(b, p, A_JUMP);
        pause |= PadAction(b, p, A_PAUSE);
    }
    LeaveCriticalSection(&g_lock);

    int dx = (r ? 1 : 0) - (l ? 1 : 0), dy = (d ? 1 : 0) - (u ? 1 : 0);
    if (dx || dy) {
        heldFor += dt;
        double speed = 450 + 1100 * std::min(1.0, heldFor / 0.6);     // px/s
        POINT pt;
        GetCursorPos(&pt);
        static double fx = 0, fy = 0;
        fx += dx * speed * dt; fy += dy * speed * dt;
        int mx = (int)fx, my = (int)fy;
        fx -= mx; fy -= my;
        pt.x += mx; pt.y += my;
        RECT rc;
        HWND w = GetForegroundWindow();
        if (GetClientRect(w, &rc)) {
            POINT tl = { rc.left, rc.top }, br = { rc.right - 1, rc.bottom - 1 };
            ClientToScreen(w, &tl); ClientToScreen(w, &br);
            pt.x = std::max(tl.x, std::min(br.x, pt.x));
            pt.y = std::max(tl.y, std::min(br.y, pt.y));
        }
        SetCursorPos(pt.x, pt.y);
    } else {
        heldFor = 0;
    }
    if (jump != clickDown) { MouseButton(jump); clickDown = jump; }
    for (int p = 0; p < MAXP; ++p) for (int a = 0; a < ACTION_COUNT; ++a) if (a != A_PAUSE) SendGameKey(p, a, false);
    for (int p = 1; p < MAXP; ++p) SendGameKey(p, A_PAUSE, false);
    SendGameKey(0, A_PAUSE, pause);
}

std::wstring PadSignature(const std::vector<Pad>& pads) {
    std::wstring s;
    for (auto& p : pads) s += p.id + L"=" + p.name + L";";
    return s;
}

DWORD WINAPI Worker(LPVOID) {
    std::vector<Pad> prev, pads;
    std::wstring lastSig;
    bool clickDown = false;
    double heldFor = 0;
    LARGE_INTEGER freq, last, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    DWORD nextBeatCheck = 0;
    while (!g_quit) {
        Sleep(4);
        QueryPerformanceCounter(&now);
        double dt = double(now.QuadPart - last.QuadPart) / freq.QuadPart;
        last = now;
        if (GetTickCount() >= nextBeatCheck) {
            nextBeatCheck = GetTickCount() + 200;
            bool lvl = HeartbeatFresh();
            if (lvl != g_levelMode) { g_levelMode = lvl; ReleaseAll(); PostMessageW(g_wnd, WM_REFRESH, 0, 0); }
        }
        PollPads(pads);
        std::wstring sig = PadSignature(pads);
        if (sig != lastSig) {                           // plugged/unplugged: update the lists
            lastSig = sig;
            EnterCriticalSection(&g_lock); g_pads = pads; LeaveCriticalSection(&g_lock);
            PostMessageW(g_wnd, WM_PADS_CHANGED, 0, 0);
        }

        if (g_capture == CAP_PAD) {                     // only the edited player's controller
            EnterCriticalSection(&g_lock); std::wstring want = g_dev[g_edit].pad; LeaveCriticalSection(&g_lock);
            for (auto& pad : pads) {
                if (!want.empty() && pad.id != want) continue;
                const PadState* old = FindPad(prev, pad.id);
                const PadState& p = pad.st;
                int got = -1; bool isXi = false;
                for (int b = 0; b < XI_COUNT && got < 0; ++b) if (p.xi[b] && !(old && old->xi[b])) { got = b; isXi = true; }
                for (int b = 1; b < 105 && got < 0; ++b) if (p.gen[b] && !(old && old->gen[b])) got = b;
                if (got >= 0) {
                    EnterCriticalSection(&g_lock);
                    auto& v = isXi ? g_bind[g_edit].xi[g_captureAction] : g_bind[g_edit].gen[g_captureAction];
                    bool dup = false; for (int x : v) dup |= x == got;
                    if (!dup) v.push_back(got);
                    LeaveCriticalSection(&g_lock);
                    g_capture = CAP_NONE;
                    PostMessageW(g_wnd, WM_REFRESH, 1, 0);
                    break;
                }
            }
        }
        prev = pads;

        if (!GameInFront() || g_capture != CAP_NONE) {
            ReleaseAll();
            if (clickDown) { MouseButton(false); clickDown = false; }
            continue;
        }
        if (!g_levelMode) { MenuStep(pads, dt, clickDown, heldFor); continue; }
        if (clickDown) { MouseButton(false); clickDown = false; }

        int n = g_numPlayers;
        bool pauseAny = false;
        for (int p = 0; p < MAXP; ++p) {
            bool want[ACTION_COUNT] = {};
            if (p < n) {
                EnterCriticalSection(&g_lock);
                PlayerDev dev = g_dev[p];
                const Bindings& b = g_bind[p];
                const PadState* ps = FindPad(pads, dev.pad);
                for (int a = 0; a < ACTION_COUNT; ++a) {
                    if (dev.kb) for (int k : b.kb[a]) want[a] |= k < 256 && g_kbHeld[k];
                    if (ps) want[a] |= PadAction(b, *ps, a);
                }
                LeaveCriticalSection(&g_lock);
                if (ps) { want[A_LEFT] |= ps->stickL; want[A_RIGHT] |= ps->stickR; want[A_DOWN] |= ps->stickD; }
            }
            pauseAny |= want[A_PAUSE];
            for (int a = 0; a < ACTION_COUNT; ++a) if (a != A_PAUSE) SendGameKey(p, a, want[a]);
        }
        SendGameKey(0, A_PAUSE, pauseAny);                 // Escape is shared
    }
    ReleaseAll();
    return 0;
}

// ---------------------------------------------------------------- game process
HANDLE g_game = nullptr;

BOOL CALLBACK FindGameWindow(HWND h, LPARAM lp) {
    wchar_t title[64];
    if (IsWindowVisible(h) && GetWindowTextW(h, title, 64) && wcsncmp(title, L"Angry Birds", 11) == 0) {
        GetWindowThreadProcessId(h, (DWORD*)lp);
        return FALSE;
    }
    return TRUE;
}

bool GameRunning() {
    if (g_game && WaitForSingleObject(g_game, 0) == WAIT_TIMEOUT) return true;
    if (g_game) { CloseHandle(g_game); g_game = nullptr; g_gamePid = 0; }
    DWORD pid = 0;
    EnumWindows(FindGameWindow, (LPARAM)&pid);
    if (pid && (g_game = OpenProcess(SYNCHRONIZE, FALSE, pid))) { g_gamePid = pid; return true; }
    return false;
}

void Play() {
    if (GameRunning()) {
        DWORD pid = g_gamePid;
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            DWORD p = 0; GetWindowThreadProcessId(h, &p);
            if (p == (DWORD)lp && IsWindowVisible(h)) { SetForegroundWindow(h); return FALSE; }
            return TRUE; }, (LPARAM)pid);
        return;
    }
    SaveSettings();
    if (!WriteConfigSheet())
        MessageBoxW(g_wnd, L"Could not write data\\images\\base\\CONFIG_SHEET.dat - the game will start "
                    L"with its previous player setup.", L"AB Mario", MB_ICONWARNING);
    if (!WriteSlotSheets()) return;
    std::wstring exe = g_gameDir + L"\\AngryBirds.exe";
    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        MessageBoxW(g_wnd, (L"Could not start " + exe).c_str(), L"AB Mario", MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hThread);
    g_game = pi.hProcess;
    g_gamePid = pi.dwProcessId;
}

// ---------------------------------------------------------------- online (Parsec)
// Online play = the host streams the game with Parsec; guests' controllers then
// appear here as Xbox controllers. "Play online" starts the game and Parsec, or
// opens Parsec's download page when it isn't installed.
std::wstring FindParsec() {
    const wchar_t* vars[] = { L"ProgramFiles", L"ProgramW6432", L"ProgramFiles(x86)", L"APPDATA", L"LOCALAPPDATA" };
    for (const wchar_t* v : vars) {
        wchar_t base[MAX_PATH];
        if (!GetEnvironmentVariableW(v, base, MAX_PATH)) continue;
        std::wstring exe = std::wstring(base) + L"\\Parsec\\parsecd.exe";
        if (GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) return exe;
    }
    return L"";
}

void PlayOnline(HWND h) {
    std::wstring parsec = FindParsec();
    if (parsec.empty()) {
        if (MessageBoxW(h, L"Online play uses Parsec (free), which isn't installed.\n\n"
                        L"Open the Parsec download page?", L"AB Mario - Play online", MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW(h, L"open", L"https://parsec.app/downloads", nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    std::wstring dir = parsec.substr(0, parsec.find_last_of(L'\\'));
    ShellExecuteW(h, L"open", parsec.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    MessageBoxW(h, L"Parsec is starting.\n\n"
                L"1. In Parsec, invite your friends (Share -> invite link) and let them join.\n"
                L"2. Turn on each friend's Gamepad permission.\n"
                L"3. Their controllers then appear here: set each friend's player to it under \"Plays with\".\n"
                L"4. Press Play.\n\n"
                L"Friends should use controllers - a guest's keyboard controls player 1.",
                L"AB Mario - Play online", MB_ICONINFORMATION);
}

// ---------------------------------------------------------------- updates
// "Check for updates" asks GitHub for the latest release of this project. If its
// version is newer than kVersion it downloads the release's files (only this
// project's own files - nothing from either game):
//   AB-Mario-Launcher.exe -> replaces this launcher (the running copy is renamed
//                            to "AB Mario.old.exe" and deleted on the next start)
//   mario_mod.lua         -> data\scripts_common\mario_mod.lua (the mod itself,
//                            loaded by the game's patched gamelogic)
// then shows the release notes and restarts the launcher.
const wchar_t* kVersion = L"1.14.0";
const wchar_t* kReleaseApi = L"https://api.github.com/repos/Vulpaxy/ab-mario-mod/releases/latest";

bool HttpGet(const std::wstring& url, std::string& out, std::wstring& err) {
    out.clear();
    URL_COMPONENTS uc = { sizeof(uc) };
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { err = L"bad URL"; return false; }
    std::wstring object = std::wstring(path) + extra;
    HINTERNET s = WinHttpOpen(L"AB-Mario-Launcher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"AB-Mario-Launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { err = L"could not start WinHTTP"; return false; }
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json, application/octet-stream\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
          && WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, len = sizeof(status);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(r, &avail) && avail) {
            size_t at = out.size();
            out.resize(at + avail);
            DWORD got = 0;
            if (!WinHttpReadData(r, &out[at], avail, &got)) break;
            out.resize(at + got);
        }
        ok = status == 200;
        if (!ok) err = L"server answered " + std::to_wstring(status);
    } else {
        err = L"no connection (error " + std::to_wstring(GetLastError()) + L")";
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

// the string value of "key" in a JSON text (first occurrence at or after 'from')
std::string JsonString(const std::string& j, const std::string& key, size_t from = 0, size_t* end = nullptr) {
    size_t k = j.find("\"" + key + "\"", from);
    if (k == std::string::npos) return "";
    size_t q = j.find('"', j.find(':', k + key.size() + 2));
    if (q == std::string::npos) return "";
    std::string v;
    size_t i = q + 1;
    for (; i < j.size() && j[i] != '"'; ++i) {
        if (j[i] != '\\' || i + 1 >= j.size()) { v += j[i]; continue; }
        char e = j[++i];
        if (e == 'n') v += '\n';
        else if (e == 'r') {}
        else if (e == 't') v += ' ';
        else if (e == 'u' && i + 4 < j.size()) {
            unsigned cp = (unsigned)strtoul(j.substr(i + 1, 4).c_str(), nullptr, 16);
            i += 4;
            if (cp < 0x80) v += (char)cp;
            else if (cp < 0x800) { v += (char)(0xC0 | (cp >> 6)); v += (char)(0x80 | (cp & 63)); }
            else { v += (char)(0xE0 | (cp >> 12)); v += (char)(0x80 | ((cp >> 6) & 63)); v += (char)(0x80 | (cp & 63)); }
        } else v += e;
    }
    if (end) *end = i;
    return v;
}

std::wstring Widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// "v1.2.10" -> {1,2,10}
std::vector<int> ParseVersion(const std::wstring& v) {
    std::vector<int> out;
    int cur = -1;
    for (wchar_t ch : v) {
        if (ch >= L'0' && ch <= L'9') cur = (cur < 0 ? 0 : cur * 10) + (ch - L'0');
        else if (cur >= 0) { out.push_back(cur); cur = -1; }
    }
    if (cur >= 0) out.push_back(cur);
    while (out.size() < 3) out.push_back(0);
    return out;
}

bool WriteWholeFile(const std::wstring& path, const std::string& data) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(f, data.data(), (DWORD)data.size(), &w, nullptr) && w == data.size();
    CloseHandle(f);
    return ok;
}

// markdown-ish release notes -> plain text for a message box
std::wstring PlainNotes(std::wstring s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'*' || s[i] == L'`') continue;
        if (s[i] == L'[') {                                  // [text](url) -> text
            size_t close = s.find(L"](", i);
            size_t paren = close == std::wstring::npos ? close : s.find(L')', close);
            if (paren != std::wstring::npos) { out += s.substr(i + 1, close - i - 1); i = paren; continue; }
        }
        if (s[i] == L'-' && (i == 0 || s[i - 1] == L'\n') && i + 1 < s.size() && s[i + 1] == L' ') { out += L"•"; continue; }
        out += s[i];
    }
    return out;
}

std::wstring SelfPath() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}

// After an update the previous launcher may still be closing for a moment, so
// keep trying to delete its renamed file for a few seconds in the background.
std::wstring g_oldLauncher;

// ---------------------------------------------------------------- bonus folders
// Optional characters come from fan mods that can't be shipped here. Next to the
// launcher there's one folder per mod (made if missing) whose README says where
// to get the mod and to unzip it into that folder; tools/render/make_sheet.py
// reads the mod's archives from there.
struct BonusFolder { const wchar_t* folder; const char* readme; };

const char* kWarioReadme =
    "Wario & Waluigi - optional bonus characters for AB Mario\r\n"
    "=======================================================\r\n"
    "\r\n"
    "This folder is empty on purpose. Wario and Waluigi come from a separate fan mod\r\n"
    "for New Super Mario Bros. Wii, which isn't included with AB Mario:\r\n"
    "\r\n"
    "  \"Wario & Waluigi over Yellow/Blue Toad\" by KTH\r\n"
    "  (with help from LJSTAR and Insidious_NX)\r\n"
    "  https://gamebanana.com/mods/250282\r\n"
    "\r\n"
    "1. Download kth_w_and_w_for_nsmbw_over_toads.zip from that page.\r\n"
    "2. Unzip it and put everything from it in THIS folder\r\n"
    "   (Kinopio.arc must end up in here; the other files can come along).\r\n"
    "3. Run the \"Bonus characters\" step from the AB Mario Mod README. It reads\r\n"
    "   the mod from this folder and makes Wario, Waluigi, Red Wario (coloured\r\n"
    "   like Mario) and Green Waluigi (coloured like Luigi).\r\n"
    "4. Restart AB Mario.exe - the four appear at the end of the character list.\r\n"
    "\r\n"
    "The mod belongs to its authors (license: CC BY-NC-ND 4.0). Please download it\r\n"
    "from its GameBanana page and don't re-upload it or what's made from it.\r\n";

const char* kRosalinaReadme =
    "Rosalina & Daisy - optional bonus characters for AB Mario\r\n"
    "========================================================\r\n"
    "\r\n"
    "This folder is empty on purpose. Rosalina and Daisy come from a separate fan\r\n"
    "mod for New Super Mario Bros. Wii, which isn't included with AB Mario:\r\n"
    "\r\n"
    "  \"Rosalina & Daisy for New & Newer SMBW\" by Acht05\r\n"
    "  (emblems by MikeSelcouth; based on StupidMarioBros1Fan's Peach & Daisy mod,\r\n"
    "  Penguin Suit concept by Kei, character-change code by mkwcat)\r\n"
    "  https://gamebanana.com/mods/671397\r\n"
    "\r\n"
    "1. Download the New SMBWii version (rosalina_and_daisy_for_newsmbw_...zip)\r\n"
    "   from that page - not the Newer SMBWii one.\r\n"
    "2. Unzip it and put everything from it in THIS folder (its Kinopio.arc and\r\n"
    "   P_rcha.arc must end up in here, in any subfolder; the rest can come along).\r\n"
    "3. Run the \"Bonus characters\" step from the AB Mario Mod README. It reads\r\n"
    "   the mod from this folder and makes Rosalina and Daisy, moving with the\r\n"
    "   mod's own animations.\r\n"
    "4. Restart AB Mario.exe - they appear at the end of the character list.\r\n"
    "\r\n"
    "The mod belongs to its authors (license: CC BY-NC-ND 4.0). Please download it\r\n"
    "from its GameBanana page and don't re-upload it or what's made from it.\r\n";

const char* kPeachReadme =
    "Peach - optional bonus character for AB Mario\r\n"
    "=============================================\r\n"
    "\r\n"
    "This folder is empty on purpose. Peach comes from a separate fan mod for New\r\n"
    "Super Mario Bros. Wii, which isn't included with AB Mario:\r\n"
    "\r\n"
    "  \"Peach & Daisy\" by StupidMarioBros1Fan (model edits, dress animations\r\n"
    "  and icons by StupidMarioBros1Fan)\r\n"
    "  Release video with the download link (use the NSMBW Version):\r\n"
    "  https://www.youtube.com/watch?v=w7DS45UM2og\r\n"
    "\r\n"
    "1. Download the NSMBW version from the link in that video's description.\r\n"
    "2. Unzip it and put everything from it in THIS folder (its Kinopio.arc and\r\n"
    "   P_rcha.arc, under File Path\\Object, must end up in here; the rest can\r\n"
    "   come along).\r\n"
    "3. Run the \"Bonus characters\" step from the AB Mario Mod README. It reads\r\n"
    "   the mod from this folder and makes Peach, moving with the mod's own\r\n"
    "   animations. (The mod's Daisy isn't used: Daisy comes from the\r\n"
    "   \"Rosalina and Daisy\" folder.)\r\n"
    "4. Restart AB Mario.exe - Peach appears at the end of the character list.\r\n"
    "\r\n"
    "The mod belongs to StupidMarioBros1Fan. Please download it from the author's\r\n"
    "own link and don't re-upload it or what's made from it.\r\n";

const char* kToadetteReadme =
    "Toadette - optional bonus character for AB Mario\r\n"
    "================================================\r\n"
    "\r\n"
    "This folder is empty on purpose. Toadette comes from a separate fan mod for\r\n"
    "New Super Mario Bros. Wii, which isn't included with AB Mario:\r\n"
    "\r\n"
    "  \"Toadette replaces Yellow Toad\" by Gary mame, an edit of Acht05's\r\n"
    "  \"Toad & Toadette for New & Newer SMBW\" (emblems by MikeSelcouth)\r\n"
    "  https://gamebanana.com/mods/715623\r\n"
    "\r\n"
    "1. Download toadette_replaces_yellow_toad_....rar from that page.\r\n"
    "2. Extract it (7-Zip, WinRAR or Windows' own \"Extract all\") and put\r\n"
    "   everything from it in THIS folder (its Kinopio.arc, under Object, must\r\n"
    "   end up in here; the rest can come along).\r\n"
    "3. Run the \"Bonus characters\" step from the AB Mario Mod README. It reads\r\n"
    "   the mod from this folder and makes Toadette (with Yellow Toad's voice,\r\n"
    "   as in the mod).\r\n"
    "4. Restart AB Mario.exe - Toadette appears at the end of the character list.\r\n"
    "\r\n"
    "The mod belongs to its authors (license: CC BY-NC-ND 4.0). Please download it\r\n"
    "from its GameBanana page and don't re-upload it or what's made from it.\r\n";

const BonusFolder kBonusFolders[] = {
    { L"Wario and Waluigi", kWarioReadme },
    { L"Rosalina and Daisy", kRosalinaReadme },
    { L"Peach", kPeachReadme },
    { L"Toadette", kToadetteReadme },
};

std::wstring BonusRoot() { return g_dir + L"\\Bonus Characters"; }

void EnsureBonusFolder() {
    CreateDirectoryW(BonusRoot().c_str(), nullptr);
    for (const BonusFolder& b : kBonusFolders) {               // older installs: folders on top
        std::wstring old = g_dir + L"\\" + b.folder, now = BonusRoot() + L"\\" + b.folder;
        if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(now.c_str()) == INVALID_FILE_ATTRIBUTES)
            MoveFileW(old.c_str(), now.c_str());
    }
    for (const BonusFolder& b : kBonusFolders) {
        std::wstring dir = BonusRoot() + L"\\" + b.folder;
        CreateDirectoryW(dir.c_str(), nullptr);             // fine if it already exists
        std::wstring readme = dir + L"\\README.txt";
        if (GetFileAttributesW(readme.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
        HANDLE f = CreateFileW(readme.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        DWORD w = 0;
        WriteFile(f, b.readme, (DWORD)strlen(b.readme), &w, nullptr);
        CloseHandle(f);
    }
}

void CleanupOldLauncher() {
    std::wstring self = SelfPath();
    g_oldLauncher = self.substr(0, self.find_last_of(L"\\/") + 1) + L"AB Mario.old.exe";
    if (GetFileAttributesW(g_oldLauncher.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    HANDLE t = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        for (int i = 0; i < 40; ++i) {
            if (DeleteFileW(g_oldLauncher.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) break;
            Sleep(250);
        }
        return 0;
    }, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

void CheckForUpdates(HWND h) {
    HCURSOR prevCur = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::string json;
    std::wstring err;
    if (!HttpGet(kReleaseApi, json, err)) {
        SetCursor(prevCur);
        MessageBoxW(h, (L"Couldn't check for updates: " + err + L".\n\nCheck your internet connection and try again.").c_str(),
                    L"AB Mario - Updates", MB_ICONWARNING);
        return;
    }
    std::wstring tag = Widen(JsonString(json, "tag_name"));
    std::wstring notes = PlainNotes(Widen(JsonString(json, "body")));
    if (tag.empty() || ParseVersion(tag) <= ParseVersion(kVersion)) {
        SetCursor(prevCur);
        MessageBoxW(h, (std::wstring(L"You're up to date (v") + kVersion + L").").c_str(), L"AB Mario - Updates", MB_ICONINFORMATION);
        return;
    }
    // the release's download links
    std::string exeUrl, modUrl;
    for (size_t at = 0;;) {
        size_t end = 0;
        std::string u = JsonString(json, "browser_download_url", at, &end);
        if (u.empty()) break;
        at = end;
        if (u.size() >= 22 && u.compare(u.size() - 22, 22, "/AB-Mario-Launcher.exe") == 0) exeUrl = u;
        if (u.size() >= 14 && u.compare(u.size() - 14, 14, "/mario_mod.lua") == 0) modUrl = u;
    }
    if (exeUrl.empty() && modUrl.empty()) {
        SetCursor(prevCur);
        MessageBoxW(h, (L"Version " + tag + L" is out, but it has no files to install.").c_str(), L"AB Mario - Updates", MB_ICONWARNING);
        return;
    }
    // download everything first, install only when both downloads worked
    std::string exeData, modData;
    if ((!exeUrl.empty() && !HttpGet(Widen(exeUrl), exeData, err)) || (!modUrl.empty() && !HttpGet(Widen(modUrl), modData, err))) {
        SetCursor(prevCur);
        MessageBoxW(h, (L"Downloading " + tag + L" failed: " + err + L".").c_str(), L"AB Mario - Updates", MB_ICONWARNING);
        return;
    }
    if (!exeData.empty() && exeData.compare(0, 2, "MZ") != 0) exeData.clear();      // not a program: skip it
    std::wstring dir = g_dir;
    std::wstring problems;
    if (!modData.empty()) {
        std::wstring mod = g_gameDir + L"\\data\\scripts_common\\mario_mod.lua", tmp = mod + L".new";
        if (!WriteWholeFile(tmp, modData) || !MoveFileExW(tmp.c_str(), mod.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp.c_str());
            problems += L"\n- couldn't write data\\scripts_common\\mario_mod.lua";
        }
    }
    bool newLauncher = false;
    std::wstring self = SelfPath();
    if (!exeData.empty()) {
        std::wstring tmp = dir + L"\\AB Mario.new.exe", old = dir + L"\\AB Mario.old.exe";
        DeleteFileW(old.c_str());
        if (WriteWholeFile(tmp, exeData) && MoveFileExW(self.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (MoveFileExW(tmp.c_str(), self.c_str(), MOVEFILE_REPLACE_EXISTING)) newLauncher = true;
            else { MoveFileExW(old.c_str(), self.c_str(), MOVEFILE_REPLACE_EXISTING); problems += L"\n- couldn't replace the launcher"; }
        } else {
            DeleteFileW(tmp.c_str());
            problems += L"\n- couldn't replace the launcher";
        }
    }
    SetCursor(prevCur);
    std::wstring msg = L"Updated to " + tag + L"!\n\nWhat's new:\n\n" + (notes.empty() ? L"(no notes)" : notes);
    if (!problems.empty()) msg += L"\n\nSome files couldn't be updated:" + problems;
    if (!modData.empty() && GameRunning()) msg += L"\n\nRestart the game to use the new mod.";
    if (newLauncher) msg += L"\n\nThe launcher will now restart.";
    MessageBoxW(h, msg.c_str(), L"AB Mario - Update installed", problems.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
    if (newLauncher) {
        std::wstring cmd = L"\"" + self + L"\"";
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi = {};
        if (CreateProcessW(self.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            DestroyWindow(h);
        }
    }
}

// ---------------------------------------------------------------- UI
enum { ID_PLAY = 900, ID_ONLINE = 904, ID_UPDATE = 905, ID_NOTES = 906, ID_RESET = 901, ID_COUNT = 902, ID_EDIT = 903,
       ID_CHAR = 910, ID_DEV = 920, ID_ROW = 1000 };   // char/dev: +player; rows: ID_ROW + a*10 + {0,1,2}
HWND g_bindText[ACTION_COUNT], g_bindHead, g_status;
HWND g_countBox, g_editBox, g_charBox[MAXP], g_devBox[MAXP], g_pLabel[MAXP];
HFONT g_font, g_boldFont;
const int TOP = 150;                       // header (title + characters) above the panel
const int OX = 14, OY = TOP + 10;       // controls sit inside the panel's card
const int TABLE_Y = 236 + OY;
const int WIN_W = 782 + 2 * OX;
const int WIN_H = TABLE_Y + 26 + ACTION_COUNT * 34 + 72;

// ---------------------------------------------------------------- theme
// Sky, clouds and hills behind a wooden panel; the chosen characters (loaded at
// runtime from the sprite sheets the tools generated in the game folder) stand
// on the panel next to a red bird. Buttons are owner-drawn.
using namespace Gdiplus;
const COLORREF kPanel = RGB(255, 246, 222);
const COLORREF kHeading = RGB(122, 64, 20);
HBRUSH g_panelBrush;
std::vector<HWND> g_headings;
Bitmap* g_charImg[CHAR_COUNT] = {};
Bitmap* g_birdImg = nullptr;
Bitmap *g_titleA, *g_titleB, *g_titleMario, *g_logoAB, *g_logoNSMBW;   // from tools/render/make_logo.py
HICON g_iconBig, g_iconSmall;                                          // from tools/render/make_icon.py

Bitmap* LoadPng(const wchar_t* name) {
    std::wstring path = g_gameDir + L"\\data\\images\\base\\" + name;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    Bitmap* b = new Bitmap(path.c_str());
    if (b->GetLastStatus() != Ok) { delete b; return nullptr; }
    return b;
}

std::string ReadWholeFile(const std::wstring& path) {
    std::string d;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return d;
    d.resize(GetFileSize(f, nullptr));
    DWORD got = 0;
    if (!d.empty()) ReadFile(f, &d[0], (DWORD)d.size(), &got, nullptr);
    d.resize(got);
    CloseHandle(f);
    return d;
}

// a sprite's rectangle in one of the game's sprite sheet files (.dat, KA3D/SPRT:
// big-endian u16 fields, names without terminators)
bool FindSpriteRect(const std::wstring& datPath, const std::string& want, int& rx, int& ry, int& rw, int& rh) {
    std::string d = ReadWholeFile(datPath);
    auto u16 = [&](size_t at) { return at + 1 < d.size() ? ((unsigned char)d[at] << 8) | (unsigned char)d[at + 1] : 0; };
    if (d.size() <= 20 || d.compare(0, 4, "KA3D") != 0 || d.compare(8, 4, "SPRT") != 0) return false;
    size_t p = 16;
    int tex = u16(p); p += 2;
    for (int t = 0; t < tex; ++t) p += 2 + u16(p);
    int n = u16(p); p += 2;
    for (int i = 0; i < n && p < d.size(); ++i) {
        int len = u16(p);
        std::string nm = d.substr(p + 2, len);
        p += 2 + len;
        if (nm == want) { rx = u16(p); ry = u16(p + 2); rw = u16(p + 4); rh = u16(p + 6); return true; }
        p += 12;
    }
    return false;
}

// One sprite from a game texture in PVR v3 format (uncompressed RGBA4444 or
// RGBA8888, as the PC version's sheets are), e.g. the red bird.
Bitmap* LoadPvrSprite(const std::wstring& sheet, const std::string& name) {
    int rx, ry, rw, rh;
    if (!FindSpriteRect(sheet + L".dat", name, rx, ry, rw, rh) || rw <= 0 || rh <= 0) return nullptr;
    std::string d = ReadWholeFile(sheet + L".pvr");
    if (d.size() < 52 || d.compare(0, 4, "PVR\x03") != 0) return nullptr;
    auto u32 = [&](size_t at) { UINT32 v; memcpy(&v, &d[at], 4); return v; };
    bool b4444 = d.compare(8, 8, std::string("rgba\x04\x04\x04\x04", 8)) == 0;
    bool b8888 = d.compare(8, 8, std::string("rgba\x08\x08\x08\x08", 8)) == 0;
    if (!b4444 && !b8888) return nullptr;
    int h = (int)u32(24), w = (int)u32(28), bpp = b4444 ? 2 : 4;
    size_t data = 52 + u32(48);
    if (rx + rw > w || ry + rh > h || d.size() < data + (size_t)w * h * bpp) return nullptr;
    Bitmap* out = new Bitmap(rw, rh, PixelFormat32bppARGB);
    Rect orc(0, 0, rw, rh);
    BitmapData od;
    if (out->LockBits(&orc, ImageLockModeWrite, PixelFormat32bppARGB, &od) != Ok) { delete out; return nullptr; }
    for (int y = 0; y < rh; ++y) {
        UINT32* row = (UINT32*)((BYTE*)od.Scan0 + y * od.Stride);
        for (int x = 0; x < rw; ++x) {
            const unsigned char* s = (const unsigned char*)&d[data + ((size_t)(ry + y) * w + rx + x) * bpp];
            UINT32 r, g, b, a;
            if (b4444) { unsigned v = s[0] | (s[1] << 8); r = ((v >> 12) & 15) * 17; g = ((v >> 8) & 15) * 17; b = ((v >> 4) & 15) * 17; a = (v & 15) * 17; }
            else { r = s[0]; g = s[1]; b = s[2]; a = s[3]; }
            row[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    out->UnlockBits(&od);
    return out;
}

// <ID>_IDLE_R_0 from data/images/base/<ID>_SHEET_1.{dat,png}, cropped to its
// visible pixels. The sheet PNGs hold premultiplied alpha, so the pixels are
// copied unchanged into a premultiplied bitmap.
Bitmap* LoadIdleFrame(int c) {
    std::wstring id = kCharIds[c];
    std::wstring base = g_gameDir + L"\\data\\images\\base\\" + id + L"_SHEET_1";
    int rx = 0, ry = 0, rw = 144, rh = 192;
    std::string want;
    for (wchar_t ch : id) want += (char)ch;
    FindSpriteRect(base + L".dat", want + "_IDLE_R_0", rx, ry, rw, rh);
    Bitmap src((base + L".png").c_str());
    if (src.GetLastStatus() != Ok || rx + rw > (int)src.GetWidth() || ry + rh > (int)src.GetHeight()) return nullptr;
    Rect r(rx, ry, rw, rh);
    BitmapData bd;
    if (src.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &bd) != Ok) return nullptr;
    int x0 = rw, y0 = rh, x1 = -1, y1 = -1;
    for (int y = 0; y < rh; ++y) {
        const UINT32* row = (const UINT32*)((const BYTE*)bd.Scan0 + y * bd.Stride);
        for (int x = 0; x < rw; ++x)
            if (row[x] >> 24) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    }
    Bitmap* out = nullptr;
    if (x1 >= 0) {
        int w = x1 - x0 + 1, h = y1 - y0 + 1;
        out = new Bitmap(w, h, PixelFormat32bppPARGB);
        Rect orc(0, 0, w, h);
        BitmapData od;
        if (out->LockBits(&orc, ImageLockModeWrite, PixelFormat32bppPARGB, &od) == Ok) {
            for (int y = 0; y < h; ++y)
                memcpy((BYTE*)od.Scan0 + y * od.Stride, (const BYTE*)bd.Scan0 + (y0 + y) * bd.Stride + x0 * 4, w * 4);
            out->UnlockBits(&od);
        }
    }
    src.UnlockBits(&bd);
    return out;
}

void RoundRectPath(GraphicsPath& p, REAL x, REAL y, REAL w, REAL h, REAL r) {
    REAL d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

void DrawCloud(Graphics& g, REAL x, REAL y, REAL s) {
    SolidBrush b(Color(235, 255, 255, 255));
    g.FillEllipse(&b, x, y + 10 * s, 40 * s, 24 * s);
    g.FillEllipse(&b, x + 14 * s, y, 34 * s, 30 * s);
    g.FillEllipse(&b, x + 34 * s, y + 8 * s, 34 * s, 24 * s);
    g.FillRectangle(&b, x + 14 * s, y + 18 * s, 40 * s, 16 * s);
}

// a round red bird: body, belly, tail, crest, angry brows, beak
void DrawRedBird(Graphics& g, REAL cx, REAL cy, REAL r) {
    SolidBrush black(Color(255, 30, 20, 20));
    g.FillRectangle(&black, cx - r - r * 0.45f, cy - r * 0.05f, r * 0.6f, r * 0.16f);      // tail
    g.FillRectangle(&black, cx - r - r * 0.4f, cy + r * 0.18f, r * 0.55f, r * 0.14f);
    SolidBrush crest(Color(255, 200, 24, 30));
    g.FillEllipse(&crest, cx - r * 0.15f, cy - r * 1.32f, r * 0.34f, r * 0.55f);
    g.FillEllipse(&crest, cx + r * 0.1f, cy - r * 1.22f, r * 0.3f, r * 0.45f);
    LinearGradientBrush body(PointF(cx, cy - r), PointF(cx, cy + r), Color(255, 238, 52, 44), Color(255, 186, 18, 24));
    g.FillEllipse(&body, cx - r, cy - r, r * 2, r * 2);
    Pen edge(Color(255, 110, 10, 14), 2);
    g.DrawEllipse(&edge, cx - r, cy - r, r * 2, r * 2);
    SolidBrush belly(Color(255, 246, 226, 196));
    g.FillEllipse(&belly, cx - r * 0.55f, cy + r * 0.25f, r * 1.25f, r * 0.7f);
    SolidBrush white(Color(255, 255, 255, 255));
    g.FillEllipse(&white, cx + r * 0.05f, cy - r * 0.35f, r * 0.42f, r * 0.42f);
    g.FillEllipse(&white, cx + r * 0.45f, cy - r * 0.3f, r * 0.38f, r * 0.38f);
    g.FillEllipse(&black, cx + r * 0.22f, cy - r * 0.2f, r * 0.15f, r * 0.15f);
    g.FillEllipse(&black, cx + r * 0.6f, cy - r * 0.17f, r * 0.14f, r * 0.14f);
    Pen brow(Color(255, 30, 20, 20), r * 0.2f);
    brow.SetStartCap(LineCapRound); brow.SetEndCap(LineCapRound);
    g.DrawLine(&brow, cx - r * 0.02f, cy - r * 0.55f, cx + r * 0.48f, cy - r * 0.32f);
    g.DrawLine(&brow, cx + r * 0.88f, cy - r * 0.5f, cx + r * 0.56f, cy - r * 0.3f);
    PointF beak[3] = { PointF(cx + r * 0.32f, cy + r * 0.05f), PointF(cx + r * 1.12f, cy + r * 0.2f), PointF(cx + r * 0.36f, cy + r * 0.42f) };
    SolidBrush yellow(Color(255, 252, 186, 30));
    g.FillPolygon(&yellow, beak, 3);
    Pen beakEdge(Color(255, 160, 90, 10), 1.2f);
    g.DrawPolygon(&beakEdge, beak, 3);
}

// a "?" block
void DrawQBlock(Graphics& g, REAL x, REAL y, REAL s) {
    GraphicsPath p; RoundRectPath(p, x, y, s, s, s * 0.12f);
    LinearGradientBrush fill(PointF(x, y), PointF(x, y + s), Color(255, 255, 206, 60), Color(255, 232, 150, 10));
    g.FillPath(&fill, &p);
    Pen edge(Color(255, 120, 60, 10), 2.5f);
    g.DrawPath(&edge, &p);
    SolidBrush rivet(Color(255, 150, 80, 10));
    REAL m = s * 0.12f, d = s * 0.09f;
    g.FillEllipse(&rivet, x + m, y + m, d, d); g.FillEllipse(&rivet, x + s - m - d, y + m, d, d);
    g.FillEllipse(&rivet, x + m, y + s - m - d, d, d); g.FillEllipse(&rivet, x + s - m - d, y + s - m - d, d, d);
    FontFamily ff(L"Arial Black");
    GraphicsPath q;
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
    q.AddString(L"?", -1, &ff, FontStyleRegular, s * 0.72f, RectF(x, y + s * 0.04f, s, s), &sf);
    Matrix sh; sh.Translate(2, 2);
    GraphicsPath q2; q2.AddPath(&q, FALSE); q2.Transform(&sh);
    SolidBrush shadow(Color(255, 150, 80, 10)), white(Color(255, 255, 255, 255));
    g.FillPath(&shadow, &q2);
    g.FillPath(&white, &q);
}

void PaintBackground(Graphics& g, int W, int H) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    LinearGradientBrush sky(PointF(0, 0), PointF(0, (REAL)H), Color(255, 74, 168, 238), Color(255, 182, 230, 255));
    g.FillRectangle(&sky, 0, 0, W, H);
    DrawCloud(g, 330, 10, 0.8f);
    DrawCloud(g, 610, 4, 0.6f);
    DrawCloud(g, 720, 40, 0.5f);
    // hills peeking out behind the panel
    SolidBrush hill1(Color(255, 76, 176, 64)), hill2(Color(255, 54, 150, 50));
    Pen hillEdge(Color(255, 30, 90, 30), 2);
    g.FillEllipse(&hill2, 250.0f, TOP - 50.0f, 200.0f, 140.0f); g.DrawEllipse(&hillEdge, 250.0f, TOP - 50.0f, 200.0f, 140.0f);
    g.FillEllipse(&hill1, 360.0f, TOP - 34.0f, 160.0f, 120.0f); g.DrawEllipse(&hillEdge, 360.0f, TOP - 34.0f, 160.0f, 120.0f);
    g.FillEllipse(&hill2, -40.0f, TOP - 30.0f, 180.0f, 110.0f); g.DrawEllipse(&hillEdge, -40.0f, TOP - 30.0f, 180.0f, 110.0f);

    // title: the A and B of the Angry Birds logo + MARIO from the NSMBW logo, and
    // both whole logos under it (made from the user's games by
    // tools/render/make_logo.py); drawn lettering if those files aren't there
    FontFamily black(L"Arial Black");
    REAL logoRight = 20;
    if (g_titleA && g_titleB && g_titleMario) {
        const REAL th = 82, k = th / g_titleA->GetHeight();
        REAL x = 14, base = 6 + th;
        auto put = [&](Bitmap* b, REAL gap) {
            REAL w = b->GetWidth() * k, h = b->GetHeight() * k;
            g.DrawImage(b, RectF(x, base - h, w, h));
            x += w + gap;
        };
        put(g_titleA, -2);
        put(g_titleB, 10);
        REAL mk = th * 0.92f / g_titleMario->GetHeight();
        REAL mw = g_titleMario->GetWidth() * mk, mh = g_titleMario->GetHeight() * mk;
        g.DrawImage(g_titleMario, RectF(x, base - mh + 2, mw, mh));
    } else {
        GraphicsPath title;
        title.AddString(L"AB MARIO", -1, &black, FontStyleRegular, 50, PointF(14, 4), nullptr);
        Pen outer(Color(255, 40, 16, 8), 11), inner(Color(255, 255, 255, 255), 6);
        outer.SetLineJoin(LineJoinRound); inner.SetLineJoin(LineJoinRound);
        g.DrawPath(&outer, &title);
        g.DrawPath(&inner, &title);
        LinearGradientBrush red(PointF(0, 14), PointF(0, 66), Color(255, 255, 70, 56), Color(255, 196, 16, 20));
        g.FillPath(&red, &title);
    }
    if (g_logoAB && g_logoNSMBW) {
        REAL y = 96;
        REAL abH = 34, abW = g_logoAB->GetWidth() * abH / g_logoAB->GetHeight();
        g.DrawImage(g_logoAB, RectF(18, y + 6, abW, abH));
        GraphicsPath times;
        times.AddString(L"×", -1, &black, FontStyleRegular, 22, PointF(18 + abW + 6, y + 6), nullptr);
        Pen te(Color(255, 40, 16, 8), 4); te.SetLineJoin(LineJoinRound);
        g.DrawPath(&te, &times);
        SolidBrush tw(Color(255, 255, 255, 255));
        g.FillPath(&tw, &times);
        REAL nH = 48, nW = g_logoNSMBW->GetWidth() * nH / g_logoNSMBW->GetHeight();
        g.DrawImage(g_logoNSMBW, RectF(18 + abW + 34, y - 1, nW, nH));
        logoRight = 18 + abW + 34 + nW;
    } else {
        GraphicsPath sub;
        sub.AddString(L"ANGRY BIRDS  ×  SUPER MARIO", -1, &black, FontStyleRegular, 15, PointF(20, 104), nullptr);
        Pen subEdge(Color(255, 40, 16, 8), 4); subEdge.SetLineJoin(LineJoinRound);
        g.DrawPath(&subEdge, &sub);
        SolidBrush yellow(Color(255, 255, 212, 40));
        g.FillPath(&yellow, &sub);
        logoRight = 300;
    }
    {
        FontFamily ui(L"Segoe UI");
        Font vf(&ui, 11, FontStyleBold, UnitPixel);
        SolidBrush vs(Color(150, 0, 30, 60)), vb(Color(255, 255, 255, 255));
        std::wstring v = std::wstring(L"v") + kVersion;
        g.DrawString(v.c_str(), -1, &vf, PointF(logoRight + 9, TOP - 23), &vs);
        g.DrawString(v.c_str(), -1, &vf, PointF(logoRight + 8, TOP - 24), &vb);
    }

    // wooden panel
    REAL px = 8, py = (REAL)TOP, pw = (REAL)W - 16, ph = (REAL)H - TOP - 8;
    GraphicsPath shadowP; RoundRectPath(shadowP, px + 3, py + 5, pw, ph, 14);
    SolidBrush shadow(Color(70, 0, 0, 0));
    g.FillPath(&shadow, &shadowP);
    GraphicsPath wood; RoundRectPath(wood, px, py, pw, ph, 14);
    LinearGradientBrush woodB(PointF(0, py), PointF(0, py + ph), Color(255, 176, 112, 52), Color(255, 120, 70, 28));
    g.FillPath(&woodB, &wood);
    Pen grain(Color(60, 70, 34, 8), 1);
    for (REAL y = py + 3; y < py + 9; y += 3) g.DrawLine(&grain, px + 12, y, px + pw - 12, y);
    Pen woodEdge(Color(255, 84, 46, 14), 2.5f);
    g.DrawPath(&woodEdge, &wood);
    GraphicsPath card; RoundRectPath(card, px + 8, py + 10, pw - 16, ph - 18, 9);
    SolidBrush cardB(Color(255, GetRValue(kPanel), GetGValue(kPanel), GetBValue(kPanel)));
    g.FillPath(&cardB, &card);
    Pen cardEdge(Color(255, 214, 180, 120), 1.5f);
    g.DrawPath(&cardEdge, &card);
    // divider between the players and the controls
    Pen div(Color(255, 226, 196, 140), 2);
    g.DrawLine(&div, px + 24, (REAL)OY + 192, px + pw - 24, (REAL)OY + 192);

    // the line-up: a "?" block, a red bird and each player's character on the plank
    DrawQBlock(g, 452, 14, 36);
    if (g_birdImg) {                     // the game's own red bird, if it could be read
        REAL bw = 44, bh = bw * g_birdImg->GetHeight() / g_birdImg->GetWidth();
        g.DrawImage(g_birdImg, RectF(482 - bw / 2, py + 3 - bh, bw, bh));
    } else {
        DrawRedBird(g, 482, py - 17, 17);
    }
    int n = g_numPlayers;
    REAL x = (REAL)W - 26;
    const REAL scale = 0.82f;
    for (int p = n - 1; p >= 0; --p) {
        Bitmap* img = g_charImg[g_char[p]];
        if (!img) continue;
        REAL w = img->GetWidth() * scale, h = img->GetHeight() * scale;
        x -= std::max(w, 52.0f) + 8;
        REAL cx = x + std::max(w, 52.0f) / 2;
        SolidBrush foot(Color(60, 0, 0, 0));
        g.FillEllipse(&foot, cx - w * 0.4f, py - 3, w * 0.8f, 6.0f);
        g.DrawImage(img, RectF(cx - w / 2, py + 2 - h, w, h));
        GraphicsPath tag;
        std::wstring t = L"P" + std::to_wstring(p + 1);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
        tag.AddString(t.c_str(), -1, &black, FontStyleRegular, 13, RectF(cx - 20, py - h - 18, 40, 18), &sf);
        Pen tagEdge(Color(255, 40, 16, 8), 3.5f); tagEdge.SetLineJoin(LineJoinRound);
        g.DrawPath(&tagEdge, &tag);
        SolidBrush tagFill(Color(255, 255, 255, 255));
        g.FillPath(&tagFill, &tag);
    }
}

// Owner-drawn buttons: Play = green, Play online = blue, Reset = wood,
// "+ Key"/"+ Pad" = "?"-block yellow, Clear = grey.
void DrawButton(const DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    RECT rc = d->rcItem;
    REAL w = (REAL)(rc.right - rc.left), h = (REAL)(rc.bottom - rc.top);
    bool down = (d->itemState & ODS_SELECTED) != 0, focus = (d->itemState & ODS_FOCUS) != 0;
    Color top, bot, edge, text;
    bool darkText = false;
    if (id == ID_PLAY)        { top = Color(255, 110, 214, 80);  bot = Color(255, 40, 150, 40);  edge = Color(255, 20, 90, 20); }
    else if (id == ID_NOTES)  { top = Color(255, 255, 140, 120); bot = Color(255, 214, 48, 40);  edge = Color(255, 120, 16, 14); }
    else if (id == ID_UPDATE) { top = Color(255, 196, 132, 70);  bot = Color(255, 140, 86, 36);  edge = Color(255, 84, 46, 14); }
    else if (id == ID_ONLINE) { top = Color(255, 92, 170, 255);  bot = Color(255, 30, 100, 220); edge = Color(255, 16, 56, 140); }
    else if (id == ID_RESET)  { top = Color(255, 196, 132, 70);  bot = Color(255, 140, 86, 36);  edge = Color(255, 84, 46, 14); }
    else if (id >= ID_ROW && (id - ID_ROW) % 10 == 2)
                              { top = Color(255, 236, 228, 214); bot = Color(255, 200, 190, 172); edge = Color(255, 130, 116, 96); darkText = true; }
    else                      { top = Color(255, 255, 214, 70);  bot = Color(255, 236, 160, 16); edge = Color(255, 140, 76, 10);  darkText = true; }

    HDC mem = CreateCompatibleDC(d->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d->hDC, (int)w, (int)h);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.Clear(Color(255, GetRValue(kPanel), GetGValue(kPanel), GetBValue(kPanel)));
        REAL r = std::min(10.0f, h / 3), off = down ? 2.0f : 0.0f;
        GraphicsPath base; RoundRectPath(base, 1, 3, w - 3, h - 5, r);
        SolidBrush baseB(edge);
        g.FillPath(&baseB, &base);
        GraphicsPath body; RoundRectPath(body, 1, 1 + off, w - 3, h - 6, r);
        LinearGradientBrush fill(PointF(0, off), PointF(0, h - 4 + off), top, bot);
        g.FillPath(&fill, &body);
        Pen pen(edge, 1.5f);
        g.DrawPath(&pen, &body);
        GraphicsPath shine; RoundRectPath(shine, 4, 3 + off, w - 9, (h - 6) * 0.42f, r * 0.7f);
        SolidBrush shineB(Color(70, 255, 255, 255));
        g.FillPath(&shineB, &shine);
        if (focus) {
            Pen fp(Color(160, 255, 255, 255), 1.2f); fp.SetDashStyle(DashStyleDot);
            GraphicsPath fr; RoundRectPath(fr, 4, 4 + off, w - 9, h - 12, r * 0.7f);
            g.DrawPath(&fp, &fr);
        }
        wchar_t label[64] = {};
        GetWindowTextW(d->hwndItem, label, 64);
        bool big = id == ID_PLAY || id == ID_ONLINE || id == ID_RESET || id == ID_UPDATE || id == ID_NOTES;
        FontFamily ff(big ? L"Arial Black" : L"Segoe UI");
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        RectF tr(0, off - 1, w - 1, h - 4);
        GraphicsPath tp;
        tp.AddString(label, -1, &ff, big ? FontStyleRegular : FontStyleBold, id == ID_PLAY ? 17.0f : big ? 13.0f : 13.0f, tr, &sf);
        if (darkText) {
            SolidBrush tb(Color(255, 90, 44, 8));
            g.FillPath(&tb, &tp);
        } else {
            Pen te(edge, 3); te.SetLineJoin(LineJoinRound);
            g.DrawPath(&te, &tp);
            SolidBrush tb(Color(255, 255, 255, 255));
            g.FillPath(&tb, &tp);
        }
    }
    BitBlt(d->hDC, rc.left, rc.top, (int)w, (int)h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// device list entries for the "Plays with" boxes (same for every player)
struct DevOption { bool kb; std::wstring pad, name; };
std::vector<DevOption> g_devOptions[MAXP];

std::wstring KeyName(int vk) {
    switch (vk) {
        case VK_SHIFT: return L"Shift";   case VK_CONTROL: return L"Ctrl";  case VK_MENU: return L"Alt";
        case VK_SPACE: return L"Space";   case VK_ESCAPE: return L"Esc";
        case VK_LEFT: return L"Left";     case VK_RIGHT: return L"Right";
        case VK_UP: return L"Up";         case VK_DOWN: return L"Down";
    }
    wchar_t buf[64] = {};
    LONG sc = (LONG)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16;
    if (GetKeyNameTextW(sc, buf, 64)) return buf;
    return L"VK" + std::to_wstring(vk);
}

std::wstring ButtonName(int id, bool xi) {
    if (xi) return id < XI_COUNT ? kXiName[id] : L"?";
    switch (id) { case POV_UP: return L"Hat Up"; case POV_RIGHT: return L"Hat Right";
                  case POV_DOWN: return L"Hat Down"; case POV_LEFT: return L"Hat Left"; }
    return L"Btn " + std::to_wstring(id);
}

// Rebuild player p's device list from the connected controllers, keeping their
// current choice (shown as "not connected" when that pad is unplugged).
void FillDeviceBox(int p) {
    EnterCriticalSection(&g_lock);
    std::vector<Pad> pads = g_pads;
    PlayerDev cur = g_dev[p];
    LeaveCriticalSection(&g_lock);
    auto& opts = g_devOptions[p];
    opts.clear();
    opts.push_back({ true, L"", L"Keyboard" });
    bool curFound = cur.pad.empty();
    for (auto& pad : pads) {
        opts.push_back({ false, pad.id, pad.name });
        curFound |= pad.id == cur.pad;
    }
    if (!curFound) {
        std::wstring nm = (cur.padName.empty() ? std::wstring(L"Controller") : cur.padName) + L" (not connected)";
        opts.push_back({ false, cur.pad, nm });
    }
    SendMessageW(g_devBox[p], CB_RESETCONTENT, 0, 0);
    int sel = 0;
    for (size_t i = 0; i < opts.size(); ++i) {
        SendMessageW(g_devBox[p], CB_ADDSTRING, 0, (LPARAM)opts[i].name.c_str());
        if (opts[i].kb == cur.kb && opts[i].pad == cur.pad) sel = (int)i;
    }
    SendMessageW(g_devBox[p], CB_SETCURSEL, sel, 0);
}

// the characters the boxes list (optional ones only when installed), in order
std::vector<int> g_charList;

int CharListIndex(int c) {
    for (size_t i = 0; i < g_charList.size(); ++i) if (g_charList[i] == c) return (int)i;
    return 0;
}

void RefreshPlayers() {
    int n = g_numPlayers;
    if (g_wnd) InvalidateRect(g_wnd, nullptr, FALSE);
    for (int p = 0; p < MAXP; ++p) {
        bool on = p < n;
        EnableWindow(g_charBox[p], on); EnableWindow(g_devBox[p], on); EnableWindow(g_pLabel[p], on);
        SendMessageW(g_charBox[p], CB_SETCURSEL, CharListIndex(g_char[p]), 0);
        FillDeviceBox(p);
    }
    SendMessageW(g_editBox, CB_RESETCONTENT, 0, 0);
    for (int p = 0; p < n; ++p)
        SendMessageW(g_editBox, CB_ADDSTRING, 0, (LPARAM)(L"Player " + std::to_wstring(p + 1) + L" (" +
                     kCharNames[g_char[p]] + L")").c_str());
    if (g_edit >= n) g_edit = 0;
    SendMessageW(g_editBox, CB_SETCURSEL, g_edit, 0);
}

// which button names to show for player p: their pad's kind (XInput if none)
bool ShowXi(int p) {
    EnterCriticalSection(&g_lock);
    bool xi = true;
    for (auto& pad : g_pads) if (pad.id == g_dev[p].pad) xi = pad.st.kind != 2;
    if (g_dev[p].pad.rfind(L"joy:", 0) == 0) xi = false;
    LeaveCriticalSection(&g_lock);
    return xi;
}

void Refresh() {
    int ep = g_edit;
    EnterCriticalSection(&g_lock);
    Bindings b = g_bind[ep];
    size_t padCount = g_pads.size();
    LeaveCriticalSection(&g_lock);
    bool xi = ShowXi(ep);
    EnterCriticalSection(&g_lock);
    PlayerDev dev = g_dev[ep];
    LeaveCriticalSection(&g_lock);
    // one column: the keys or the controller buttons, whichever the player uses
    SetWindowTextW(g_bindHead, dev.kb ? L"Keyboard" : (dev.padName.empty() ? L"Controller" : dev.padName.c_str()));
    for (int a = 0; a < ACTION_COUNT; ++a) {
        std::wstring t;
        if (dev.kb) {
            for (int vk : b.kb[a]) t += (t.empty() ? L"" : L", ") + KeyName(vk);
        } else {
            for (int id : (xi ? b.xi[a] : b.gen[a])) t += (t.empty() ? L"" : L", ") + ButtonName(id, xi);
            if (a <= A_DOWN) t += t.empty() ? L"Left stick" : L", left stick";
        }
        SetWindowTextW(g_bindText[a], t.empty() ? L"(none)" : t.c_str());
    }
    std::wstring s;
    std::wstring left = std::to_wstring((kCaptureMs - std::min<DWORD>(kCaptureMs, GetTickCount() - g_captureStart)) / 1000 + 1);
    if (g_capture == CAP_KEY)
        s = L"Player " + std::to_wstring(ep + 1) + L": press a key for " + kActionName[g_captureAction] + L"  (cancels in " + left + L"s)";
    else if (g_capture == CAP_PAD)
        s = L"Player " + std::to_wstring(ep + 1) + L": press a button on their controller for " + kActionName[g_captureAction] + L"  (cancels in " + left + L"s)";
    else {
        s = padCount ? std::to_wstring(padCount) + L" controller" + (padCount > 1 ? L"s" : L"") + L" connected"
                     : L"No controllers detected";
        s += !GameRunning() ? L"   |   Game not running"
             : g_levelMode ? L"   |   In a level" : L"   |   Menus: controllers move the cursor, jump clicks";
    }
    SetWindowTextW(g_status, s.c_str());
}

HWND MakeCtl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

HWND MakeCombo(HWND h, int x, int y, int w, int id, const wchar_t* const* items, int n) {
    HWND c = MakeCtl(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x, y, w, 300, id);
    for (int i = 0; i < n; ++i) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)items[i]);
    return c;
}

// Pick character c for player p; whoever already has it gets p's old character.
void SetCharacter(int p, int c) {
    int old = g_char[p];
    for (int q = 0; q < MAXP; ++q) if (q != p && g_char[q] == c) g_char[q] = old;
    g_char[p] = c;
}

void SettingsChanged(HWND h) {
    SaveSettings();
    RefreshPlayers();
    Refresh();
    if (GameRunning())
        MessageBoxW(h, L"Player and character changes take effect the next time the game starts "
                    L"(close it and press Play).", L"AB Mario", MB_ICONINFORMATION);
}

// ---------------------------------------------------------------- what's new
// "What's new" lists every release on GitHub, newest first, with its notes (the
// same text the updater shows), in a small scrolling window.
const wchar_t* kReleasesApi = L"https://api.github.com/repos/Vulpaxy/ab-mario-mod/releases?per_page=100";
HWND g_notesWnd = nullptr;

std::wstring CrLf(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) { if (c == L'\n') out += L"\r\n"; else if (c != L'\r') out += c; }
    return out;
}

std::wstring ReleaseHistoryText() {
    std::string json;
    std::wstring err;
    if (!HttpGet(kReleasesApi, json, err))
        return L"Couldn't load the update history: " + err + L".\r\n\r\nCheck your internet connection and try again.";
    std::wstring text;
    auto mine = ParseVersion(kVersion);
    for (size_t at = 0;;) {
        size_t end = 0;
        std::string tag = JsonString(json, "tag_name", at, &end);
        if (tag.empty()) break;
        at = end;
        // this release's fields come after its tag_name and before the next one
        size_t next = json.find("\"tag_name\"", at);
        auto field = [&](const char* key) {
            size_t e = 0;
            size_t k = json.find(std::string("\"") + key + "\"", at);
            if (k == std::string::npos || (next != std::string::npos && k > next)) return std::string();
            return JsonString(json, key, at, &e);
        };
        std::wstring wtag = Widen(tag);
        std::wstring title = Widen(field("name"));
        std::wstring date = Widen(field("published_at")).substr(0, 10);
        std::wstring body = PlainNotes(Widen(field("body")));
        // "v1.5.0 - Red, Orange..." -> show the part after the version once
        std::wstring head = wtag;
        if (!title.empty() && title != wtag) {
            std::wstring t = title;
            if (t.rfind(wtag, 0) == 0) t = t.substr(wtag.size());
            while (!t.empty() && (t[0] == L' ' || t[0] == L'-' || t[0] == L'–' || t[0] == L':')) t.erase(0, 1);
            if (!t.empty()) head += L"  –  " + t;
        }
        if (!date.empty()) head += L"   (" + date + L")";
        auto v = ParseVersion(wtag);
        if (v == mine) head += L"   ← you have this";
        else if (v > mine) head += L"   ← new: press Check for updates";
        text += head + L"\n";
        text += std::wstring(head.size() < 60 ? head.size() : 60, L'─') + L"\n";
        text += (body.empty() ? L"(no notes)" : body) + L"\n\n\n";
    }
    if (text.empty()) text = L"No releases found.";
    return CrLf(text);
}

LRESULT CALLBACK NotesProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        RECT rc; GetClientRect(h, &rc);
        HWND edit = CreateWindowExW(0, L"EDIT", L"Loading...", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                    14, 14, rc.right - 28, rc.bottom - 70, h, (HMENU)1, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(edit, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(8, 8));
        HWND close = CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     rc.right - 140, rc.bottom - 48, 126, 36, h, (HMENU)(INT_PTR)ID_RESET, GetModuleHandleW(nullptr), nullptr);
        (void)close;
        return 0;
    }
    case WM_APP: {                                      // load the text after the window is up
        HCURSOR prev = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        SetDlgItemTextW(h, 1, ReleaseHistoryText().c_str());
        HWND edit = GetDlgItem(h, 1);
        SendMessageW(edit, EM_SETSEL, 0, 0);                // start at the top (newest release)
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
        SetFocus(GetDlgItem(h, ID_RESET));
        SetCursor(prev);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_RESET) DestroyWindow(h);
        return 0;
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC:                              // the read-only text box
        SetBkColor((HDC)wp, kPanel);
        SetTextColor((HDC)wp, RGB(50, 34, 20));
        return (LRESULT)g_panelBrush;
    case WM_ERASEBKGND: {
        RECT rc; GetClientRect(h, &rc);
        HBRUSH wood = CreateSolidBrush(RGB(150, 94, 42));
        FillRect((HDC)wp, &rc, wood);
        DeleteObject(wood);
        return 1;
    }
    case WM_DESTROY:
        g_notesWnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void ShowReleaseHistory(HWND owner) {
    if (g_notesWnd) { SetForegroundWindow(g_notesWnd); return; }
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = NotesProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = g_iconBig;
        wc.lpszClassName = L"ABMarioNotes";
        RegisterClassW(&wc);
        registered = true;
    }
    RECT o; GetWindowRect(owner, &o);
    RECT r = { 0, 0, 620, 520 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&r, style, FALSE);
    int w = r.right - r.left, hgt = r.bottom - r.top;
    g_notesWnd = CreateWindowW(L"ABMarioNotes", L"AB Mario - What's new", style,
                               o.left + ((o.right - o.left) - w) / 2, o.top + 60, w, hgt, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_iconSmall) SendMessageW(g_notesWnd, WM_SETICON, ICON_SMALL, (LPARAM)g_iconSmall);
    ShowWindow(g_notesWnd, SW_SHOW);
    UpdateWindow(g_notesWnd);
    PostMessageW(g_notesWnd, WM_APP, 0, 0);
}

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_wnd = h;
        static const wchar_t* counts[] = { L"1 player", L"2 players", L"3 players", L"4 players" };
        auto heading = [&](const wchar_t* t, int x, int y, int w) {
            HWND c = MakeCtl(h, L"STATIC", t, 0, OX + x, OY + y, w, 20, 0);
            SendMessageW(c, WM_SETFONT, (WPARAM)g_boldFont, TRUE);
            g_headings.push_back(c);
            return c;
        };
        auto btn = [&](const wchar_t* t, int x, int y, int w, int hgt, int id) {
            return MakeCtl(h, L"BUTTON", t, BS_OWNERDRAW | WS_TABSTOP, OX + x, OY + y, w, hgt, id);
        };
        heading(L"Players", 16, 18, 80);
        btn(L"What's new", 446, 10, 130, 32, ID_NOTES);
        btn(L"Check for updates", 586, 10, 180, 32, ID_UPDATE);
        g_countBox = MakeCombo(h, OX + 110, OY + 14, 120, ID_COUNT, counts, 4);
        SendMessageW(g_countBox, CB_SETCURSEL, g_numPlayers - 1, 0);
        heading(L"Character", 110, 46, 150);
        heading(L"Plays with", 300, 46, 200);
        for (int p = 0; p < MAXP; ++p) {
            int y = 66 + p * 32;
            g_pLabel[p] = MakeCtl(h, L"STATIC", (L"Player " + std::to_wstring(p + 1)).c_str(), 0, OX + 16, OY + y + 4, 90, 20, 0);
            g_charBox[p] = MakeCombo(h, OX + 110, OY + y, 170, ID_CHAR + p, nullptr, 0);
            for (int c : g_charList) SendMessageW(g_charBox[p], CB_ADDSTRING, 0, (LPARAM)kCharNames[c]);
            g_devBox[p] = MakeCombo(h, OX + 300, OY + y, 466, ID_DEV + p, nullptr, 0);
        }
        heading(L"Controls for", 16, 204, 92);
        g_editBox = MakeCombo(h, OX + 110, OY + 200, 220, ID_EDIT, nullptr, 0);
        heading(L"Action", 16, TABLE_Y - OY, 150);
        g_bindHead = heading(L"Keyboard", 190, TABLE_Y - OY, 440);
        for (int a = 0; a < ACTION_COUNT; ++a) {
            int y = TABLE_Y - OY + 26 + a * 34;
            MakeCtl(h, L"STATIC", kActionName[a], 0, OX + 16, OY + y + 4, 170, 20, 0);
            g_bindText[a] = MakeCtl(h, L"STATIC", L"", SS_ENDELLIPSIS, OX + 190, OY + y + 4, 440, 20, 0);
            btn(L"+ Add", 638, y, 66, 28, ID_ROW + a * 10 + 0);
            btn(L"Clear", 710, y, 56, 28, ID_ROW + a * 10 + 2);
        }
        int y = TABLE_Y - OY + 26 + ACTION_COUNT * 34 + 8;
        g_status = MakeCtl(h, L"STATIC", L"", SS_ENDELLIPSIS, OX + 16, OY + y + 9, 340, 20, 0);
        btn(L"Play online", 364, y, 126, 36, ID_ONLINE);
        btn(L"Reset controls", 500, y, 130, 36, ID_RESET);
        btn(L"PLAY", 640, y, 126, 36, ID_PLAY);
        RefreshPlayers();
        SetTimer(h, 1, 1000, nullptr);
        Refresh();
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), note = HIWORD(wp);
        if (id == ID_PLAY) { Play(); Refresh(); }
        else if (id == ID_UPDATE) { CheckForUpdates(h); }
        else if (id == ID_NOTES) { ShowReleaseHistory(h); }
        else if (id == ID_ONLINE) { PlayOnline(h); Refresh(); }
        else if (id == ID_COUNT && note == CBN_SELCHANGE) {
            g_numPlayers = (int)SendMessageW(g_countBox, CB_GETCURSEL, 0, 0) + 1;
            SettingsChanged(h);
        } else if (id == ID_EDIT && note == CBN_SELCHANGE) {
            g_edit = std::max(0, (int)SendMessageW(g_editBox, CB_GETCURSEL, 0, 0));
            g_capture = CAP_NONE;
            Refresh();
        } else if (id >= ID_CHAR && id < ID_CHAR + MAXP && note == CBN_SELCHANGE) {
            int p = id - ID_CHAR, i = (int)SendMessageW(g_charBox[p], CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < (int)g_charList.size()) { SetCharacter(p, g_charList[i]); SettingsChanged(h); }
        } else if (id >= ID_DEV && id < ID_DEV + MAXP && note == CBN_SELCHANGE) {
            int p = id - ID_DEV, i = (int)SendMessageW(g_devBox[p], CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < (int)g_devOptions[p].size()) {
                const DevOption& o = g_devOptions[p][i];
                EnterCriticalSection(&g_lock);
                g_dev[p].kb = o.kb;
                g_dev[p].pad = o.pad;
                if (!o.pad.empty()) {
                    std::wstring nm = o.name;
                    if (nm.rfind(L"Keyboard + ", 0) == 0) nm = nm.substr(11);
                    size_t nc = nm.find(L" (not connected)");
                    if (nc != std::wstring::npos) nm = nm.substr(0, nc);
                    g_dev[p].padName = nm;
                }
                LeaveCriticalSection(&g_lock);
                SaveSettings();
                Refresh();
            }
        } else if (id == ID_RESET) {
            EnterCriticalSection(&g_lock); g_bind[g_edit] = Defaults(g_edit); LeaveCriticalSection(&g_lock);
            SaveSettings(); Refresh();
        } else if (id >= ID_ROW) {
            int a = (id - ID_ROW) / 10, kind = (id - ID_ROW) % 10;
            if (a < ACTION_COUNT) {
                EnterCriticalSection(&g_lock); bool kb = g_dev[g_edit].kb; LeaveCriticalSection(&g_lock);
                if (kind == 0) {                        // + Add: a key or a button, per the player's device
                    g_captureAction = a; g_capture = kb ? CAP_KEY : CAP_PAD; g_captureStart = GetTickCount();
                } else {                                // Clear: that device's bindings
                    bool xi = ShowXi(g_edit);
                    EnterCriticalSection(&g_lock);
                    if (kb) g_bind[g_edit].kb[a].clear();
                    else if (xi) g_bind[g_edit].xi[a].clear(); else g_bind[g_edit].gen[a].clear();
                    LeaveCriticalSection(&g_lock);
                    SaveSettings();
                }
                Refresh();
            }
        }
        return 0;
    }
    case WM_REFRESH:
        if (wp == 1) SaveSettings();
        Refresh();
        return 0;
    case WM_PADS_CHANGED:
        for (int p = 0; p < MAXP; ++p) FillDeviceBox(p);
        Refresh();
        return 0;
    case WM_TIMER:
        if (g_capture != CAP_NONE && GetTickCount() - g_captureStart > kCaptureMs) g_capture = CAP_NONE;
        Refresh();
        return 0;
    case WM_CTLCOLORSTATIC: {
        HWND c = (HWND)lp;
        bool head = std::find(g_headings.begin(), g_headings.end(), c) != g_headings.end();
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, !IsWindowEnabled(c) ? RGB(180, 160, 130) : head ? kHeading : RGB(50, 34, 20));
        return (LRESULT)g_panelBrush;
    }
    case WM_DRAWITEM:
        DrawButton((const DRAWITEMSTRUCT*)lp);
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        { Graphics g(mem); PaintBackground(g, rc.right, rc.bottom); }
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

std::wstring ExeDir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s = path;
    return s.substr(0, s.find_last_of(L"\\/"));
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    InitializeCriticalSection(&g_lock);
    g_dir = ExeDir();
    {
        std::wstring sub = g_dir + L"\\Game";
        g_gameDir = GetFileAttributesW((sub + L"\\AngryBirds.exe").c_str()) != INVALID_FILE_ATTRIBUTES ? sub : g_dir;
    }
    CleanupOldLauncher();
    EnsureBonusFolder();
    CreateDirectoryW((g_dir + L"\\Settings").c_str(), nullptr);
    g_ini = g_dir + L"\\Settings\\mario_controls.ini";
    {                                                           // older installs: ini on top
        std::wstring old = g_dir + L"\\mario_controls.ini";
        if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(g_ini.c_str()) == INVALID_FILE_ATTRIBUTES)
            MoveFileW(old.c_str(), g_ini.c_str());
    }
    LoadXInput();
    LoadSettings();
    PollPads(g_pads);

    NONCLIENTMETRICSW ncm = { sizeof(ncm) };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_BOLD;
    g_boldFont = CreateFontIndirectW(&bold);
    g_panelBrush = CreateSolidBrush(kPanel);
    GdiplusStartupInput gsi;
    ULONG_PTR gdiplusToken = 0;
    GdiplusStartup(&gdiplusToken, &gsi, nullptr);
    for (int c = 0; c < CHAR_COUNT; ++c) g_charImg[c] = LoadIdleFrame(c);
    for (int c = 0; c < CHAR_COUNT; ++c) if (CharAvailable(c)) g_charList.push_back(c);
    g_birdImg = LoadPvrSprite(g_gameDir + L"\\data\\images\\base\\INGAME_BIRDS_1", "BIRD_RED");
    g_titleA = LoadPng(L"LAUNCHER_AB_A.png");
    g_titleB = LoadPng(L"LAUNCHER_AB_B.png");
    g_titleMario = LoadPng(L"LAUNCHER_MARIO.png");
    g_logoAB = LoadPng(L"LAUNCHER_AB_LOGO.png");
    g_logoNSMBW = LoadPng(L"LAUNCHER_NSMBW_LOGO.png");
    std::wstring ico = g_gameDir + L"\\data\\images\\base\\LAUNCHER_ICON.ico";
    g_iconBig = (HICON)LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    g_iconSmall = (HICON)LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = g_iconBig;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"ABMarioLauncher";
    RegisterClassW(&wc);

    RECT r = { 0, 0, WIN_W, WIN_H };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowW(L"ABMarioLauncher", L"AB Mario - Players & Controls", style, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (g_iconBig) SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)g_iconBig);
    if (g_iconSmall) SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)g_iconSmall);
    ShowWindow(h, show);

    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, inst, 0);
    HANDLE worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    timeBeginPeriod(1);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(h, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    g_quit = true;
    WaitForSingleObject(worker, 1000);
    if (g_hook) UnhookWindowsHookEx(g_hook);
    timeEndPeriod(1);
    for (auto* img : g_charImg) delete img;
    delete g_birdImg;
    for (Bitmap* b : { g_titleA, g_titleB, g_titleMario, g_logoAB, g_logoNSMBW }) delete b;
    GdiplusShutdown(gdiplusToken);
    return 0;
}

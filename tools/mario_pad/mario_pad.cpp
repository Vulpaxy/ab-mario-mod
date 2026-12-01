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
const wchar_t* kCharIds[] = { L"MARIO", L"LUIGI", L"YTOAD", L"BTOAD" };
const wchar_t* kCharNames[] = { L"Mario", L"Luigi", L"Yellow Toad", L"Blue Toad" };
const int CHAR_COUNT = 4;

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
int g_char[MAXP] = { 0, 1, 2, 3 };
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
std::wstring g_dir, g_ini;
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
        std::wstring c = IniGet(ps.c_str(), L"char", kCharIds[p]);
        for (int i = 0; i < CHAR_COUNT; ++i) if (c == kCharIds[i]) g_char[p] = i;
        // device: saved controller id + keyboard flag; else player N gets the Nth controller
        PlayerDev d;
        std::wstring pad = IniGet(ps.c_str(), L"pad", L"?");
        if (pad != L"?") {
            d.pad = pad;
            d.padName = IniGet(ps.c_str(), L"padname", L"");
            d.kb = IniGet(ps.c_str(), L"keyboard", L"0") == L"1";
        } else {
            d.kb = p == 0;
            if ((size_t)p < pads.size()) { d.pad = pads[p].id; d.padName = pads[p].name; }
        }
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
                    bool used = false;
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
    std::wstring path = g_dir + L"\\data\\images\\base\\CONFIG_SHEET.dat";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(f, file.data(), (DWORD)file.size(), &w, nullptr) && w == file.size();
    CloseHandle(f);
    return ok;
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
    std::wstring path = g_dir + L"\\data\\mario_state.lua";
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
    std::wstring exe = g_dir + L"\\AngryBirds.exe";
    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_dir.c_str(), &si, &pi)) {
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

// ---------------------------------------------------------------- UI
enum { ID_PLAY = 900, ID_ONLINE = 904, ID_RESET = 901, ID_COUNT = 902, ID_EDIT = 903,
       ID_CHAR = 910, ID_DEV = 920, ID_ROW = 1000 };   // char/dev: +player; rows: ID_ROW + a*10 + {0,1,2}
HWND g_kbText[ACTION_COUNT], g_padText[ACTION_COUNT], g_status;
HWND g_countBox, g_editBox, g_charBox[MAXP], g_devBox[MAXP], g_pLabel[MAXP];
HFONT g_font;
const int TABLE_Y = 236;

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
        opts.push_back({ true, pad.id, L"Keyboard + " + pad.name });
        curFound |= pad.id == cur.pad;
    }
    if (!curFound) {
        std::wstring nm = (cur.padName.empty() ? std::wstring(L"Controller") : cur.padName) + L" (not connected)";
        opts.push_back({ false, cur.pad, nm });
        opts.push_back({ true, cur.pad, L"Keyboard + " + nm });
    }
    SendMessageW(g_devBox[p], CB_RESETCONTENT, 0, 0);
    int sel = 0;
    for (size_t i = 0; i < opts.size(); ++i) {
        SendMessageW(g_devBox[p], CB_ADDSTRING, 0, (LPARAM)opts[i].name.c_str());
        if (opts[i].kb == cur.kb && opts[i].pad == cur.pad) sel = (int)i;
    }
    SendMessageW(g_devBox[p], CB_SETCURSEL, sel, 0);
}

void RefreshPlayers() {
    int n = g_numPlayers;
    for (int p = 0; p < MAXP; ++p) {
        bool on = p < n;
        EnableWindow(g_charBox[p], on); EnableWindow(g_devBox[p], on); EnableWindow(g_pLabel[p], on);
        SendMessageW(g_charBox[p], CB_SETCURSEL, g_char[p], 0);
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
    for (int a = 0; a < ACTION_COUNT; ++a) {
        std::wstring k, p;
        for (int vk : b.kb[a]) k += (k.empty() ? L"" : L", ") + KeyName(vk);
        for (int id : (xi ? b.xi[a] : b.gen[a])) p += (p.empty() ? L"" : L", ") + ButtonName(id, xi);
        if (a <= A_DOWN) p += p.empty() ? L"Left stick" : L", left stick";
        SetWindowTextW(g_kbText[a], k.empty() ? L"(none)" : k.c_str());
        SetWindowTextW(g_padText[a], p.empty() ? L"(none)" : p.c_str());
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

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_wnd = h;
        static const wchar_t* counts[] = { L"1 player", L"2 players", L"3 players", L"4 players" };
        MakeCtl(h, L"STATIC", L"Players", 0, 16, 18, 80, 20, 0);
        g_countBox = MakeCombo(h, 110, 14, 120, ID_COUNT, counts, 4);
        SendMessageW(g_countBox, CB_SETCURSEL, g_numPlayers - 1, 0);
        MakeCtl(h, L"STATIC", L"Character", 0, 110, 46, 150, 20, 0);
        MakeCtl(h, L"STATIC", L"Plays with", 0, 300, 46, 200, 20, 0);
        for (int p = 0; p < MAXP; ++p) {
            int y = 66 + p * 32;
            g_pLabel[p] = MakeCtl(h, L"STATIC", (L"Player " + std::to_wstring(p + 1)).c_str(), 0, 16, y + 4, 90, 20, 0);
            g_charBox[p] = MakeCombo(h, 110, y, 170, ID_CHAR + p, kCharNames, CHAR_COUNT);
            g_devBox[p] = MakeCombo(h, 300, y, 466, ID_DEV + p, nullptr, 0);
        }
        MakeCtl(h, L"STATIC", L"Controls for", 0, 16, 204, 90, 20, 0);
        g_editBox = MakeCombo(h, 110, 200, 220, ID_EDIT, nullptr, 0);
        MakeCtl(h, L"STATIC", L"Action", 0, 16, TABLE_Y, 150, 20, 0);
        MakeCtl(h, L"STATIC", L"Keyboard", 0, 170, TABLE_Y, 200, 20, 0);
        MakeCtl(h, L"STATIC", L"Controller", 0, 440, TABLE_Y, 200, 20, 0);
        for (int a = 0; a < ACTION_COUNT; ++a) {
            int y = TABLE_Y + 26 + a * 34;
            MakeCtl(h, L"STATIC", kActionName[a], 0, 16, y + 4, 150, 20, 0);
            g_kbText[a] = MakeCtl(h, L"STATIC", L"", SS_ENDELLIPSIS, 170, y + 4, 190, 20, 0);
            MakeCtl(h, L"BUTTON", L"+ Key", BS_PUSHBUTTON, 364, y, 60, 26, ID_ROW + a * 10 + 0);
            g_padText[a] = MakeCtl(h, L"STATIC", L"", SS_ENDELLIPSIS, 440, y + 4, 200, 20, 0);
            MakeCtl(h, L"BUTTON", L"+ Pad", BS_PUSHBUTTON, 644, y, 60, 26, ID_ROW + a * 10 + 1);
            MakeCtl(h, L"BUTTON", L"Clear", BS_PUSHBUTTON, 710, y, 56, 26, ID_ROW + a * 10 + 2);
        }
        int y = TABLE_Y + 26 + ACTION_COUNT * 34 + 10;
        g_status = MakeCtl(h, L"STATIC", L"", SS_ENDELLIPSIS, 16, y + 6, 340, 20, 0);
        MakeCtl(h, L"BUTTON", L"Play online", BS_PUSHBUTTON, 364, y, 126, 30, ID_ONLINE);
        MakeCtl(h, L"BUTTON", L"Reset controls", BS_PUSHBUTTON, 500, y, 130, 30, ID_RESET);
        MakeCtl(h, L"BUTTON", L"Play", BS_DEFPUSHBUTTON, 640, y, 126, 30, ID_PLAY);
        RefreshPlayers();
        SetTimer(h, 1, 1000, nullptr);
        Refresh();
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), note = HIWORD(wp);
        if (id == ID_PLAY) { Play(); Refresh(); }
        else if (id == ID_ONLINE) { PlayOnline(h); Refresh(); }
        else if (id == ID_COUNT && note == CBN_SELCHANGE) {
            g_numPlayers = (int)SendMessageW(g_countBox, CB_GETCURSEL, 0, 0) + 1;
            SettingsChanged(h);
        } else if (id == ID_EDIT && note == CBN_SELCHANGE) {
            g_edit = std::max(0, (int)SendMessageW(g_editBox, CB_GETCURSEL, 0, 0));
            g_capture = CAP_NONE;
            Refresh();
        } else if (id >= ID_CHAR && id < ID_CHAR + MAXP && note == CBN_SELCHANGE) {
            int p = id - ID_CHAR, c = (int)SendMessageW(g_charBox[p], CB_GETCURSEL, 0, 0);
            if (c >= 0) { SetCharacter(p, c); SettingsChanged(h); }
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
                if (kind == 0) { g_captureAction = a; g_capture = CAP_KEY; g_captureStart = GetTickCount(); }
                else if (kind == 1) { g_captureAction = a; g_capture = CAP_PAD; g_captureStart = GetTickCount(); }
                else {
                    bool xi = ShowXi(g_edit);
                    EnterCriticalSection(&g_lock);
                    g_bind[g_edit].kb[a].clear();
                    if (xi) g_bind[g_edit].xi[a].clear(); else g_bind[g_edit].gen[a].clear();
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
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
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
    g_ini = g_dir + L"\\mario_controls.ini";
    LoadXInput();
    LoadSettings();
    PollPads(g_pads);

    NONCLIENTMETRICSW ncm = { sizeof(ncm) };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"ABMarioLauncher";
    RegisterClassW(&wc);

    RECT r = { 0, 0, 782, TABLE_Y + 26 + ACTION_COUNT * 34 + 56 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowW(L"ABMarioLauncher", L"AB Mario - Players & Controls", style, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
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
    return 0;
}

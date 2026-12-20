// libhsml-ui.so, its Linux part (ui_host.hpp says how the host is split). Written against Hookshot v2.3.2's native
// Linux build (its host source: host/posix/display_sdl.c, host/hos_sdl.c / .h); checked offline only (tests/linux/
// ui-check.sh), not yet in a game.
// The port's event is read in three layouts, told apart by the size the port fills (CheckLayout): Hookshot v2.3.2's (76
// bytes), the one before it (40 bytes: Triforce v0.8.1 to v0.9.2, ReLink v0.7.9.4) and Triforce v0.9.3 / v1.0's (104 bytes);
// any other size: hands off, the menu stays closed.
// Where Windows subclasses the game window's WndProc, Linux has no window messages to take: the port reads SDL's events
// itself on the main thread, through its own SDL2/3-neutral calls hos_sdl_wait_event / hos_sdl_poll_event (a
// HosSdlEvent each), and polls the keyboard through hos_sdl_keys (keys_update: SDL's key table as Windows' virtual keys,
// for GetAsyncKeyState, which the game's keyboard and the port's own Insert menu read). This file hooks those (HookHost,
// at start-up) and does with each event what ui_win.cpp's WndProc does with a message:
//   - the open key (a virtual key, as on Windows: the scancode is turned into one with keys_update's table) toggles
//     the menu; a mod's own key (HSML_IN_KEY_DOWN) is the mod's; the HSML page's key recording takes the next key
//   - while the menu is open its mouse, wheel and typed text go to ImGui and the port's handler sees none of them. The
//     keyboard plays the game (ui_vk.cpp KbmPlays): the port's key table stays as it is, and keys go to ImGui only
//     while it types (a text field), when the table reads as no key down instead; the pads are the guest hooks of
//     ui_vk.cpp, as on Windows
//   - the open key never reaches the port's key table: on Windows the port's Insert menu reads key presses from the
//     window's messages, which HSML's WndProc keeps from it (the same key does not open both menus); on Linux it polls
//     the key table, so the open key's scancode is taken out of what hos_sdl_keys answers (F1 still opens the port's menu)
//   - key ups: HosSdlEvent has none (the port polls), so a key seen down is looked at in SDL's key table after each call
//   - the mouse: while the menu is open the port lets it go (its capture: relative mode) and takes it back on close,
//     through its own call for that, hos_posix_post_message(WM_APP + 8), as for its Insert menu; positions come in
//     window units and become swapchain pixels (hos_sdl_window_size against the swapchain's size: HiDPI, Wayland)
//   - SDL's text input is on while the menu is open (the port has it off unless its own menu's text field asks)
// The names and the event's layout are checked: a missing name, a hook that fails, or an event whose size or type is
// not v2.3.2's (measured on the first event: the port clears the whole struct first) leave the keyboard and mouse to the
// game and keep the menu closed, with one log line. Copy: SDL_SetClipboardText of the SDL the port loaded, on the main
// thread. Links and folders: xdg-open, started without LD_PRELOAD. Sharp text: a system sans font, if one is found.
#include "ui_host.hpp"
#include "fonts_linux.hpp"
#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <atomic>
#include <cfloat>
#include <climits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace hsmlui {

#ifdef HSML_UI_TEST   // (tests/linux/uitest.cpp: what goes to ImGui, as log lines, also without a GPU)
#define TEST_LOG(...) UiLog("test: " __VA_ARGS__)
#else
#define TEST_LOG(...) do {} while (0)
#endif

// ---- the port's calls (Hookshot v2.3.2 host/hos_sdl.h) ----
enum {
    EV_OTHER, EV_QUIT, EV_CLOSE, EV_RESIZED, EV_FOCUS_GAINED, EV_FOCUS_LOST, EV_MOUSE_LEAVE, EV_KEY_DOWN, EV_MOUSE_DOWN,
    EV_MOUSE_MOTION, EV_MOUSE_UP, EV_MOUSE_WHEEL, EV_MOUSE_ENTER, EV_TEXT, EV_COUNT
};
struct HosSdlEvent {
    int type;
    int scancode, repeat;   // (key down)
    int key;                // (key down: SDL's keycode)
    uint16_t mod;           // (key down: 0x300 an Alt key, 0xC0 a Ctrl key, 3 a Shift key)
    float dx, dy;           // (mouse motion, relative)
    float x, y;             // (mouse motion, down and up: the cursor in the window, hos_sdl_window_size's units)
    int button;             // (mouse down and up: 1 left, 2 middle, 3 right)
    float wheel;            // (mouse wheel: notches, up positive)
    char text[32];          // (text: UTF-8)
};
static_assert(sizeof(HosSdlEvent) == 76 && offsetof(HosSdlEvent, mod) == 16 && offsetof(HosSdlEvent, dx) == 20 &&
              offsetof(HosSdlEvent, x) == 28 && offsetof(HosSdlEvent, button) == 36 && offsetof(HosSdlEvent, wheel) == 40 &&
              offsetof(HosSdlEvent, text) == 44, "HosSdlEvent as Hookshot v2.3.2 has it");
// The event before it had `key` and `text` (Triforce v0.8.1, ReLink v0.7.9.4: the same types 0 to 12, no EV_TEXT): read
// into a HosSdlEvent with no key and no text. Typed text never comes from such a port (it has no hos_sdl_text_input)
struct HosSdlEventOld {
    int type;
    int scancode, repeat;
    uint16_t mod;
    float dx, dy;
    float x, y;
    int button;
    float wheel;
};
static_assert(sizeof(HosSdlEventOld) == 40 && offsetof(HosSdlEventOld, mod) == 12 && offsetof(HosSdlEventOld, dx) == 16 &&
              offsetof(HosSdlEventOld, x) == 24 && offsetof(HosSdlEventOld, button) == 32 && offsetof(HosSdlEventOld, wheel) == 36,
              "HosSdlEvent as Triforce v0.8.1 and ReLink v0.7.9.4 have it");
// Triforce v0.9.3 and v1.0 (checked in their host/hos_sdl.h; v0.9.0 to v0.9.2 have the old layout above): the old layout
// followed by a text of 64 bytes (EV_TEXT exists, hos_sdl_text_input too), still without `key`
struct HosSdlEventTriforce {
    int type;
    int scancode, repeat;
    uint16_t mod;
    float dx, dy;
    float x, y;
    int button;
    float wheel;
    char text[64];
};
static_assert(sizeof(HosSdlEventTriforce) == 104 && offsetof(HosSdlEventTriforce, mod) == 12 && offsetof(HosSdlEventTriforce, dx) == 16 &&
              offsetof(HosSdlEventTriforce, x) == 24 && offsetof(HosSdlEventTriforce, button) == 32 &&
              offsetof(HosSdlEventTriforce, wheel) == 36 && offsetof(HosSdlEventTriforce, text) == 40,
              "HosSdlEvent as Triforce v0.9.3 and v1.0 have it");
constexpr uint32_t WM_APP_MENU = 0x8000 + 8;   // (WM_APP + 8: display_sdl.c's "the menu opened or closed")
typedef int (*WaitFn)(HosSdlEvent*, int);
typedef int (*PollFn)(HosSdlEvent*);
typedef const uint8_t* (*KeysFn)(int*);
typedef void* (*WindowFn)(const char*, int, int);
typedef void (*WindowSizeFn)(void*, int*, int*);
typedef void (*TextInputFn)(void*, int);
typedef int (*SdlLoadFn)();
typedef void (*PostFn)(uint32_t, uintptr_t, intptr_t);
typedef const char* (*VersionFn)();
WaitFn o_wait; PollFn o_poll; KeysFn o_keys; WindowFn o_window;
WindowSizeFn f_windowSize; TextInputFn f_textInput; SdlLoadFn f_sdlLoad; PostFn f_post;
void* volatile g_window;          // the port's SDL window (hos_sdl_window's answer)
volatile bool g_inputOff = true;  // the hooks pass everything through (not set up, or not the port they were written for)
std::atomic<uint32_t> g_mouseHeld;   // 1 left, 2 middle, 4 right: from the events (OsMouseHeld, game thread)

// ---- keys: SDL's scancodes (USB HID usages) as the port's keys_update turns them into Windows' virtual keys; the
// virtual key a WM_KEYDOWN carries (Shift, Ctrl, Alt without their side, as Windows sends them), ImGui's key, a name ----
struct KeyDef { uint16_t sc; uint8_t vk; ImGuiKey key; const char* name; };
const KeyDef KEYS[] = {
    {40, 0x0D, ImGuiKey_Enter, "Enter"}, {88, 0x0D, ImGuiKey_KeypadEnter, "Num Enter"}, {41, 0x1B, ImGuiKey_Escape, "Esc"},
    {42, 0x08, ImGuiKey_Backspace, "Backspace"}, {43, 0x09, ImGuiKey_Tab, "Tab"}, {44, 0x20, ImGuiKey_Space, "Space"},
    {45, 0xBD, ImGuiKey_Minus, "-"}, {46, 0xBB, ImGuiKey_Equal, "="}, {51, 0xBA, ImGuiKey_Semicolon, ";"},
    {53, 0xC0, ImGuiKey_GraveAccent, "`"}, {54, 0xBC, ImGuiKey_Comma, ","}, {55, 0xBE, ImGuiKey_Period, "."},
    {56, 0xBF, ImGuiKey_Slash, "/"}, {57, 0x14, ImGuiKey_CapsLock, "Caps Lock"}, {47, 0xDB, ImGuiKey_LeftBracket, "["},
    {48, 0xDD, ImGuiKey_RightBracket, "]"}, {49, 0xDC, ImGuiKey_Backslash, "\\"}, {52, 0xDE, ImGuiKey_Apostrophe, "'"},
    {72, 0x13, ImGuiKey_Pause, "Pause"}, {73, 0x2D, ImGuiKey_Insert, "Insert"}, {74, 0x24, ImGuiKey_Home, "Home"},
    {75, 0x21, ImGuiKey_PageUp, "Page Up"}, {76, 0x2E, ImGuiKey_Delete, "Delete"}, {77, 0x23, ImGuiKey_End, "End"},
    {78, 0x22, ImGuiKey_PageDown, "Page Down"}, {79, 0x27, ImGuiKey_RightArrow, "Right"}, {80, 0x25, ImGuiKey_LeftArrow, "Left"},
    {81, 0x28, ImGuiKey_DownArrow, "Down"}, {82, 0x26, ImGuiKey_UpArrow, "Up"}, {84, 0x6F, ImGuiKey_KeypadDivide, "Num /"},
    {85, 0x6A, ImGuiKey_KeypadMultiply, "Num *"}, {86, 0x6D, ImGuiKey_KeypadSubtract, "Num -"}, {87, 0x6B, ImGuiKey_KeypadAdd, "Num +"},
    {98, 0x60, ImGuiKey_Keypad0, "Num 0"}, {99, 0x6E, ImGuiKey_KeypadDecimal, "Num Del"},
    {224, 0x11, ImGuiKey_LeftCtrl, "Ctrl"}, {225, 0x10, ImGuiKey_LeftShift, "Shift"}, {226, 0x12, ImGuiKey_LeftAlt, "Alt"},
    {228, 0x11, ImGuiKey_RightCtrl, "Right Ctrl"}, {229, 0x10, ImGuiKey_RightShift, "Right Shift"}, {230, 0x12, ImGuiKey_RightAlt, "Alt Gr"},
};
const KeyDef* KeyOf(int sc) {
    static KeyDef run[] = {{0, 0, ImGuiKey_None, nullptr}};   // (letters, digits, F keys, the number pad's 1..9: worked out)
    static char name[8];
    for (const KeyDef& k : KEYS) if (k.sc == sc) return &k;
    run[0] = {static_cast<uint16_t>(sc), 0, ImGuiKey_None, name};
    if (sc >= 4 && sc <= 29) { run[0].vk = static_cast<uint8_t>('A' + sc - 4); run[0].key = static_cast<ImGuiKey>(ImGuiKey_A + sc - 4); }
    else if (sc >= 30 && sc <= 38) { run[0].vk = static_cast<uint8_t>('1' + sc - 30); run[0].key = static_cast<ImGuiKey>(ImGuiKey_1 + sc - 30); }
    else if (sc == 39) { run[0].vk = '0'; run[0].key = ImGuiKey_0; }
    else if (sc >= 58 && sc <= 69) { run[0].vk = static_cast<uint8_t>(0x70 + sc - 58); run[0].key = static_cast<ImGuiKey>(ImGuiKey_F1 + sc - 58); }
    else if (sc >= 89 && sc <= 97) { run[0].vk = static_cast<uint8_t>(0x61 + sc - 89); run[0].key = static_cast<ImGuiKey>(ImGuiKey_Keypad1 + sc - 89); }
    else return nullptr;
    return run;   // (main thread only: the event hooks; name unused for these)
}
int VkOf(int sc) { const KeyDef* k = KeyOf(sc); return k ? k->vk : 0; }

void OsKeyName(int vk, char* out, int cap) {
    if (!vk) { snprintf(out, cap, "none"); return; }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { snprintf(out, cap, "%c", vk); return; }
    if (vk >= 0x70 && vk <= 0x7B) { snprintf(out, cap, "F%d", vk - 0x6F); return; }
    if (vk >= 0x61 && vk <= 0x69) { snprintf(out, cap, "Num %d", vk - 0x60); return; }
    for (const KeyDef& k : KEYS) if (k.vk == vk) { snprintf(out, cap, "%s", k.name); return; }
    snprintf(out, cap, "key %d", vk);
}

// ---- what goes to ImGui (main thread; ImGui's state under the Lock, as Windows' WndProc does) ----
bool g_imDown[512];   // keys ImGui was told are down
void ImKey(int sc, bool down) {
    const KeyDef* k = KeyOf(sc);
    if (!k || !k->key || sc >= 512 || g_imDown[sc] == down) return;
    g_imDown[sc] = down;
    TEST_LOG("imgui key %d (vk %02x) %s", sc, k->vk, down ? "down" : "up");
    Lock l;
    if (g.imgui) ImGui::GetIO().AddKeyEvent(k->key, down);
}
int g_imMods;   // 1 Ctrl, 2 Shift, 4 Alt, as ImGui was last told
void ImMods(int mods) {
    if (mods == g_imMods) return;
    TEST_LOG("imgui mods %d", mods);
    Lock l;
    if (g.imgui) {
        ImGuiIO& io = ImGui::GetIO();
        if ((mods ^ g_imMods) & 1) io.AddKeyEvent(ImGuiMod_Ctrl, mods & 1);
        if ((mods ^ g_imMods) & 2) io.AddKeyEvent(ImGuiMod_Shift, (mods & 2) != 0);
        if ((mods ^ g_imMods) & 4) io.AddKeyEvent(ImGuiMod_Alt, (mods & 4) != 0);
    }
    g_imMods = mods;
}
// window units to swapchain pixels: SDL's mouse comes in the window's units, which are not pixels on a HiDPI screen
void ToPixels(float x, float y, float* px, float* py) {
    float sx = 1, sy = 1;
    int w = 0, h = 0;
    if (f_windowSize && g_window) f_windowSize(g_window, &w, &h);
    if (w > 0 && h > 0 && g.ext.width && g.ext.height) { sx = static_cast<float>(g.ext.width) / w; sy = static_cast<float>(g.ext.height) / h; }
    *px = x * sx; *py = y * sy;
}
void ImMouse(const HosSdlEvent& e) {
    float x, y;
    ToPixels(e.x, e.y, &x, &y);
    int b = e.button == 1 ? 0 : e.button == 3 ? 1 : e.button == 2 ? 2 : e.button == 4 ? 3 : e.button == 5 ? 4 : -1;
    if (e.type == EV_MOUSE_MOTION) TEST_LOG("imgui mouse at %.0f,%.0f", x, y);
    else if (e.type == EV_MOUSE_WHEEL) TEST_LOG("imgui wheel %.1f", e.wheel);
    else if (e.type == EV_MOUSE_LEAVE) TEST_LOG("imgui mouse gone");
    else TEST_LOG("imgui mouse button %d %s at %.0f,%.0f", b, e.type == EV_MOUSE_DOWN ? "down" : "up", x, y);
    Lock l;
    if (!g.imgui) return;
    ImGuiIO& io = ImGui::GetIO();
    if (e.type == EV_MOUSE_LEAVE) { io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); return; }
    if (e.type == EV_MOUSE_WHEEL) { io.AddMouseWheelEvent(0, e.wheel); return; }
    io.AddMousePosEvent(x, y);
    if (e.type != EV_MOUSE_MOTION && b >= 0) io.AddMouseButtonEvent(b, e.type == EV_MOUSE_DOWN);
}
void ImText(const char* t) {
    TEST_LOG("imgui text \"%s\"", t);
    Lock l;
    if (g.imgui) ImGui::GetIO().AddInputCharactersUTF8(t);
}
void ImFocus(bool on) {
    Lock l;
    if (g.imgui) ImGui::GetIO().AddFocusEvent(on);
}

// ---- one event: true = it is the menu's (or a mod's), the port does not get it (WndProc returning 0) ----
bool g_down[512];   // keys seen down (their key up is looked for in SDL's key table)
bool Take(const HosSdlEvent& e) {
    switch (e.type) {
    case EV_KEY_DOWN: {
        int sc = e.scancode, vk = VkOf(sc);
        if (!e.repeat) {
            if (sc >= 0 && sc < 512) g_down[sc] = true;
            TEST_LOG("key down scancode %d = vk %02x", sc, vk);
            if (vk && g_keyCap && InterlockedExchange(&g_keyCap, 0)) { hsui::g_set.openKey = vk == 0x1B ? 0 : vk; SaveSettings(); return true; }
            if (vk && hsui::Input(HSML_IN_KEY_DOWN, vk, 0)) return true;   // a mod's own key (or the key it is recording)
            if (vk && vk == hsui::g_set.openKey) { SetOpen(!g_open); return true; }
        }
        if (!g_open) return false;
        // (the keyboard plays the game while the menu is open, ui_vk.cpp KbmPlays: a key is ImGui's only while it types;
        // Ctrl, Shift and Alt reach it through ImMods. The port's handler still gets no key event, as on Windows)
        if (!e.repeat && g_wantText) ImKey(sc, true);
        return true;
    }
    case EV_FOCUS_LOST:
        hsui::Input(HSML_IN_FOCUS_LOST, 0, 0);
        for (int sc = 0; sc < 512; sc++) if (g_down[sc]) { g_down[sc] = false; ImKey(sc, false); }
        g_mouseHeld = 0;
        ImMods(0);
        ImFocus(false);
        return false;
    case EV_FOCUS_GAINED: ImFocus(true); return false;
    case EV_MOUSE_LEAVE: if (g_open) ImMouse(e); return false;
    case EV_MOUSE_DOWN:
    case EV_MOUSE_UP: {
        uint32_t bit = e.button == 1 ? 1 : e.button == 2 ? 2 : e.button == 3 ? 4 : 0;
        if (e.type == EV_MOUSE_DOWN) g_mouseHeld |= bit; else g_mouseHeld &= ~bit;
        if (!g_open) return false;
        ImMouse(e);
        if (g_overMenu) { DWORD t = GetTickCount() + MOUSE_HOLD_MS; g_moveUntil = t; g_btnUntil = t; }
        return true;
    }
    case EV_MOUSE_MOTION:
        if (!g_open) return false;
        ImMouse(e);
        if (g_overMenu) g_moveUntil = GetTickCount() + MOUSE_HOLD_MS;
        return true;
    case EV_MOUSE_WHEEL:
        if (!g_open) { hsui::Input(HSML_IN_WHEEL, static_cast<int>(e.wheel * 120), 0); return false; }   // (the game still gets it)
        ImMouse(e);
        if (g_overMenu) g_moveUntil = GetTickCount() + MOUSE_HOLD_MS;
        return true;
    case EV_TEXT:
        if (!g_open) return false;
        ImText(e.text);
        return true;
    }
    return false;
}

// ---- after each call: key ups, the menu opened or closed, the clipboard (main thread) ----
std::mutex g_clipMu; std::string g_clip; bool g_clipWanted;
void SetClipboard(const std::string& t) {
    int v = f_sdlLoad ? f_sdlLoad() : 0;
    const char* lib = v == 3 ? "libSDL3.so.0" : v == 2 ? "libSDL2-2.0.so.0" : nullptr;
    void* m = lib ? dlopen(lib, RTLD_NOW | RTLD_NOLOAD) : nullptr;   // (the SDL the port loaded, by its soname)
    void* fn = m ? dlsym(m, "SDL_SetClipboardText") : nullptr;
    bool ok = false;
    if (fn && v == 3) ok = reinterpret_cast<bool (*)(const char*)>(fn)(t.c_str());
    else if (fn) ok = reinterpret_cast<int (*)(const char*)>(fn)(t.c_str()) == 0;
    if (m) dlclose(m);
    UiLog("menu: log %s the clipboard (%d bytes)%s", ok ? "copied to" : "could not be copied to", static_cast<int>(t.size()),
          fn ? "" : lib ? " (SDL_SetClipboardText not found)" : " (no SDL loaded)");
}
bool g_wasOpen;
void Pump() {
    bool open = g_open != 0;
    if (open != g_wasOpen) {   // the port lets the mouse go (and takes it back), as for its own menu; typed text on
        g_wasOpen = open;
        if (f_post) f_post(WM_APP_MENU, open ? 1 : 0, 0);
        if (f_textInput && g_window) f_textInput(g_window, open ? 1 : 0);
        TEST_LOG("port told: menu %s (mouse %s, text input %s)", open ? "open" : "closed", open ? "let go" : "back", open ? "on" : "off");
        if (!open) { for (int sc = 0; sc < 512; sc++) ImKey(sc, false); ImMods(0); }
    }
    if (o_keys) {   // key ups (and Ctrl / Shift / Alt for ImGui) from SDL's own table
        int n = 0;
        const uint8_t* k = o_keys(&n);
        auto on = [&](int sc) { return k && sc < n && k[sc]; };
        for (int sc = 0; sc < 512; sc++) if (g_down[sc] && !on(sc)) {
            g_down[sc] = false;
            int vk = VkOf(sc);
            TEST_LOG("key up scancode %d = vk %02x", sc, vk);
            if (vk) hsui::Input(HSML_IN_KEY_UP, vk, 0);
            ImKey(sc, false);
        }
        if (open) ImMods((on(224) || on(228) ? 1 : 0) | (on(225) || on(229) ? 2 : 0) | (on(226) || on(230) ? 4 : 0));
    }
    if (g_clipWanted) {
        std::string t;
        { std::lock_guard<std::mutex> l(g_clipMu); t.swap(g_clip); g_clipWanted = false; }
        SetClipboard(t);
    }
}

// ---- the hooks (main thread) ----
// The port's event into `out` through a buffer of our own: the port clears the whole HosSdlEvent before it fills it,
// so the bytes it wrote say how big its struct is; not v2.3.2's (or a type it does not have): hands off
enum class Layout { V232, Old, Triforce };
Layout g_layout = Layout::V232;   // (set by the first event, main thread)
bool CheckLayout(const unsigned char* b, int size) {
    int type;
    memcpy(&type, b, 4);
    if (size == static_cast<int>(sizeof(HosSdlEvent)) && type >= 0 && type < EV_COUNT) return true;
    if (size == static_cast<int>(sizeof(HosSdlEventOld)) && type >= 0 && type < EV_TEXT) {
        g_layout = Layout::Old;
        UiLog("input: the port's event is %d bytes (the layout before Hookshot v2.3.2's, without key and text): read as that; typing a value into a field does not work",
              size);
        return true;
    }
    if (size == static_cast<int>(sizeof(HosSdlEventTriforce)) && type >= 0 && type < EV_COUNT) {
        g_layout = Layout::Triforce;
        UiLog("input: the port's event is %d bytes (the layout of Triforce v0.9.3 and v1.0: without key, text of 64 bytes): read as that; typed text longer than 31 bytes is cut",
              size);
        return true;
    }
    g_inputOff = true;
    g_blocked = "the port's input events are not laid out as in Hookshot v2.3.2, which this menu was written for";
    UiLog("input: the port's event is %d bytes, type %d (Hookshot v2.3.2: %d bytes, types 0 to %d; before it: %d bytes, types 0 to %d): the keyboard and mouse are left to the game, the menu stays closed",
          size, type, static_cast<int>(sizeof(HosSdlEvent)), EV_COUNT - 1, static_cast<int>(sizeof(HosSdlEventOld)), EV_TEXT - 1);
    return false;
}
// `out` is the port's own buffer (its size); `ev` the same event as a HosSdlEvent, for Take
int Read(void* out, HosSdlEvent* ev, bool wait, int ms) {
    alignas(8) unsigned char b[256];
    memset(b, 0xA5, sizeof b);
    int got = wait ? o_wait(reinterpret_cast<HosSdlEvent*>(b), ms) : o_poll(reinterpret_cast<HosSdlEvent*>(b));
    if (!got) return 0;
    int size = sizeof b;
    while (size > 0 && b[size - 1] == 0xA5) size--;
    static bool checked;
    if (!checked) { checked = true; if (!CheckLayout(b, size)) { memcpy(out, b, static_cast<size_t>(size)); return got; } }
    memcpy(out, b, static_cast<size_t>(size));   // (the port's own size: its buffer is that big)
    if (g_layout == Layout::Triforce) {
        HosSdlEventTriforce o;
        memcpy(&o, b, sizeof o);
        *ev = HosSdlEvent{};
        ev->type = o.type; ev->scancode = o.scancode; ev->repeat = o.repeat; ev->mod = o.mod;
        ev->dx = o.dx; ev->dy = o.dy; ev->x = o.x; ev->y = o.y; ev->button = o.button; ev->wheel = o.wheel;
        size_t n = strnlen(o.text, sizeof o.text);
        if (n > sizeof ev->text - 1) {   // (31 bytes at most, not through a UTF-8 sequence: back to the lead byte)
            n = sizeof ev->text - 1;
            while (n > 0 && (static_cast<unsigned char>(o.text[n]) & 0xC0) == 0x80) n--;
        }
        memcpy(ev->text, o.text, n);
        ev->text[n] = 0;
    } else if (g_layout == Layout::Old) {
        HosSdlEventOld o;
        memcpy(&o, b, sizeof o);
        *ev = HosSdlEvent{};
        ev->type = o.type; ev->scancode = o.scancode; ev->repeat = o.repeat; ev->mod = o.mod;
        ev->dx = o.dx; ev->dy = o.dy; ev->x = o.x; ev->y = o.y; ev->button = o.button; ev->wheel = o.wheel;
    } else memcpy(ev, b, sizeof *ev);
    return got;
}
int D_wait(HosSdlEvent* e, int ms) {
    if (g_inputOff) return o_wait(e, ms);
    HosSdlEvent ev{};
    int got = Read(e, &ev, true, ms);
    while (got && !g_inputOff && Take(ev)) got = Read(e, &ev, false, 0);
    if (!g_inputOff) Pump();
    return got;
}
int D_poll(HosSdlEvent* e) {
    if (g_inputOff) return o_poll(e);
    HosSdlEvent ev{};
    int got = Read(e, &ev, false, 0);
    while (got && !g_inputOff && Take(ev)) got = Read(e, &ev, false, 0);
    if (!g_inputOff) Pump();
    return got;
}
void* D_window(const char* title, int w, int h) {
    void* r = o_window(title, w, h);
    if (r && !g_window) g_window = r;
    return r;
}
// the key table the port turns into Windows' (keys_update, main thread): without the open key, so it does not also
// open the port's own menu; while the menu types (a text field, the open key's recording), without any key. Else the
// table is the game's also while the menu is open: the keyboard plays the game (2.1, user 2026-11-26; before, an open
// menu emptied it unless "the game keeps the controller")
uint8_t g_keysCopy[512];
const uint8_t* D_keys(int* count) {
    const uint8_t* k = o_keys(count);
    if (g_inputOff || !k || !count || *count <= 0) return k;
    int n = *count < 512 ? *count : 512, open = hsui::g_set.openKey;
    bool none = g_open && (g_wantText || g_keyCap);
    if (!none && !open) return k;
    memcpy(g_keysCopy, k, static_cast<size_t>(n));
    for (int sc = 0; sc < n; sc++) if (none || (open && VkOf(sc) == open)) g_keysCopy[sc] = 0;
    *count = n;
    return g_keysCopy;
}

bool OsMouseHeld() { return (g_mouseHeld & 7) != 0; }
// a key seen down in the events and not yet up in SDL's table (Pump), not the open key (game thread: plain reads)
bool OsKeysHeld() {
    int open = hsui::g_set.openKey;
    for (int sc = 0; sc < 512; sc++) if (g_down[sc] && !(open && VkOf(sc) == open)) return true;
    return false;
}

void OsStart(const HsmlApi* api) {
    const char* need[] = {"hos_sdl_wait_event", "hos_sdl_poll_event", "hos_sdl_keys", "hos_sdl_window", "hos_sdl_window_size",
                          "hos_sdl_text_input", "hos_sdl_load", "hos_posix_post_message"};
    u64 at[8] = {};
    std::string missing;
    for (int i = 0; i < 8; i++) {
        at[i] = api->HostSym ? api->HostSym(need[i]) : 0;
        if (!at[i] && i != 5) missing += missing.empty() ? need[i] : std::string(", ") + need[i];   // (5, text input: optional, below)
    }
    auto ver = api->HostSym ? reinterpret_cast<VersionFn>(api->HostSym("hos_version")) : nullptr;
    const char* v = ver ? ver() : nullptr;
    if (!missing.empty() || !api->HookHost) {
        g_blocked = "the port's keyboard and mouse calls were not found (see the input line at the start)";
        UiLog("input: %s not in this port (%s; written against Hookshot v2.3.2): no keyboard or mouse for the menu, it stays closed",
              api->HookHost ? missing.c_str() : "HookHost", v ? v : "no hos_version");
        return;
    }
    f_windowSize = reinterpret_cast<WindowSizeFn>(at[4]); f_textInput = reinterpret_cast<TextInputFn>(at[5]);
    f_sdlLoad = reinterpret_cast<SdlLoadFn>(at[6]); f_post = reinterpret_cast<PostFn>(at[7]);
    o_window = reinterpret_cast<WindowFn>(api->HookHost("hsml-ui", at[3], reinterpret_cast<void*>(D_window)));
    o_keys = reinterpret_cast<KeysFn>(api->HookHost("hsml-ui", at[2], reinterpret_cast<void*>(D_keys)));
    o_poll = reinterpret_cast<PollFn>(api->HookHost("hsml-ui", at[1], reinterpret_cast<void*>(D_poll)));
    o_wait = reinterpret_cast<WaitFn>(api->HookHost("hsml-ui", at[0], reinterpret_cast<void*>(D_wait)));
    if (!o_window || !o_keys || !o_poll || !o_wait) {   // (a hook that failed is not installed; those that were pass all through)
        g_blocked = "the port's keyboard and mouse calls could not be hooked (see the input line at the start)";
        UiLog("input: hooks on the port's event calls failed (window %d, keys %d, poll %d, wait %d): no keyboard or mouse for the menu, it stays closed",
              o_window != nullptr, o_keys != nullptr, o_poll != nullptr, o_wait != nullptr);
        return;
    }
    g_inputOff = false;
    // Triforce v0.8.1 and ReLink v0.7.9.4 have no hos_sdl_text_input: the menu works without it (f_textInput is checked
    // where it is called); only typed text depends on what the port's SDL does by itself
    if (!at[5]) UiLog("input: hos_sdl_text_input not in this port: the menu opens; typing a value into a field may not work");
    UiLog("input: the port's SDL events and key table hooked (hos_sdl_wait_event, hos_sdl_poll_event, hos_sdl_keys, hos_sdl_window); port %s%s",
          v ? v : "(no hos_version)", v && !strncmp(v, "v2.3.2", 6) ? "" : "; written against v2.3.2: the event layout is checked on the first event");
}

// ---- ImGui's platform side: no window of its own here (the events above feed it) ----
bool OsWindowReady() { return true; }
void OsImguiInit() { ImGui::GetIO().BackendPlatformName = "hsml-ui (Linux, the port's SDL events)"; }
void OsImguiNewFrame() {
    static unsigned long long last;
    unsigned long long now = GetTickCount64();
    ImGui::GetIO().DeltaTime = last && now > last ? static_cast<float>(now - last) / 1000.f : 1.f / 60;
    last = now;
}
void OsImguiShutdown() {}
PFN_vkVoidFunction OsInstanceFn(const char*) { return nullptr; }   // (no surface to look at: the events are the port's)
void OsSwapchain(const VkSwapchainCreateInfoKHR*) {}

// ---- the menu's buttons: links, folders, Copy ----
// xdg-open, without LD_PRELOAD (stage 0 takes itself out of the environment at start; whatever a launcher put there
// is not for a browser or a file manager either); its end is waited for on a thread of its own (no zombie)
bool Open(const char* what) {
    std::vector<char*> env;
    for (char** e = environ; e && *e; e++) if (strncmp(*e, "LD_PRELOAD=", 11)) env.push_back(*e);
    env.push_back(nullptr);
    char prog[] = "xdg-open";
    char* argv[] = {prog, const_cast<char*>(what), nullptr};
    pid_t pid = 0;
    if (posix_spawnp(&pid, prog, nullptr, nullptr, argv, env.data()) != 0) return false;
    std::thread([pid]() { int st; waitpid(pid, &st, 0); }).detach();
    return true;
}
bool OsOpenUrl(const char* url) {
    if (!url || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) return false;
    bool ok = Open(url);
    UiLog("menu: link %s %s", url, ok ? "opened (xdg-open)" : "could not be opened (no xdg-open?)");
    return ok;
}
// (render thread: SDL's clipboard is the main thread's, the next event call sets it)
bool OsCopyText(const char* text) {
    std::lock_guard<std::mutex> l(g_clipMu);
    g_clip = text;
    g_clipWanted = true;
    return true;
}
// hsml.log's folder in the file manager (xdg-open selects no file): <game>, the core's own path
bool OsShowLogFile() {
    char log[MAX_PATH];
    snprintf(log, sizeof log, "%s/hsml.log", g_api->gameDir);
    bool ok = Open(g_api->gameDir);
    UiLog("menu: %s: its folder %s", log, ok ? "opened in the file manager (xdg-open)" : "could not be opened (no xdg-open?)");
    return ok;
}
// a mod's folder in the file manager: only a folder under <game>/mods/ (the menu passes the path the core reported)
bool OsOpenFolder(const char* dir) {
    char mods[MAX_PATH];
    int n = snprintf(mods, sizeof mods, "%s/mods/", g_api->gameDir);
    DWORD a = dir ? GetFileAttributesA(dir) : INVALID_FILE_ATTRIBUTES;
    bool inside = dir && n > 0 && strncmp(dir, mods, static_cast<size_t>(n)) == 0 && !strstr(dir, "..") && dir[n] && !strchr(dir + n, '/');
    if (!inside || a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) { UiLog("menu: folder not opened (not a mod folder): %s", dir ? dir : ""); return false; }
    bool ok = Open(dir);
    UiLog("menu: folder %s %s", dir, ok ? "opened (xdg-open)" : "could not be opened (no xdg-open?)");
    return ok;
}

// Sharp text: the first of these sans fonts the system has (none shipped); none: the Text row is hidden, as on Windows
// without Segoe UI. Their sizes differ from Segoe UI's: the layout checks (ui-check) run with Classic text
void OsFont() {
    const char* name = "";
    const char* path = FindSansFont(&name);
    snprintf(g_fontPath, sizeof g_fontPath, "%s", path ? path : "");
    g_fontName = name;
    if (g_fontPath[0]) UiLog("text: Sharp can use %s (%s)", g_fontName, g_fontPath);
    else UiLog("text: no system sans font found (DejaVu, Noto, Liberation): Classic only, the Text row is hidden");
}
bool OsSelfPath(char* out, int cap) {
    Dl_info di{};
    if (!dladdr(reinterpret_cast<void*>(&OsSelfPath), &di) || !di.dli_fname) { out[0] = 0; return false; }
    // (dladdr answers the name dlopen was given: the core's is absolute, a relative one would be read from the Vulkan
    // loader's current folder. The loader's dlopen of the full path finds this same object: glibc knows a loaded file
    // by its device and inode)
    char full[PATH_MAX];
    snprintf(out, static_cast<size_t>(cap), "%s", realpath(di.dli_fname, full) ? full : di.dli_fname);
    return true;
}
void OsJsonPath(const char* path, char* esc, int cap) {
    int k = 0;
    for (const char* p = path; *p && k < cap - 2; p++) { if (*p == '\\' || *p == '"') esc[k++] = '\\'; esc[k++] = *p; }
    esc[k] = 0;
}
// The Vulkan loader finds the layer's manifest through VK_LAYER_PATH, which every loader reads (VK_ADD_LAYER_PATH,
// what Windows uses, came with loader 1.3.234: Ubuntu 22.04 has 1.3.204). VK_LAYER_PATH replaces the folders the loader
// searches for explicit layers, so they are named after ours (as the loader's own list: XDG config, /etc, XDG data);
// one the environment set is kept, ours appended. Only VK_LAYER_PATH: the manifest named twice (it and
// VK_ADD_LAYER_PATH) would be listed twice by a newer loader. hookshot_env.txt can't change these (the port takes
// only RX_, HOS_, HOOKSHOT_, EDEN_, NVN_ and SDL_ names from it), and the environment it reads comes after this
// (HsmlUiStart runs in stage 0's constructor, before main). Lists take ':', the enable filter ','
void OsLayerEnv(const char* dir, const char* layer) {
    auto add = [](const char* var, const std::string& val, char sep) {
        const char* old = getenv(var);
        std::string nv = old && *old ? std::string(old) + sep + val : val;
        setenv(var, nv.c_str(), 1);
    };
    const char* had = getenv("VK_LAYER_PATH");
    if (had && *had) add("VK_LAYER_PATH", dir, ':');
    else {
        std::string p = dir;
        auto env = [](const char* n, const char* otherwise) { const char* v = getenv(n); return std::string(v && *v ? v : otherwise); };
        std::string home = env("HOME", "");
        std::vector<std::string> bases;
        bases.push_back(env("XDG_CONFIG_HOME", (home + "/.config").c_str()));
        for (std::string s = env("XDG_CONFIG_DIRS", "/etc/xdg") + ":"; !s.empty(); s.erase(0, s.find(':') + 1)) bases.push_back(s.substr(0, s.find(':')));
        bases.push_back("/etc");
        bases.push_back(env("XDG_DATA_HOME", (home + "/.local/share").c_str()));
        for (std::string s = env("XDG_DATA_DIRS", "/usr/local/share:/usr/share") + ":"; !s.empty(); s.erase(0, s.find(':') + 1)) bases.push_back(s.substr(0, s.find(':')));
        for (const std::string& b : bases) if (!b.empty() && b[0] == '/') p += ":" + b + "/vulkan/explicit_layer.d";
        setenv("VK_LAYER_PATH", p.c_str(), 1);
    }
    add("VK_INSTANCE_LAYERS", layer, ':');
    add("VK_LOADER_LAYERS_ENABLE", layer, ',');
    UiLog("layer: VK_LAYER_PATH %s %s (VK_LOADER_DEBUG=layer in the game's environment shows whether the Vulkan loader takes it)",
          had && *had ? "kept, with" : "set to", had && *had ? dir : getenv("VK_LAYER_PATH"));
}

}  // namespace hsmlui

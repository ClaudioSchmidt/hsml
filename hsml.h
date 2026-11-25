// HSML: code mod loader API for static recompiles of the game (Hookshot, Longshot, Triforce, ReLink, ...; C, versioned).
// The loader core is <game>\hsml\hsml.dll. A small proxy DLL with the name of a system DLL the port imports loads it at
// start (mfplat.dll in the game folder and bin\: see README.md) and passes every system call on to System32. The core reads the
// exe's f_<guest addr> symbols once and loads each <game>\mods\<name>\hsml\*.dll and ...\hookshot\*.dll (folders
// starting with - or _ are off), then calls the DLL's export
//     extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir);   // 0 = not installed
// Guest functions are `f(Ctx* rcx)` (x0.. at ctx+0, lr +0xf0, sp +0xf8, v0.. +0x110); guest memory at host =
// guest + memBase.
#pragma once
#include <stdint.h>

#define HSML_VERSION 3

// ---- the shared menu (version 3; <game>\hsml\hsml-ui.dll, spec: CLAUDE.md) -------------------------------------------
// One window for all mods: a list of the installed mods and, per mod, the page it registers here. The page is drawn
// with Dear ImGui into the menu's context: the mod links the SDK's ImGui (same version, sdk/hsml_imconfig.h) and uses
// sdk/hsml_menu.hpp, which fills these structs. Without hsml-ui.dll MenuRegister returns 0 and the mod runs unchanged.
typedef struct HsmlMenuFrame {   // what Draw gets, every frame the page shows
    uint32_t size;               // sizeof(HsmlMenuFrame) of the menu
    void* imguiContext;                               // ImGuiContext*: ImGui::SetCurrentContext
    void* (*imguiAlloc)(size_t size, void* user);     // ImGui::SetAllocatorFunctions(imguiAlloc, imguiFree, imguiAllocUser)
    void (*imguiFree)(void* ptr, void* user);
    void* imguiAllocUser;
    float scale;                 // Menu size, 1.5 = 150 % (already in ImGui's style)
} HsmlMenuFrame;

typedef struct HsmlMenuPage {
    uint32_t size;               // sizeof(HsmlMenuPage) of the mod
    const char* imguiVersion;    // IMGUI_VERSION the mod was built with
    uint32_t imguiSizes[8];      // sizeof ImGuiIO, ImGuiStyle, ImVec2, ImVec4, ImDrawVert, ImDrawIdx, ImGuiContext, ImGuiWindow
    void (*Draw)(void* user, const HsmlMenuFrame* frame);   // the mod's tabs and rows, inside the menu's window (render thread)
    int (*Dirty)(void* user);    // 1 = changes not saved yet (may be 0: no Save button)
    void (*Save)(void* user);    // the Save button (may be 0)
    void* user;
    // ---- added later in version 3 (the menu reads them only when `size` covers them; each may be 0) ----
    // Something on the game's picture while the menu is closed too (a crosshair): drawn every frame OverlayWanted says 1,
    // menu open or not, on the render thread. ImGui's background draw list only (ImGui::GetBackgroundDrawList), no windows
    void (*Overlay)(void* user, const HsmlMenuFrame* frame);
    int (*OverlayWanted)(void* user);   // 1 = Overlay has something to draw now (asked every frame: keep it cheap)
    // The game window's keyboard and wheel, from the menu's one window hook (window thread), menu open or not:
    // HSML_IN_KEY_DOWN (a = virtual key, the first press only, not its repeats), HSML_IN_KEY_UP (a = virtual key),
    // HSML_IN_WHEEL (a = the wheel's delta, 120 per notch; only while the menu is closed), HSML_IN_FOCUS_LOST (no key-up
    // will come). Return 1 for a key the mod used: the game, the menu and the other mods don't get it.
    // And the pads (game thread): HSML_IN_PAD on every change of the buttons held on all pads together (a = bits 0..31,
    // b = bits 32..63, npad bits), as read, also while the menu has the pads and the game gets none. Return 1 while the
    // mod records a button for one of its rows: the menu then does not act on that press
    int (*Input)(void* user, int kind, int a, int b);
} HsmlMenuPage;
enum { HSML_IN_KEY_DOWN = 1, HSML_IN_KEY_UP = 2, HSML_IN_WHEEL = 3, HSML_IN_FOCUS_LOST = 4, HSML_IN_PAD = 5 };

typedef struct HsmlApi {
    // ---- version 1 ----
    uint32_t version;   // HSML_VERSION of the loader; a mod checks >= what it needs
    uint32_t size;      // sizeof(HsmlApi) of the loader: fields past it are not there
    uint64_t memBase;   // host = guest + memBase
    uint64_t mainBase;  // guest address of the game's main module
    const char* gameDir;   // <game>: the exe's folder, or the one above it when the exe is in bin\ (Hookshot, ReLink)
    // host address of f_<guest>, 0 if this build of the game has no such function
    uint64_t (*HostOf)(uint64_t guest);
    // detour f_<guest> to `detour` (same signature); returns what the detour calls to go on (the original, or the
    // detour of a mod that hooked it before), 0 on failure. Several mods may hook one function: the last one runs first
    void* (*Hook)(const char* mod, uint64_t guest, void* detour);
    // line in <game>\hsml.log
    void (*Log)(const char* mod, const char* text);
    // the exe's own functions and data by symbol name (hos_*, rx_*, ...: the port's runtime), 0 if not there.
    // Not a stable interface: a port may rename or change them in any update, and forks differ
    uint64_t (*HostSym)(const char* name);
    // like Hook, for a host function (an address from HostSym)
    void* (*HookHost)(const char* mod, uint64_t host, void* detour);
    // ---- version 2 (check size > offsetof(HsmlApi, port) before reading) ----
    const char* port;      // the port, lower case: "hookshot", "longshot", "triforce", "relink", or the exe's name without .exe
    const char* exePath;   // full path of the port's exe
    const char* release;   // HSML release, "1.3.0"
    // ---- version 3 (check size > offsetof(HsmlApi, MenuRegister) before reading): the shared menu ----
    // the mod's page; call it from HsmlInit. 0 = no menu (hsml-ui.dll missing or off), or the mod's ImGui differs
    // from the menu's (logged; the mod's entry in the list says so)
    int (*MenuRegister)(const char* mod, const HsmlMenuPage* page);
    // the mod's own shortcut, any thread: opens the menu at this mod's page; closes it when it already shows that page.
    // A call right after the menu's own gesture closed it does nothing (a mod's shortcut may be the same buttons)
    void (*MenuOpenPage)(const char* mod);
    int (*MenuIsOpen)(void);
    int (*MenuTakesPad)(void);               // 1 = the menu has the pads: the game and the mods get no buttons
} HsmlApi;

typedef int (*HsmlInitFn)(const HsmlApi* api, const char* modDir);

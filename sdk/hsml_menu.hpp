// HSML shared menu, mod side (../hsml.h, version 3). A mod with a settings page:
//   - builds Dear ImGui at the SDK's version with -include sdk/hsml_imconfig.h (imgui.cpp, imgui_draw.cpp,
//     imgui_tables.cpp, imgui_widgets.cpp; no backend) and links this file's hsml_menu.cpp
//   - calls HsmlMenuRegister from HsmlInit; `draw` then runs on the render thread whenever the mod's page shows, with
//     ImGui's current context set to the menu's: plain ImGui calls, inside the menu's window (no Begin of its own needed)
// One page per mod DLL. false: no menu in this install (HSML before 2.0, hsml-ui.dll missing or off) or this DLL's
// ImGui differs from the menu's; the mod runs on with its settings file.
#pragma once
#include "../hsml.h"

// Optional parts (each may be null; see HsmlMenuPage in ../hsml.h): overlay = something on the game's picture while
// overlayWanted says 1, menu open or not (ImGui's background draw list only); input = the game window's keys and wheel
struct HsmlMenuExtra {
    void (*overlay)(void* user);
    int (*overlayWanted)(void* user);
    int (*input)(void* user, int kind, int a, int b);   // HSML_IN_*; 1 = this key (or pad press) is the mod's, nobody else gets it
};
bool HsmlMenuRegister(const HsmlApi* api, const char* mod, void (*draw)(void* user), int (*dirty)(void* user) = nullptr,
                      void (*save)(void* user) = nullptr, void* user = nullptr, const HsmlMenuExtra* extra = nullptr);
float HsmlMenuScale();              // Menu size while drawing (1.5 = 150 %)
void HsmlMenuOpen();                // the mod's own shortcut: the menu at this mod's page, or closed when it shows it; any thread
bool HsmlMenuIsOpen();
bool HsmlMenuTakesPad();            // the menu is open and has the pads

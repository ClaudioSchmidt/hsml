// HSML core, Linux: the menu pages of Windows mods (*.dll). A DLL registers a HsmlMenuPage whose functions are Windows x64
// code; the core's menu calls them as System V code and draws them with its own Dear ImGui. This file builds the page the
// menu gets (every function of it a System V entry that calls the DLL's function the Windows way), gives the DLL's Draw and
// Overlay a frame whose allocator is callable from Windows code, and, while a DLL's page runs inside the menu's ImGui
// frame, puts Windows-callable entries in the ImGuiPlatformIO function pointers the DLL's ImGui would call (clipboard,
// open in shell, IME), restoring the menu's own right after. Built with the menu's ImGui flags (build.sh: IMFLAGS), as
// it reads the ImGui structs.
#pragma once
#include "../../../hsml.h"

namespace pe {

// BrMenuRegister: the DLL's page (untrusted: `size` is honoured, nothing past it is read, a NULL Draw is refused) goes to
// core->MenuRegister as a page of System V entries. Returns what the core returned, 0 when the page was refused here.
int PageRegister(const HsmlApi* core, const char* mod, const HsmlMenuPage* winPage);
// BrMenuOpenPage: forwarded to core->MenuOpenPage.
void PageOpen(const HsmlApi* core, const char* mod);

}  // namespace pe

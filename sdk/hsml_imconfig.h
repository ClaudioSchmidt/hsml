// Dear ImGui's configuration for everything that draws into the HSML menu: hsml-ui.dll and every mod with a page.
// Force-included into each ImGui and menu file (-include sdk/hsml_imconfig.h). It must be the same on both sides:
// the mod's ImGui code works on the menu's context, so the structs must match (MenuRegister checks their sizes).
// An assert is logged once per site instead of ending the game: each DLL defines HsmlImAssert (hsml_menu.cpp for mods).
#pragma once
#ifdef __cplusplus
extern "C"
#endif
void HsmlImAssert(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : HsmlImAssert(#_EXPR, __FILE__, __LINE__))
#define IMGUI_DISABLE_DEMO_WINDOWS

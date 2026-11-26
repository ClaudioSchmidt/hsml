// Dear ImGui's configuration for every Switch mod that carries the Mod Menu (the mod's build copies this file over
// ImGui's imconfig.h). It must be this one file in every mod: a mod's ImGui code draws into the hosting module's
// context, so the structs must match (hsui::Register checks their sizes).
// sdk/hsml_imconfig.h (PC) plus: no files, no shell, no debug tools. An assert is logged once per site instead of
// ending the game: HsmlImAssert is sdk/hsml_menu.cpp's.
#pragma once
#ifdef __cplusplus
extern "C"
#endif
void HsmlImAssert(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : HsmlImAssert(#_EXPR, __FILE__, __LINE__))
#define IMGUI_DISABLE_DEMO_WINDOWS
#define IMGUI_DISABLE_DEBUG_TOOLS
#define IMGUI_DISABLE_FILE_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS

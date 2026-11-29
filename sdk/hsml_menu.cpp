// HSML shared menu, mod side: see hsml_menu.hpp.
#include <cstddef>
#include <cstdio>
#include "imgui.h"
#include "imgui_internal.h"
#include "hsml_menu.hpp"

namespace {
const HsmlApi* g_api;
const char* g_mod = "mod";
HsmlMenuPage g_page;
void (*g_draw)(void*);
void (*g_overlay)(void*);
float g_scale = 1.5f;

bool HasMenu(const HsmlApi* a) {
    return a && a->version >= 3 && a->size > offsetof(HsmlApi, MenuTakesPad) && a->MenuRegister;
}
// the menu's context and allocator for this DLL's copy of ImGui, then the mod's rows
void Draw(void* user, const HsmlMenuFrame* f) {
    if (!f || !f->imguiContext) return;
    ImGui::SetAllocatorFunctions(f->imguiAlloc, f->imguiFree, f->imguiAllocUser);
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(f->imguiContext));
    g_scale = f->scale;
    g_draw(user);
}
void Overlay(void* user, const HsmlMenuFrame* f) {
    if (!f || !f->imguiContext || !g_overlay) return;
    ImGui::SetAllocatorFunctions(f->imguiAlloc, f->imguiFree, f->imguiAllocUser);
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(f->imguiContext));
    g_overlay(user);
}
}  // namespace

extern "C" void HsmlImAssert(const char* expr, const char* file, int line) {
    static const char* seenF[32]; static int seenL[32], seen;
    for (int i = 0; i < seen; i++) if (seenF[i] == file && seenL[i] == line) return;
    if (seen < 32) { seenF[seen] = file; seenL[seen] = line; seen++; }
    char b[512]; snprintf(b, sizeof b, "imgui assert (not fatal): %s at %s:%d", expr, file, line);
    if (g_api && g_api->Log) g_api->Log(g_mod, b);
}

bool HsmlMenuRegister(const HsmlApi* api, const char* mod, void (*draw)(void*), int (*dirty)(void*), void (*save)(void*), void* user,
                      const HsmlMenuExtra* extra) {
    if (!draw || !HasMenu(api)) return false;
    g_api = api; g_mod = mod; g_draw = draw;
    g_page = {};
    g_page.size = sizeof g_page;
    g_page.imguiVersion = IMGUI_VERSION;
    const uint32_t sizes[8] = {sizeof(ImGuiIO), sizeof(ImGuiStyle), sizeof(ImVec2), sizeof(ImVec4), sizeof(ImDrawVert),
                               sizeof(ImDrawIdx), sizeof(ImGuiContext), sizeof(ImGuiWindow)};
    for (int i = 0; i < 8; i++) g_page.imguiSizes[i] = sizes[i];
    g_page.Draw = Draw; g_page.Dirty = dirty; g_page.Save = save; g_page.user = user;
    if (extra) {
        g_overlay = extra->overlay;
        if (extra->overlay) { g_page.Overlay = Overlay; g_page.OverlayWanted = extra->overlayWanted; }
        g_page.Input = extra->input;
    }
    return api->MenuRegister(mod, &g_page) != 0;
}
float HsmlMenuScale() { return g_scale; }
void HsmlMenuOpen() { if (HasMenu(g_api) && g_api->MenuOpenPage) g_api->MenuOpenPage(g_mod); }
bool HsmlMenuIsOpen() { return HasMenu(g_api) && g_api->MenuIsOpen && g_api->MenuIsOpen() != 0; }
bool HsmlMenuTakesPad() { return HasMenu(g_api) && g_api->MenuTakesPad && g_api->MenuTakesPad() != 0; }

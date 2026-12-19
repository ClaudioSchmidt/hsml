// sh build.sh linux test-pe: a mod DLL with a menu page, built as a real mod is: the SDK's sdk/hsml_menu.cpp and the vendored
// Dear ImGui (sdk/hsml_imconfig.h) compiled in and linked statically, with mingw g++ and with llvm-mingw. Registered through
// HsmlMenuRegister (Draw, Dirty, Save, Overlay, OverlayWanted, Input); every call logs "[pg] ..." with what it saw.
// The stand-in menu (pageui.cpp) draws the page in a real ImGui context. When the mod's folder name holds "pgthrow", Draw
// throws a C++ exception instead (the crash guard's line, in a process of its own).
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "imgui.h"
#include "hsml_menu.hpp"

static const HsmlApi* g_api;
static bool g_throw, g_nest, g_small, g_stale;
static int g_draws, g_saves, g_dirty;

static void Say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Say(const char* fmt, ...) {
    char t[400];
    va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    g_api->Log("pg", t);
}

static void Draw(void* user) {
    if (g_throw) throw 5;
    if (g_small) {   // pgsmall: the menu's frame ends before imguiAllocUser: no allocator may have been handed over
        if (++g_draws == 1) {
            ImGuiMemAllocFunc a; ImGuiMemFreeFunc f; void* u;
            ImGui::GetAllocatorFunctions(&a, &f, &u);
            Say("Draw: allocator functions handed over: %s", a || f ? "some" : "none");
        }
        return;
    }
    // the first row is the link the stand-in menu clicks: frames 2 and 3 press and release the mouse on it
    ImGui::TextLinkOpenURL("link", "https://example.invalid/pg");
    if (++g_draws == 1) {
        ImGuiPlatformIO& p = ImGui::GetPlatformIO();
        Say("Draw: user %s, platform pointers set: get %d set %d open %d ime %d", user == &g_draws ? "ok" : "WRONG",
            p.Platform_GetClipboardTextFn != nullptr, p.Platform_SetClipboardTextFn != nullptr, p.Platform_OpenInShellFn != nullptr,
            p.Platform_SetImeDataFn != nullptr);
        ImGui::SetClipboardText("pg round trip");
        const char* t = ImGui::GetClipboardText();
        Say("Draw: clipboard round trip: \"%s\"", t ? t : "(null)");
        void* m = ImGui::MemAlloc(100);
        std::memset(m, 0xAB, 100);
        ImGui::MemFree(m);
        Say("Draw: ImGui's allocator gave 100 bytes and took them back");
        Say("Draw: allocator functions handed over: some");
    }
}
// Dirty and Save run outside the frame calls: they must see the menu's own platform pointers (never the loader's thunks), on
// any thread. (pgstale: the context this DLL's ImGui points at may be freed, so nothing of it is read there.)
static void Sees(const char* who) {
    if (g_stale || !ImGui::GetCurrentContext()) { Say("%s sees no context", who); return; }
    ImGuiPlatformIO& p = ImGui::GetPlatformIO();
    Say("%s sees get=%p set=%p open=%p ime=%p", who, reinterpret_cast<void*>(p.Platform_GetClipboardTextFn),
        reinterpret_cast<void*>(p.Platform_SetClipboardTextFn), reinterpret_cast<void*>(p.Platform_OpenInShellFn),
        reinterpret_cast<void*>(p.Platform_SetImeDataFn));
}
static int Dirty(void*) { Sees("Dirty"); return ++g_dirty == 1 ? 7 : 1; }
static void Save(void*) { g_saves++; Sees("Save"); Say("Save: %d", g_saves); }
static void Overlay(void*) {
    Say("Overlay: ran with a current context: %d", ImGui::GetCurrentContext() != nullptr);
    if (g_nest) { const char* t = ImGui::GetClipboardText(); Say("Overlay: clipboard get from it: \"%s\"", t ? t : "(null)"); }
}
static int OverlayWanted(void*) { return 1; }
static int Input(void*, int kind, int a, int b) { Say("Input: kind %d a %d b %d", kind, a, b); return kind == HSML_IN_KEY_DOWN ? 1 : 0; }

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* dir) {
    g_api = api;
    g_throw = dir && std::strstr(dir, "pgthrow") != nullptr;
    g_nest = dir && std::strstr(dir, "pgnest") != nullptr;
    g_small = dir && std::strstr(dir, "pgsmall") != nullptr;
    g_stale = dir && std::strstr(dir, "pgstale") != nullptr;
    HsmlMenuExtra extra = {Overlay, OverlayWanted, Input};
    bool r = HsmlMenuRegister(api, "pgdll", Draw, Dirty, Save, &g_draws, &extra);
    Say("HsmlMenuRegister returned %d", r);
    return 1;
}

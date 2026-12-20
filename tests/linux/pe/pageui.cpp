// sh build.sh linux test-pe: a stand-in for hsml-ui.so that, unlike the other stand-ins, owns a real Dear ImGui context
// (the vendored one, built like the menu's) and drives the pages that .dll mods register: what the menu does on the render
// thread, in miniature. It runs inside HsmlUiRegister (the DLL's HsmlInit thread then is its "render thread") for a page
// named pgdll*; any other page is only logged ("HsmlUiRegister called for <folder>/<mod> ...") so the refusal cases can show
// that nothing reached it. Every result goes to hsml.log through the API's Log, prefixed "pageui:".
// The menu's own platform functions are installed in ImGuiPlatformIO here: a clipboard that keeps its text, an
// open-in-shell that only logs the address (nothing is opened) and an IME stub; each of them logs how many of the four
// pointers it found swapped out while it ran (it is called through a Windows-callable entry while a DLL page runs).
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <sys/mman.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "../../../hsml.h"

static const HsmlApi* g_api;
static ImGuiContext* g_ctx;
static std::string g_clip;
static bool g_inPage;
static int g_allocs, g_frees;
static int g_imeCalls;
static const HsmlMenuPage* g_pg;
static HsmlMenuFrame g_fr;
static bool g_nestArm;      // pgnest: the next clipboard get calls the page's Overlay again, from inside the first Overlay
static bool g_stale;        // pgstale: a context lives in pages that become unreadable when it is freed (a write into it is a SIGSEGV)
static void* g_ctxMem;
static size_t g_ctxLen;

static void Say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Say(const char* fmt, ...) {
    char t[400];
    va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    g_api->Log("pageui", t);
}

static const char* UiGet(ImGuiContext*);
static void UiSet(ImGuiContext*, const char*);
static bool UiOpen(ImGuiContext*, const char*);
static void UiIme(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*);
static int Foreign() {   // how many of the four pointers are not this file's own (called from inside a platform function)
    ImGuiPlatformIO& p = g_ctx->PlatformIO;
    return (p.Platform_GetClipboardTextFn != &UiGet) + (p.Platform_SetClipboardTextFn != &UiSet) +
           (p.Platform_OpenInShellFn != &UiOpen) + (p.Platform_SetImeDataFn != &UiIme);
}
static const char* UiGet(ImGuiContext*) {
    if (g_nestArm) {
        g_nestArm = false;
        Say("nested Overlay call from inside the clipboard getter");
        g_pg->Overlay(g_pg->user, &g_fr);
        Say("nested Overlay returned");
    }
    Say("clipboard get (%d of 4 platform pointers are swapped while this runs)", Foreign()); return g_clip.c_str();
}
static void UiSet(ImGuiContext*, const char* t) { g_clip = t ? t : ""; Say("clipboard set \"%s\" (%d of 4 swapped)", g_clip.c_str(), Foreign()); }
static bool UiOpen(ImGuiContext*, const char* u) { Say("open-in-shell \"%s\" (%d of 4 swapped; nothing is opened)", u ? u : "(null)", Foreign()); return true; }
static void UiIme(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*) { g_imeCalls++; }

static void* CountAlloc(size_t n, void*) {
    if (g_inPage) g_allocs++;
    if (g_stale && n == sizeof(ImGuiContext)) {   // the context itself: page-aligned, so that freeing it can make it unreadable
        g_ctxLen = (n + 4095) & ~static_cast<size_t>(4095);
        g_ctxMem = mmap(nullptr, g_ctxLen, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        return g_ctxMem == MAP_FAILED ? nullptr : g_ctxMem;
    }
    return ::operator new(n);
}
static void CountFree(void* p, void*) {
    if (g_inPage && p) g_frees++;
    if (g_stale && p && p == g_ctxMem) { mprotect(p, g_ctxLen, PROT_NONE); return; }   // (kept, unreadable: a stale use faults)
    ::operator delete(p);
}

extern "C" __attribute__((visibility("default"))) void HsmlImAssert(const char* expr, const char* file, int line) {
    Say("imgui assert in the menu's copy: %s at %s:%d", expr, file, line);
}

// what a .so page does in the same frame: it must see exactly the menu's own pointers
static void SoPage() {
    Say("so page: the platform pointers are the menu's own: %s", Foreign() == 0 ? "yes" : "NO");
}

static void Setup() {   // a new context, current, with the menu's own platform functions
    g_ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800, 600);
    io.IniFilename = nullptr;
    unsigned char* px; int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGuiPlatformIO& p = ImGui::GetPlatformIO();
    p.Platform_GetClipboardTextFn = &UiGet; p.Platform_SetClipboardTextFn = &UiSet;
    p.Platform_OpenInShellFn = &UiOpen; p.Platform_SetImeDataFn = &UiIme;
    g_fr.imguiContext = g_ctx;
}

static void Drive(const HsmlMenuPage* pg, const char* folder) {
    const bool nest = strstr(folder, "pgnest") != nullptr, small = strstr(folder, "pgsmall") != nullptr;
    g_stale = strstr(folder, "pgstale") != nullptr;
    g_pg = pg;
    ImGui::SetAllocatorFunctions(CountAlloc, CountFree, nullptr);
    Setup();
    ImGuiIO& io = ImGui::GetIO();
    ImGuiPlatformIO& p = ImGui::GetPlatformIO();
    HsmlMenuFrame& fr = g_fr;
    // (pgsmall: a menu frame whose size ends before imguiAllocUser: the page's copy must not carry the raw allocator pointers)
    fr.size = small ? static_cast<uint32_t>(offsetof(HsmlMenuFrame, imguiAllocUser)) : sizeof fr;
    fr.scale = 1.0f;
    ImGui::GetAllocatorFunctions(&fr.imguiAlloc, &fr.imguiFree, &fr.imguiAllocUser);
    Say("own platform pointers get=%p set=%p open=%p ime=%p", reinterpret_cast<void*>(p.Platform_GetClipboardTextFn),
        reinterpret_cast<void*>(p.Platform_SetClipboardTextFn), reinterpret_cast<void*>(p.Platform_OpenInShellFn),
        reinterpret_cast<void*>(p.Platform_SetImeDataFn));
    Say("page: size %u, version \"%s\", sizes %u %u %u %u %u %u %u %u", pg->size, pg->imguiVersion ? pg->imguiVersion : "(null)",
        pg->imguiSizes[0], pg->imguiSizes[1], pg->imguiSizes[2], pg->imguiSizes[3], pg->imguiSizes[4], pg->imguiSizes[5],
        pg->imguiSizes[6], pg->imguiSizes[7]);
    Say("page: Dirty %s, Save %s, Overlay %s, OverlayWanted %s, Input %s", pg->Dirty ? "set" : "null", pg->Save ? "set" : "null",
        pg->Overlay ? "set" : "null", pg->OverlayWanted ? "set" : "null", pg->Input ? "set" : "null");
    // frames 0..4: the mouse moves onto the page's first row (a link) in frame 1, presses in 2, lets go in 3
    for (int f = 0; f < 5; f++) {
        if (f == 1) io.AddMousePosEvent(25, 24);
        if (f == 2) io.AddMouseButtonEvent(0, true);
        if (f == 3) io.AddMouseButtonEvent(0, false);
        io.DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 300));
        ImGui::Begin("pageui", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
        void* g0 = reinterpret_cast<void*>(pio.Platform_GetClipboardTextFn);
        g_inPage = true;
        if (f == 0 && pg->Dirty) Say("Dirty (outside a frame call) = %d", pg->Dirty(pg->user));
        pg->Draw(pg->user, &fr);
        g_inPage = false;
        bool back = pio.Platform_GetClipboardTextFn == &UiGet && pio.Platform_SetClipboardTextFn == &UiSet &&
                    pio.Platform_OpenInShellFn == &UiOpen && pio.Platform_SetImeDataFn == &UiIme && reinterpret_cast<void*>(&UiGet) == g0;
        if (f == 0) Say("after Draw the platform pointers are the menu's own again: %s", back ? "yes" : "NO");
        else if (!back) Say("after Draw (frame %d) the platform pointers are NOT the menu's own", f);
        if (f == 0) {
            SoPage();
            g_inPage = true;
            if (pg->Dirty) Say("Dirty (after a Draw) = %d", pg->Dirty(pg->user));
            if (pg->Save) { pg->Save(pg->user); Say("Save returned; the platform pointers are the menu's own: %s", Foreign() == 0 ? "yes" : "NO"); }
            if (pg->Dirty && pg->Save) {   // from another thread, and with a user value that is not this page's
                int d = 0;
                std::thread th([&] { d = pg->Dirty(pg->user); pg->Save(pg->user); });
                th.join();
                Say("from another thread: Dirty = %d, Save returned", d);
                int d0 = pg->Dirty(nullptr), d1 = pg->Dirty(&g_inPage);
                pg->Save(nullptr); pg->Save(&g_inPage);
                pg->Draw(nullptr, &fr); pg->Draw(&g_inPage, &fr);
                if (pg->Overlay) { pg->Overlay(nullptr, &fr); pg->Overlay(&g_inPage, &fr); }
                int ow = pg->OverlayWanted ? pg->OverlayWanted(nullptr) + pg->OverlayWanted(&g_inPage) : 0;
                int in = pg->Input ? pg->Input(nullptr, HSML_IN_KEY_DOWN, 65, 0) + pg->Input(&g_inPage, HSML_IN_KEY_DOWN, 65, 0) : 0;
                Say("bad user: Dirty(NULL) = %d, Dirty(unknown) = %d", d0, d1);
                Say("bad user: Save, Draw, Overlay with NULL or unknown user returned; OverlayWanted + Input = %d", ow + in);
            }
            g_nestArm = nest;
            if (pg->Overlay) pg->Overlay(pg->user, &fr);
            g_nestArm = false;
            if (pg->OverlayWanted) Say("OverlayWanted = %d", pg->OverlayWanted(pg->user));
            if (pg->Input) Say("Input(KEY_DOWN, 65, 0) = %d, Input(KEY_UP, 65, 0) = %d", pg->Input(pg->user, HSML_IN_KEY_DOWN, 65, 0),
                               pg->Input(pg->user, HSML_IN_KEY_UP, 65, 0));
            g_inPage = false;
            Say("after Save and Overlay the platform pointers are the menu's own: %s", Foreign() == 0 ? "yes" : "NO");
        }
        ImGui::End();
        ImGui::EndFrame();
    }
    if (g_stale) {
        // the menu's context goes (the device is rebuilt) and a new one comes; the page's Dirty and Save come between, and after
        ImGui::DestroyContext(g_ctx);
        g_ctx = nullptr;
        Say("stale: the menu's context is destroyed");
        int d = pg->Dirty(pg->user);
        pg->Save(pg->user);
        Say("stale: Dirty = %d, Save returned (the destroyed context was not touched)", d);
        Setup();
        ImGui::GetIO().DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 300));
        ImGui::Begin("pageui2", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        pg->Draw(pg->user, &fr);
        ImGui::End();
        ImGui::EndFrame();
        d = pg->Dirty(pg->user);
        pg->Save(pg->user);
        Say("stale: after the new context, Dirty = %d, Save returned", d);
        Say("stale: the new context's platform pointers are the menu's own: %s", Foreign() == 0 ? "yes" : "NO");
    }
    Say("allocator: %d allocations and %d frees by the DLL through the menu's allocator", g_allocs, g_frees);
    Say("ime calls: %d", g_imeCalls);
    ImGui::DestroyContext(g_ctx);
    g_ctx = nullptr;
    Say("done");
}

extern "C" {
__attribute__((visibility("default"))) int HsmlUiStart(const HsmlApi* api) { g_api = api; return 1; }
__attribute__((visibility("default"))) void HsmlUiMod(const char*, const char*, int) {}
__attribute__((visibility("default"))) int HsmlUiRegister(const char* folder, const char* mod, const HsmlMenuPage* pg) {
    if (!strncmp(mod, "pgneg-refuse", 12)) return 0;   // (the menu declines these: nothing to log, 300 of them come)
    Say("HsmlUiRegister called for %s/%s, page size %u, version %s", folder, mod, pg->size, pg->imguiVersion ? pg->imguiVersion : "(null)");
    if (!strncmp(mod, "pgdll", 5)) Drive(pg, folder);
    return 1;
}
__attribute__((visibility("default"))) void HsmlUiOpenPage(const char* mod) { Say("HsmlUiOpenPage called for %s", mod); }
__attribute__((visibility("default"))) int HsmlUiIsOpen(void) { return 1; }
__attribute__((visibility("default"))) int HsmlUiTakesPad(void) { return 1; }
}

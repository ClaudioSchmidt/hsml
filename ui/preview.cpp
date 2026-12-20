// sh build.sh ui-preview: the shared menu without the game. Stands in for the core and the PC host: lists the mods of
// a mods folder (as the core would report them, nothing is loaded from there), loads one mod DLL for real (the
// example) so its page registers and draws through the API, runs the menu (menu.cpp) with pad presses and writes
// PNGs through the CPU painter (ui_paint.cpp, the one the Switch host will use).
// Usage: ui_preview <out dir> <mods dir | -> <mod dll | -> <that mod's folder (mod.txt)> [menu size %] [mod | mod-png]
// mod: the page check of any mod (sh build.sh ui-check-mod, spec test T21) instead of the example's walk: that mod's
// DLL loaded for real (its HsmlInit runs against the API below: port "offline", HostOf answers 0, Hook does nothing),
// its page opened in both list layouts, wide and 360 px wide, and every tab of its tab strip (stepped with ZR, as the
// pad does) probed for text cut off at an edge, items on top of each other and controls the pad can't reach. Lines
// "T21 ..." name a problem. mod-png: the same with a PNG per tab and layout (sh build.sh ui-preview-mod)
// Linux (sh build.sh linux ui-check / ui-check-mod): the same file; the few Windows calls (the mods folder's listing, the
// mod's library, the font, a full path) have their Linux forms beside them, PSEP is the folder separator
#ifdef _WIN32
#include <windows.h>
#define PSEP "\\"
#else
#include <dirent.h>
#include <dlfcn.h>
#include <strings.h>
#include <sys/stat.h>
#include "fonts_linux.hpp"
#include "../loader/linux/pe/pe.hpp"   // a .dll mod: the PE loader, as the core loads it
#define PSEP "/"
#define MAX_PATH 4096
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cfloat>
#include <cctype>
#include <string>
#include <vector>
#include <algorithm>
#include "imgui.h"
#include "imgui_internal.h"
#include "menu.hpp"
#include "ui_paint.hpp"
#ifdef _WIN32
#include "image_win.hpp"
#else
#include "image_linux.hpp"
#endif

static int g_asserts, g_saves;
extern "C" void HsmlImAssert(const char* expr, const char* file, int line) { g_asserts++; printf("  imgui assert: %s at %s:%d\n", expr, file, line); }

static uint32_t Crc(const unsigned char* p, size_t n) {
    static uint32_t tab[256];
    if (!tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; tab[i] = v; }
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; i++) c = tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}
static void Be32(std::vector<unsigned char>& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<unsigned char>(x >> s)); }
static void Chunk(FILE* f, const char* type, const std::vector<unsigned char>& d) {
    std::vector<unsigned char> len; Be32(len, static_cast<uint32_t>(d.size()));
    fwrite(len.data(), 1, 4, f);
    std::vector<unsigned char> b(type, type + 4);
    b.insert(b.end(), d.begin(), d.end());
    fwrite(b.data(), 1, b.size(), f);
    std::vector<unsigned char> crc; Be32(crc, Crc(b.data(), b.size()));
    fwrite(crc.data(), 1, 4, f);
}
// RGB PNG, deflate "stored" blocks (no compression: no zlib needed)
static bool WritePng(const char* path, const unsigned char* rgba, int w, int h) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const unsigned char sig[8] = {0x89, 0x50, 0x4e, 0x47, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    std::vector<unsigned char> hd;
    Be32(hd, static_cast<uint32_t>(w)); Be32(hd, static_cast<uint32_t>(h));
    hd.push_back(8); hd.push_back(2); hd.push_back(0); hd.push_back(0); hd.push_back(0);
    Chunk(f, "IHDR", hd);
    std::vector<unsigned char> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 3 + 1));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) { const unsigned char* p = rgba + (static_cast<size_t>(y) * w + x) * 4; raw.push_back(p[0]); raw.push_back(p[1]); raw.push_back(p[2]); }
    }
    std::vector<unsigned char> z = {0x78, 0x01};
    uint32_t s1 = 1, s2 = 0;
    for (unsigned char c : raw) { s1 = (s1 + c) % 65521; s2 = (s2 + s1) % 65521; }
    for (size_t i = 0; i < raw.size();) {
        size_t n = raw.size() - i > 65535 ? 65535 : raw.size() - i;
        z.push_back(i + n == raw.size() ? 1 : 0);
        z.push_back(static_cast<unsigned char>(n)); z.push_back(static_cast<unsigned char>(n >> 8));
        z.push_back(static_cast<unsigned char>(~n)); z.push_back(static_cast<unsigned char>(~n >> 8));
        z.insert(z.end(), raw.begin() + static_cast<long long>(i), raw.begin() + static_cast<long long>(i + n));
        i += n;
    }
    Be32(z, (s2 << 16) | s1);
    Chunk(f, "IDAT", z);
    Chunk(f, "IEND", {});
    return fclose(f) == 0;
}

static bool ReadText(const char* path, char* out, size_t cap) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
    return true;
}
#ifdef _WIN32
static bool Any(const char* pattern) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}
#else
static bool Any(const char* dir, const char* ext) {   // (Linux: a file *<ext> in dir)
    DIR* d = opendir(dir);
    if (!d) return false;
    bool any = false;
    size_t el = strlen(ext);
    while (dirent* e = readdir(d)) { size_t n = strlen(e->d_name); if (n > el && !strcmp(e->d_name + n - el, ext)) { any = true; break; } }
    closedir(d);
    return any;
}
#endif

// ---- the core's part of the API, as far as a mod's HsmlInit needs it here ----
static const char* g_cur;
static int MenuRegister(const char* mod, const HsmlMenuPage* p) { return hsui::Register(g_cur, mod, p); }
static void MenuOpenPage(const char* mod) { hsui::OpenPage(mod); }
static int Zero() { return 0; }
static uint64_t HostOf(uint64_t) { return 0; }
static void* Hook(const char*, uint64_t, void* detour) { return detour; }   // "hooked": nothing ever calls it here
static void ApiLog(const char* mod, const char* t) { printf("  [%s] %s\n", mod, t); }
static uint64_t HostSym(const char*) { return 0; }
static void* HookHost(const char*, uint64_t, void*) { return nullptr; }

static void HostLog(const char* t) { printf("  [hsml-ui] %s\n", t); }
static void HostSave() { g_saves++; }
static void HostKeyName(int vk, char* out, int cap) { if (vk == 0x24) snprintf(out, cap, "Pos1"); else if (vk == 0x2d) snprintf(out, cap, "Insert"); else if (vk >= 0x70 && vk <= 0x7b) snprintf(out, cap, "F%d", vk - 0x6f); else snprintf(out, cap, vk ? "key %d" : "none", vk); }
static int HostCapturing() { return 0; }
// (the CPU painter draws no images: the size only, the menu then shows where the image would sit)
static bool HostImage(const char* dir, int index, unsigned long long* tex, int* w, int* h) { *tex = 0; return img::Load(dir, index, 512, nullptr, w, h); }
static int HostImageCount(const char* dir) { return img::Count(dir); }
static char g_onoff[512] = "-";
static void HostOnOff(const char* text) { snprintf(g_onoff, sizeof g_onoff, "%s", text); }
static char g_opened[256];   // the last link the menu asked to open (the preview opens no browser)
static bool HostOpenUrl(const char* url) { snprintf(g_opened, sizeof g_opened, "%s", url); return true; }
// the Log page's stand-in ring: lines 1..40 already pushed out (the first is 41), as the core's ring after a while
struct FakeLine { uint64_t seq; int level; uint32_t ms; std::string mod, text; };
static std::vector<FakeLine> g_ring;
static bool g_ringOn = true;
static uint64_t FakeLogRead(uint64_t after, void (*line)(void*, const hsui::LogLine*), void* user) {
    if (!g_ringOn) return 0;
    if (line) for (const FakeLine& l : g_ring) if (l.seq > after) { hsui::LogLine x = {l.seq, l.level, l.ms, l.mod.c_str(), l.text.c_str()}; line(user, &x); }
    return g_ring.empty() ? 0 : g_ring.back().seq;
}
static void AddLine(int level, const char* mod, const std::string& text) {
    uint64_t seq = g_ring.empty() ? 41 : g_ring.back().seq + 1;
    g_ring.push_back({seq, level, static_cast<uint32_t>(47100000u + seq * 731u), mod, text});
}
static std::string g_copied;
static bool HostCopyText(const char* t) { g_copied = t; return true; }
static int g_logShown;
static bool HostShowLogFile() { g_logShown++; return true; }
static std::string g_folderOpened;
static bool HostOpenFolder(const char* dir) { g_folderOpened = dir; return true; }

int main(int argc, char** argv) {
    if (argc < 5) { printf("usage: ui_preview <out dir> <mods dir | -> <mod dll | -> <that mod's folder> [menu size %%] [mod | mod-png]\n"); return 255; }
    const char* outDir = argv[1];
    const char* mode = argc > 6 ? argv[6] : "";
    const bool modCheck = !strcmp(mode, "mod") || !strcmp(mode, "mod-png");
    const bool pngs = strcmp(mode, "mod") != 0;   // (the mod check alone writes no pictures: 16 runs of every tab)
    hsui::Host host{};
    host.pc = true; host.Log = HostLog; host.Save = HostSave; host.KeyName = HostKeyName; host.Capturing = HostCapturing; host.Image = HostImage; host.ImageCount = HostImageCount; host.OnOff = HostOnOff; host.OpenUrl = HostOpenUrl;
    host.LogRead = FakeLogRead; host.CopyText = HostCopyText; host.ShowLogFile = HostShowLogFile; host.OpenFolder = HostOpenFolder;
    host.sharpText = true;   // (the Text row shows; HSML_PREVIEW_SHARP=1: the pages drawn with Sharp text, as ui.cpp builds it)
    hsui::Init(host, "preview", "offline");
    if (argc > 5) hsui::g_set.menuSize = atoi(argv[5]);
    float s = static_cast<float>(hsui::g_set.menuSize) / 100.f;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    bool sharp = getenv("HSML_PREVIEW_SHARP") && atoi(getenv("HSML_PREVIEW_SHARP"));
    if (sharp) {   // Sharp text: Windows' Segoe UI at 13 px x Menu size, drawn 1:1 (ui_vk.cpp SetFont; Linux: a system sans font)
        char font[MAX_PATH + 32];
#ifdef _WIN32
        char win[MAX_PATH];
        GetWindowsDirectoryA(win, sizeof win);
        snprintf(font, sizeof font, "%s\\Fonts\\segoeui.ttf", win);
#else
        const char* sans = FindSansFont(nullptr);
        snprintf(font, sizeof font, "%s", sans ? sans : "(no DejaVu, Noto or Liberation Sans)");
#endif
        ImFontConfig fc; fc.OversampleH = 2; fc.OversampleV = 1;
        io.Fonts->Clear();
        if (!io.Fonts->AddFontFromFileTTF(font, 13.f * s, &fc)) { printf("no %s\n", font); return 255; }
        hsui::FontScale(s);
        hsui::g_set.textSharp = 1;
        printf("text: Sharp (%s at %.1f px)\n", font, 13.f * s);
    }
    unsigned char* px; int tw, th;
    io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
    uipaint::Atlas atlas = {px, tw, th, io.Fonts->TexUvWhitePixel.x, io.Fonts->TexUvWhitePixel.y};
    hsui::Style(s, true);

#ifndef _WIN32
    if (strcmp(argv[2], "-")) {   // the mods folder, as the core lists it: every folder with a mod .so (by name, as Windows lists)
        std::vector<std::string> names;
        if (DIR* dd = opendir(argv[2])) { while (dirent* e = readdir(dd)) names.push_back(e->d_name); closedir(dd); }
        std::sort(names.begin(), names.end());
        for (const std::string& nm : names) {
            const char* name = nm.c_str();
            char dir[MAX_PATH], a[MAX_PATH], b[MAX_PATH], meta[4096];
            snprintf(dir, sizeof dir, "%s/%s", argv[2], name);
            struct stat st;
            if (name[0] == '.' || stat(dir, &st) || !S_ISDIR(st.st_mode)) continue;
            snprintf(a, sizeof a, "%s/hsml", dir); snprintf(b, sizeof b, "%s/hookshot", dir);
            if (!Any(a, ".so") && !Any(b, ".so")) continue;
            snprintf(a, sizeof a, "%s/mod.txt", dir);
            bool off = name[0] == '_' || name[0] == '-';
            hsui::ModSeen(name, dir, ReadText(a, meta, sizeof meta) ? meta : nullptr, off ? hsui::MOD_OFF : hsui::MOD_RUNNING);
            printf("mod folder %s: %s\n", name, off ? "off" : "running (as the core would say)");
        }
    }
#else
    if (strcmp(argv[2], "-")) {   // the mods folder, as the core lists it: every folder with a mod DLL
        char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%s\\*", argv[2]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
                char dir[MAX_PATH], a[MAX_PATH], b[MAX_PATH], meta[4096];
                snprintf(dir, sizeof dir, "%s\\%s", argv[2], fd.cFileName);
                snprintf(a, sizeof a, "%s\\hsml\\*.dll", dir); snprintf(b, sizeof b, "%s\\hookshot\\*.dll", dir);
                if (!Any(a) && !Any(b)) continue;
                snprintf(a, sizeof a, "%s\\mod.txt", dir);
                bool off = fd.cFileName[0] == '_' || fd.cFileName[0] == '-';
                hsui::ModSeen(fd.cFileName, dir, ReadText(a, meta, sizeof meta) ? meta : nullptr, off ? hsui::MOD_OFF : hsui::MOD_RUNNING);
                printf("mod folder %s: %s\n", fd.cFileName, off ? "off" : "running (as the core would say)");
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    }
#endif
    bool pageOk = true;
    if (strcmp(argv[3], "-")) {   // one mod loaded for real: its HsmlInit registers its page through the API
        static HsmlApi api = {HSML_VERSION, sizeof(HsmlApi), 0x100000000000ull, 0x80020000ull, outDir, HostOf, Hook, ApiLog, HostSym, HookHost,
                              "offline", "", "preview", MenuRegister, MenuOpenPage, Zero, Zero};
        char meta[4096], path[MAX_PATH];
        snprintf(path, sizeof path, "%s" PSEP "mod.txt", argv[4]);
        static std::string folderName = "HSML Example";   // (the mod check: the mod folder's own name, as the core lists it)
        if (modCheck) {
            std::string d = argv[4];
            while (!d.empty() && (d.back() == '/' || d.back() == '\\')) d.pop_back();
            size_t cut = d.find_last_of("/\\");
            folderName = cut == std::string::npos ? d : d.substr(cut + 1);
        }
        const char* folder = folderName.c_str();
        hsui::ModSeen(folder, argv[4], ReadText(path, meta, sizeof meta) ? meta : nullptr, hsui::MOD_LOADING);
#ifdef _WIN32
        HMODULE m = LoadLibraryA(argv[3]);
        auto init = m ? reinterpret_cast<HsmlInitFn>(reinterpret_cast<void*>(GetProcAddress(m, "HsmlInit"))) : nullptr;
        if (!init) { printf("could not load %s (error %lu)\n", argv[3], GetLastError()); return 255; }
#else
        HsmlInitFn init = nullptr;
        size_t pl = strlen(argv[3]);
        if (pl > 4 && strcasecmp(argv[3] + pl - 4, ".dll") == 0) {   // a Windows DLL: through the PE loader, as the core does (no crash guard here)
            char plog[512] = "", why[512] = "", how[512] = "";
            pe::Guard noGuard{[](void (*)(const char*, uint64_t, const char*, uint64_t)) -> void* { return nullptr; }, [](void*) {}};
            void* h = pe::Load(argv[3], plog, sizeof plog, why, sizeof why, how, sizeof how, noGuard);
            init = h ? reinterpret_cast<HsmlInitFn>(pe::Sym(h, "HsmlInit")) : nullptr;
            if (!init) { printf("could not load %s (%s)\n", argv[3], h ? "no HsmlInit" : why); return 255; }
        } else {
            void* m = dlopen(argv[3], RTLD_NOW | RTLD_LOCAL);   // (as the core loads a mod)
            init = m ? reinterpret_cast<HsmlInitFn>(dlsym(m, "HsmlInit")) : nullptr;
            if (!init) { const char* e = dlerror(); printf("could not load %s (%s)\n", argv[3], e ? e : "no HsmlInit"); return 255; }
        }
#endif
        g_cur = folder;
        int ok = init(&api, argv[4]);
        g_cur = nullptr;
        hsui::ModSeen(folder, argv[4], nullptr, ok ? hsui::MOD_RUNNING : hsui::MOD_FAILED);
        printf("%s: HsmlInit %d\n", argv[3], ok);
        pageOk = ok != 0;
    }

    int w = static_cast<int>(80 * s + (210 + 768) * s + 40), h = static_cast<int>(80 * s + 667 * s);
    std::vector<unsigned char> img(static_cast<size_t>(w) * h * 4);
    int bad = 0, shots = 0;
    int held = 1;   // frames a shot's buttons stay down (a real press lasts several)
    bool closed = false;     // the menu closed: only the start notice is drawn (as the host does then)
    float dispW = 0;         // a narrower game picture than the PNG (the notice), 0 = the PNG's width
    int windowing = 0;       // frames in a row with ImGui's window list on (frame checks it)
    const char* testNow = "start";   // the shot being taken, for frame's messages
    auto frame = [&](unsigned long long buttons) {
        io.DisplaySize = ImVec2(dispW > 0 ? dispW : static_cast<float>(w), static_cast<float>(h));
        io.DeltaTime = 1.f / 60;
        hsui::FeedPad(buttons, 0, 0);
        ImGui::NewFrame();
        if (closed) hsui::Notice(); else hsui::Build();
        ImGui::Render();
        // ImGui's own window switcher (held Y = its NavGamepadMenu, or Ctrl+Tab) puts a plain list of the window
        // titles in the middle of the screen (user 2026-11-26: "a basic window with the mod's name" while a slider was
        // held): no input may start it
        if (GImGui->NavWindowingTarget && !windowing++) { printf("%s: ImGui's window list started (frame %d)\n", testNow, ImGui::GetFrameCount()); bad++; }
        if (!GImGui->NavWindowingTarget) windowing = 0;
    };
    auto shot = [&](const char* name, unsigned long long buttons, int frames) {
        testNow = name;
        for (int f = 0; f < frames; f++) frame(f < held ? buttons : 0);
        ImDrawData* dd = ImGui::GetDrawData();
        if (!pngs) { ++shots; if (!closed && dd->TotalIdxCount < 300) { printf("%s: only %d triangles\n", name, dd->TotalIdxCount / 3); bad++; } return; }
        uipaint::Target t = {reinterpret_cast<uint32_t*>(img.data()), w, h, w};
        uipaint::Stats st{};
        uipaint::Paint(dd, t, atlas, 0xff402818u, &st);
        char path[600]; snprintf(path, sizeof path, "%s/%d-%s.png", outDir, ++shots, name);
        bool ok = WritePng(path, img.data(), w, h);
        printf("%s: %d triangles (%d quads, %d glyphs, %d other)%s\n", path, dd->TotalIdxCount / 3, st.quads, st.glyphs, st.tris, ok ? "" : " (NOT WRITTEN)");
        if (!ok || (!closed && dd->TotalIdxCount < 300)) bad++;   // (the start notice alone is a few triangles)
    };
    const char* testName = modCheck ? "T21" : "T20";   // (what the layout and pad lines below start with)
    // a frame with the layout probe on
    std::vector<hsui::ProbeItem> pb(16384); int npb = 0;
    auto measure = [&](unsigned long long b) { npb = 0; hsui::SetProbe(pb.data(), static_cast<int>(pb.size()), &npb); frame(b); hsui::SetProbe(nullptr, 0, nullptr); };
    auto press = [&](unsigned long long b) { frame(b); frame(0); frame(0); frame(0); };
    auto key = [&](ImGuiKey k) { io.AddKeyEvent(k, true); frame(0); io.AddKeyEvent(k, false); frame(0); frame(0); frame(0); };
    // A page's tab strip (the kit's BeginTabs: it scrolls when its tabs don't fit, with arrows at its end): the tab bars
    // drawn in the last frame. A tab out of the strip's view is clipped by design and is reached with ZL / ZR (the mod
    // check steps every tab) or the arrows, not with the d-pad; the pad's way in must not land on the arrows (5c: the
    // menu puts it on the tab that shows), a d-pad move may
    auto strips = [&]() {
        std::vector<ImGuiTabBar*> v;
        ImGuiContext& g = *GImGui;
        for (int i = 0; i < g.TabBars.GetMapSize(); i++)
            if (ImGuiTabBar* tb = g.TabBars.TryGetMapData(i)) if (tb->CurrFrameVisible == g.FrameCount) v.push_back(tb);
        return v;
    };
    auto scrolls = [](const ImGuiTabBar* tb) { return tb->WidthAllTabsIdeal > tb->BarRect.GetWidth() + 0.5f; };
    auto isTab = [&](unsigned id) { for (ImGuiTabBar* tb : strips()) for (const ImGuiTabItem& t : tb->Tabs) if (t.ID == id) return tb; return static_cast<ImGuiTabBar*>(nullptr); };
    // no text cut off at an edge, nothing on top of something else, no window whose content is wider than it
    auto layout = [&](const char* what) {
        measure(0);
        int bad = 0;
        auto say = [&](const char* fmt, auto... a) { if (bad++ < 6) { printf("%s %s: ", testName, what); printf(fmt, a...); printf("\n"); } };
        for (int i = 0; i < npb; i++) {
            const hsui::ProbeItem& p = pb[i];
            if (p.kind == hsui::PROBE_MARK || p.kind == hsui::PROBE_NOTICE) continue;
            const ImGuiTabBar* tab = p.id ? isTab(p.id) : nullptr;
            if ((p.x1 > p.clip1 + 0.75f || p.x0 < p.clip0 - 0.75f) && !(tab && scrolls(tab))) say("cut off at the edge: the item of %s:%d (x %.0f..%.0f, edges %.0f..%.0f)", p.src, p.line, p.x0, p.x1, p.clip0, p.clip1);
            if (p.kind == hsui::PROBE_LINETEXT) continue;   // (a line's text: only its tools are checked against it, below)
            for (int j = i + 1; j < npb; j++) {
                const hsui::ProbeItem& q = pb[j];
                if (q.window != p.window || q.kind == hsui::PROBE_MARK || q.kind == hsui::PROBE_NOTICE || q.kind == hsui::PROBE_LINETEXT) continue;
                if ((p.kind == hsui::PROBE_TEXT) != (q.kind == hsui::PROBE_TEXT)) continue;
                // (a tool of a line drawn on top of it, the kit's LineTools: by design; never on its text, below. Tools
                // of one line, and a tool and anything else, are checked as any two items)
                if ((p.owner && p.owner == q.id) || (q.owner && q.owner == p.id)) continue;
                float ix = ImMin(p.x1, q.x1) - ImMax(p.x0, q.x0), iy = ImMin(p.y1, q.y1) - ImMax(p.y0, q.y0);
                if (ix > 1.f && iy > 1.f) say("%s:%d and %s:%d overlap (%.0f x %.0f px)", p.src, p.line, q.src, q.line, ix, iy);
            }
        }
        // a line's tools: never on the line's text (any part of it), and only with a line that says where its text is
        for (int i = 0; i < npb; i++) {
            const hsui::ProbeItem& t = pb[i];
            if (!t.owner) continue;
            bool text = false;
            for (int j = 0; j < npb; j++) {
                const hsui::ProbeItem& l = pb[j];
                if (l.kind != hsui::PROBE_LINETEXT || l.id != t.owner) continue;
                text = true;
                float ix = ImMin(t.x1, l.x1) - ImMax(t.x0, l.x0), iy = ImMin(t.y1, l.y1) - ImMax(t.y0, l.y0);
                if (ix > 0.f && iy > 0.f) say("the tool of %s:%d covers its line's text (%.0f x %.0f px)", t.src, t.line, ix, iy);
            }
            if (!text) say("the tool of %s:%d has no line text", t.src, t.line);
        }
        for (ImGuiWindow* win : GImGui->Windows) {
            if (!win->Active || !win->RootWindow || !strstr(win->RootWindow->Name, "###hsml") || strstr(win->Name, "strip")) continue;
            float mx = ImMax(win->DC.CursorMaxPos.x, win->DC.IdealMaxPos.x);
            // (a scrolling tab strip's tabs reach as far as all of them are wide, in ImGui's measure of the window's
            // content too: where they are the widest thing, the window's content is its probed items but the tabs)
            bool strip = false;
            for (ImGuiTabBar* tb : strips()) if (tb->Window == win && scrolls(tb) && mx <= tb->BarRect.Min.x + tb->WidthAllTabsIdeal + 1.f) strip = true;
            if (strip) {
                mx = win->InnerClipRect.Min.x;
                for (int i = 0; i < npb; i++) if (pb[i].window == win->ID && !(pb[i].id && isTab(pb[i].id))) mx = ImMax(mx, pb[i].x1);
            }
            if (mx > win->InnerClipRect.Max.x + 1.f) say("the content of %s is %.0f px wider than it", win->Name, mx - win->InnerClipRect.Max.x);
            if (mx > win->InnerClipRect.Max.x + 1.f && getenv("T20_DEBUG")) {
                printf("  cursor max %.0f, ideal max %.0f, clip %.0f..%.0f;", win->DC.CursorMaxPos.x, win->DC.IdealMaxPos.x, win->InnerClipRect.Min.x, win->InnerClipRect.Max.x);
                for (ImGuiTabBar* tb : strips()) printf(" bar in %s at %.0f..%.0f ideal %.0f;", tb->Window->Name, tb->BarRect.Min.x, tb->BarRect.Max.x, tb->WidthAllTabsIdeal);
                for (int i = 0; i < npb; i++) if (pb[i].window == win->ID && pb[i].x1 > win->InnerClipRect.Max.x - 40) printf(" %s:%d to %.0f", pb[i].src, pb[i].line, pb[i].x1);
                printf("\n");
            }
        }
        return bad;
    };
    // Every control the page has, reached by the pad from where the pad enters it. A real search (Phase 5c): any
    // sequence of d-pad presses, and A on a tree line (it opens or closes it), as a player can press them. Its states:
    // the item that has the focus, and what the presses changed on the way there (which tree lines are open, where each
    // window is scrolled: ImGui keeps both in its windows, so the search takes them along per item and puts them back
    // before it goes on from that item). A press that leaves the focus where it was has changed something else (a tree
    // line opened or closed, the view scrolled a row that was partly hidden into view): from there every press again.
    // The pad's way in must land on a control of the page or on the tab that shows, not on a tab strip's arrow. Items
    // the pad lands on that are not in the page when it opens (inside a tree line opened on the way) are steps of a
    // way too; the controls that must be reached are the page's own when it opens. A search longer than STEPS presses
    // stops, and what it did not reach then counts as not reachable
    struct WinState { ImGuiID id; std::vector<ImGuiStoragePair> store; ImVec2 scroll; };
    using Snap = std::vector<WinState>;
    auto inMenu = [](ImGuiWindow* w) { return w->RootWindow && strstr(w->RootWindow->Name, "###hsml"); };
    auto snapTake = [&]() {
        Snap s;
        for (ImGuiWindow* w : GImGui->Windows) if (inMenu(w)) s.push_back({w->ID, std::vector<ImGuiStoragePair>(w->StateStorage.Data.begin(), w->StateStorage.Data.end()), w->Scroll});
        return s;
    };
    auto snapPut = [&](const Snap& s) {   // (a window made after the snapshot had nothing stored then)
        for (ImGuiWindow* w : GImGui->Windows) {
            if (!inMenu(w)) continue;
            const WinState* k = nullptr;
            for (const WinState& x : s) if (x.id == w->ID) k = &x;
            w->StateStorage.Data.clear();
            if (!k) continue;
            for (const ImGuiStoragePair& kv : k->store) w->StateStorage.Data.push_back(kv);
            w->Scroll = k->scroll; w->ScrollTarget = ImVec2(FLT_MAX, FLT_MAX);
        }
    };
    auto reach = [&](const char* what) {
        measure(0);
        std::vector<unsigned> nodes, extra, arrows; std::vector<int> lines; std::vector<const char*> srcs; std::vector<hsui::ProbeItem> rects;
        for (ImGuiTabBar* tb : strips())
            if (scrolls(tb)) {
                arrows.push_back(ImHashStr("##<", 0, tb->ID)); arrows.push_back(ImHashStr("##>", 0, tb->ID));
                for (const ImGuiTabItem& t : tb->Tabs) extra.push_back(t.ID);
            }
        auto in = [](const std::vector<unsigned>& v, unsigned id) { return std::find(v.begin(), v.end(), id) != v.end(); };
        std::vector<unsigned> known, openable;   // every probed control seen on the way; the tree lines among them
        auto learn = [&]() {
            for (int i = 0; i < npb; i++) if (pb[i].kind == hsui::PROBE_NAV && pb[i].id) {
                if (!in(known, pb[i].id)) known.push_back(pb[i].id);
                if (pb[i].openable && !in(openable, pb[i].id)) openable.push_back(pb[i].id);
            }
        };
        learn();
        for (int i = 0; i < npb; i++)
            if (pb[i].kind == hsui::PROBE_NAV && pb[i].id && !in(nodes, pb[i].id) && !in(extra, pb[i].id)) { nodes.push_back(pb[i].id); lines.push_back(pb[i].line); srcs.push_back(pb[i].src); rects.push_back(pb[i]); }
        if (nodes.empty()) return 0;
        int bad = 0;
        // (an item that reports itself to the probe is put back into focus with FocusProbed, which also scrolls it into
        // view; another item of the page the pad lands on, e.g. a child window's own stop, with ImGui's SetFocusID in the
        // window it was in, the scrolling as the snapshot has it)
        struct Node { unsigned id; Snap st; ImGuiWindow* win; };
        std::vector<Node> queue; std::vector<unsigned> seen;
        const Snap first = snapTake();
        auto inPage = [](ImGuiWindow* w) { return w && strstr(w->Name, "###hsml/page_"); };
        auto add = [&](unsigned id) {
            if (!id || in(seen, id) || in(arrows, id)) return;
            if (!in(known, id) && !in(extra, id)) { measure(0); learn(); }   // (drawn for the first time in this state)
            ImGuiWindow* nw = GImGui->NavWindow;
            if (!in(known, id) && !in(extra, id) && !(GImGui->NavId == id && inPage(nw) && !hsui::FocusInList())) return;
            seen.push_back(id); queue.push_back({id, snapTake(), in(known, id) || in(extra, id) ? nullptr : nw});
            if (getenv("T20_DEBUG")) for (int i = 0; i < npb; i++) if (pb[i].id == id) { printf("  %s: new %08x = %s:%d at %.0f,%.0f%s\n", what, id, pb[i].src, pb[i].line, pb[i].x0, pb[i].y0, pb[i].owner ? " (a line's tool)" : ""); break; }
        };
        // the ways in: where the page put the focus when it opened (A, Show log), and the list's (Right from the side
        // list's entry, past its info icon; Down from the top strip)
        for (int way = 0; way < 2; way++) {
            if (way) {
                hsui::Opened(); frame(0); frame(0); frame(0);
                for (int k = 0; k < 3 && hsui::FocusInList(); k++) press(hsui::g_set.railIn ? 0x8000 : 0x4000);
            }
            unsigned start = GImGui->NavId;
            if (in(arrows, start)) { printf("%s %s: the pad's way in %s lands on the tab strip's arrow\n", testName, what, way ? "from the list" : "on opening"); bad++; continue; }
            if (!in(nodes, start) && !in(extra, start)) { printf("%s %s: the pad's way in %s lands on no control of the page\n", testName, what, way ? "from the list" : "on opening"); bad++; continue; }
            add(start);
        }
        if (queue.empty()) add(nodes[0]);
        const unsigned long long A = 0x1, DIRS[4] = {0x8000, 0x2000, 0x4000, 0x1000};
        const int STEPS = 20000;
        int steps = 0, lost = 0;
        auto all = [&]() { for (unsigned n : nodes) if (!in(seen, n)) return false; return true; };
        auto name = [](unsigned long long b) { return b == 0x8000 ? "down" : b == 0x2000 ? "up" : b == 0x4000 ? "right" : b == 0x1000 ? "left" : "A"; };
        // onto the item in that state; then one press, and what has the focus after it
        auto at = [&](const Node& n, const Snap& st) {
            snapPut(st);
            if (n.win) { ImGui::SetFocusID(n.id, n.win); ImGui::SetNavCursorVisible(true); } else hsui::FocusProbed(n.id);
            frame(0); measure(0); learn();
            return GImGui->NavId == n.id;
        };
        auto go = [&](unsigned long long b) { press(b); steps++; return GImGui->NavId; };
        // (the page's own controls are gone on from first, the items inside what the search opened after them: the same
        // search, it only ends sooner when everything is reached)
        std::vector<bool> done;
        for (;;) {
            if (all() || steps >= STEPS) break;
            done.resize(queue.size(), false);
            size_t k = queue.size();
            for (size_t i = 0; i < queue.size() && k == queue.size(); i++) if (!done[i] && (in(nodes, queue[i].id) || in(extra, queue[i].id))) k = i;
            for (size_t i = 0; i < queue.size() && k == queue.size(); i++) if (!done[i]) k = i;
            if (k == queue.size()) break;
            done[k] = true;
            const Node node = queue[k];   // (a copy: add() grows the queue)
            const unsigned from = node.id;
            const Snap& st = node.st;
            std::vector<unsigned long long> acts(DIRS, DIRS + 4);
            if (in(openable, from)) acts.push_back(A);
            for (unsigned long long a : acts) {
                if (!at(node, st)) { lost++; if (getenv("T20_DEBUG")) printf("  %s: could not put the focus on %08x again\n", what, from); break; }
                unsigned now = go(a);
                if (getenv("T20_DEBUG")) printf("  %s: %08x --%s--> %08x%s\n", what, from, name(a), now, hsui::FocusInList() ? " (list)" : "");
                if (now != from) { add(now); continue; }
                const Snap mid = snapTake();   // (it stayed: something else changed; every press again from there)
                std::vector<unsigned long long> again(DIRS, DIRS + 4);
                if (in(openable, from) && a != A) again.push_back(A);
                for (unsigned long long b : again) {
                    if (!at(node, mid)) break;
                    unsigned now2 = go(b);
                    if (getenv("T20_DEBUG")) printf("  %s: %08x --%s, %s--> %08x\n", what, from, name(a), name(b), now2);
                    add(now2);
                }
            }
        }
        if (steps >= STEPS && !all()) { printf("%s %s: the pad search stopped after %d presses\n", testName, what, steps); bad++; }
        if (getenv("T20_DEBUG")) printf("  %s: pad search: %d presses, %zu items reached, %d not focused again\n", what, steps, seen.size(), lost);
        for (size_t i = 0; i < nodes.size(); i++)
            if (!in(seen, nodes[i])) {
                printf("%s %s: the pad can't reach the control of %s:%d\n", testName, what, srcs[i], lines[i]); bad++;
                if (getenv("T20_DEBUG")) printf("  (%08x at %.0f,%.0f..%.0f,%.0f)\n", nodes[i], rects[i].x0, rects[i].y0, rects[i].x1, rects[i].y1);
            }
        hsui::FocusProbed(0);
        snapPut(first); frame(0);   // (the page as it opened: what the search opened closes again)
        return bad;
    };
    auto pageWin = [&]() -> ImGuiWindow* {
        measure(0);
        for (int i = 0; i < npb; i++) if (pb[i].kind == hsui::PROBE_NAV) return ImGui::FindWindowByID(pb[i].window);
        return nullptr;
    };
    auto idIn = [&](const char* label) -> unsigned { ImGuiWindow* pw = pageWin(); return pw ? pw->GetID(label) : 0; };
    // an item under a pushed ID (the kit's Confirm pushes its label for its question's buttons)
    auto idUnder = [&](const char* scope, const char* label) -> unsigned { unsigned s0 = idIn(scope); return s0 ? ImHashStr(label, 0, s0) : 0; };
    auto probeOf = [&](unsigned id) -> const hsui::ProbeItem* { for (int i = 0; i < npb; i++) if (pb[i].id == id) return &pb[i]; return nullptr; };
    auto focusPress = [&](unsigned id, unsigned long long b) { hsui::FocusProbed(id); frame(0); frame(0); press(b); };
    auto open = [&](int sel, int view) { hsui::Select(sel, view); frame(0); frame(0); frame(0); };
    auto padSpeaks = [&]() { key(ImGuiKey_Escape); };   // (a key: the mouse no longer spoke last; Esc only sends the focus to the list)
    if (modCheck) {   // sh build.sh ui-check-mod (T21): the mod's page alone, every tab, both list layouts, wide and 360 px
        int t21 = 0, idx = -1, views = 0;
        for (int i = 0; i < hsui::ModCount() && idx < 0; i++) { hsui::Select(i, 1); frame(0); if (hsui::ShownHasPage()) idx = i; }
        if (idx < 0) { printf("T21: the mod's page did not register (its HsmlInit: see above)\n"); t21++; }
        // the page's tab strip (hsk::BeginTabs / hsk::Tab: the one tab bar drawn in the last frame): its tabs in order
        // and the one that shows (0: the page has no tabs)
        auto tabs = [&](std::vector<ImGuiID>& ids, std::vector<std::string>& names) -> ImGuiID {
            ImGuiContext& g = *GImGui;
            ImGuiTabBar* bar = nullptr;
            for (int i = 0; i < g.TabBars.GetMapSize(); i++)
                if (ImGuiTabBar* tb = g.TabBars.TryGetMapData(i)) if (tb->CurrFrameVisible == g.FrameCount) bar = tb;
            ids.clear(); names.clear();
            if (!bar) return 0;
            for (ImGuiTabItem& t : bar->Tabs) if (t.LastFrameVisible == g.FrameCount) { ids.push_back(t.ID); names.push_back(ImGui::TabBarGetTabName(bar, &t)); }
            return bar->SelectedTabId;
        };
        hsui::Opened(); frame(0);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        padSpeaks();
        static const char* const SIZES[2] = {"win_w = 0\nwin_h = 0\n", "win_w = 360\nwin_h = 0\n"};
        static const char* const TAGS[2][2] = {{"side-wide", "side-360"}, {"top-wide", "top-360"}};
        char name[160];
        for (int rail = 0; rail < 2 && idx >= 0; rail++)
            for (int narrow = 0; narrow < 2; narrow++) {
                hsui::SettingsParse(SIZES[narrow]);
                hsui::g_set.railIn = rail;
                open(idx, 1);
                std::vector<ImGuiID> ids; std::vector<std::string> names;
                const ImGuiID first = tabs(ids, names);
                const size_t n = ids.empty() ? 1 : ids.size();
                for (size_t k = 0; k < n; k++) {
                    const ImGuiID sel = tabs(ids, names);
                    int at = -1;
                    for (size_t i = 0; i < ids.size(); i++) if (ids[i] == sel) at = static_cast<int>(i);
                    std::string tab = at >= 0 ? names[at] : "page";
                    for (char& c : tab) if (!isalnum(static_cast<unsigned char>(c))) c = '-';
                    snprintf(name, sizeof name, "t21-%s-%s", tab.c_str(), TAGS[rail][narrow]);
                    shot(name, 0, 2);
                    if (getenv("T20_DEBUG")) {
                        measure(0);
                        printf("  %s: focus %08x in %s;", name, GImGui->NavId, GImGui->NavWindow ? GImGui->NavWindow->Name : "-");
                        for (int i = 0; i < npb; i++) if (pb[i].kind == hsui::PROBE_NAV) printf(" %s:%d=%08x@%.0f,%.0f", pb[i].src, pb[i].line, pb[i].id, pb[i].x0, pb[i].y0);
                        printf("\n");
                    }
                    t21 += layout(name);
                    t21 += reach(name);
                    views++;
                    if (ids.empty()) break;
                    press(0x200);   // ZR: the next tab, as the pad steps them (hsk::TabStep)
                    open(idx, 1);   // (the focus onto the page again, as when it opens)
                    const ImGuiID now = tabs(ids, names);
                    if (at < 0 || now != ids[(static_cast<size_t>(at) + 1) % ids.size()]) { printf("T21 %s: ZR did not step to the next tab\n", name); t21++; break; }
                }
                if (!ids.empty() && tabs(ids, names) != first) { printf("T21 %s: ZR did not come round to the first tab\n", TAGS[rail][narrow]); t21++; }
            }
        hsui::SettingsParse("win_w = 0\nwin_h = 0\n");
        hsui::g_set.railIn = 0;
        if (t21) printf("T21: %d problem(s)\n", t21); else printf("T21: ok\n");
        bad += t21;
        printf("settings saved %d time(s), %d imgui assert(s)\n", g_saves, g_asserts);
        if (!pageOk) { printf("the mod's page did not register\n"); bad++; }
        if (g_asserts) bad++;
        if (bad) printf("ui preview: FAILED (%d)\n", bad); else printf("ui preview: %d page views ok (tabs x layouts)\n", views);
        return bad;
    }
    hsui::Opened();
    shot("hsml-page", 0, 4);                       // opens on HSML's own page, focus on its entry in the list
    hsui::Select(-1, 0); hsui::Opened(); shot("hsml-entry", 0, 4);
    shot("hsml-right", 0x4000, 5);                 // Right on the HSML entry: nothing lies level with it, so onto the page's first row
    if (hsui::FocusInList()) { printf("Right on the HSML entry did not go into its page\n"); bad++; }
    shot("hsml-left", 0x1000, 5);                  // Left: back onto the entry
    if (!hsui::FocusInList()) { printf("Left from HSML's page did not come back to its entry\n"); bad++; }
    {   // the open gesture (buttons as bits: A 0x1, L3 0x10, R3 0x20), with presses as short as a single read
        hsui::Settings keep = hsui::g_set;
        auto set = [](int buttons, int trig, int ms) { hsui::g_set.openButtons = buttons; hsui::g_set.openTrigger = trig; hsui::g_set.openTime = ms; };
        auto G = [](unsigned long long b, double t) { return hsui::PadGesture(b, t); };
        set(0x20, hsui::TRIG_DOUBLE, 800);   // R3, double tap, 0.8 s (the default)
        bool a = G(0x20, 100.0), b = G(0, 100.016), c = G(0x20, 100.6), d = G(0, 100.616);
        bool e = G(0x20, 105.0), f = G(0, 105.1), g = G(0x20, 106.0), g2 = G(0, 106.1);   // a second apart: more than 0.8 s
        bool pm = G(0x800, 110.0) || G(0xc00, 110.1) || G(0, 110.2) || G(0x800, 110.3);    // Plus / Minus: nothing
        G(0, 111.0);
        bool ok = !a && !b && c && !d && !e && !f && !g && !g2 && !pm;
        printf("pad gesture R3 double tap: two presses 0.6 s apart %s, a second apart %s, Plus / Minus %s: %s\n", c ? "open" : "nothing", e || f || g ? "open" : "nothing", pm ? "open" : "nothing", ok ? "ok" : "WRONG");
        if (!ok) bad++;
        set(0x30, hsui::TRIG_TAP, 800);      // L3 + R3, tap: R3 0.4 s after L3 still counts as together; R3 alone later does not
        bool m1 = G(0x10, 120.0), m2 = G(0x0, 120.1), m3 = G(0x20, 120.4), m4 = G(0, 120.5), m5 = G(0x20, 125.0), m6 = G(0, 125.1);
        bool ok2 = !m1 && !m2 && m3 && !m4 && !m5 && !m6;
        printf("pad gesture L3 + R3 tap: %s\n", ok2 ? "ok" : "WRONG");
        if (!ok2) bad++;
        set(0x20, hsui::TRIG_HOLD, 800);     // R3 held: once at 0.8 s, not again while held, again after a new hold
        bool h1 = G(0x20, 130.0), h2 = G(0x20, 130.5), h3 = G(0x20, 130.85), h4 = G(0x20, 131.5), h5 = G(0, 131.6), h6 = G(0x20, 132.0), h7 = G(0x20, 132.3), h8 = G(0x20, 132.9);
        G(0, 133.0);
        bool ok3 = !h1 && !h2 && h3 && !h4 && !h5 && !h6 && !h7 && h8;
        printf("pad gesture R3 hold: %s\n", ok3 ? "ok" : "WRONG");
        if (!ok3) bad++;
        // recording: A still held from pressing Set, then L3, R3 0.3 s later, both let go: L3 + R3 after 0.4 s with nothing held
        hsui::StartPadCapture();
        bool r1 = G(0x1, 140.0) || G(0, 140.1) || G(0x10, 140.2) || G(0x0, 140.3) || G(0x20, 140.5) || G(0, 140.6) || G(0, 140.8);
        bool still = hsui::PadCapturing();
        G(0, 141.1);
        hsui::Select(-1, 0); hsui::Opened(); shot("capture-done", 0, 2);   // (the menu's page takes the result)
        bool ok4 = !r1 && still && !hsui::PadCapturing() && hsui::g_set.openButtons == 0x30;
        printf("pad recording: %s (got %d)\n", ok4 ? "ok" : "WRONG", hsui::g_set.openButtons);
        if (!ok4) bad++;
        hsui::SettingsParse("open_pad = 1\n");   // settings files from before: Plus + Minus reads as R3 double tap,
        bool l1 = hsui::g_set.openButtons == 0x20 && hsui::g_set.openTrigger == hsui::TRIG_DOUBLE;
        hsui::SettingsParse("open_pad = 4\n");   // L3 + R3 as both together
        bool l2 = hsui::g_set.openButtons == 0x30 && hsui::g_set.openTrigger == hsui::TRIG_TAP;
        hsui::SettingsParse("open_pad = 0\nopen_buttons = 64\n");   // (a file with both: the new key wins)
        bool l3 = hsui::g_set.openButtons == 64;
        if (!l1 || !l2 || !l3) { printf("settings from before: open_pad read wrong (%d %d %d)\n", l1, l2, l3); bad++; }
        hsui::g_set = keep;
    }
    int ex = -1;
    if (strcmp(argv[3], "-")) {
        // walk down the list with the d-pad until the example mod is the one shown: each step shows that mod's settings
        // (its info when it has none)
        for (int k = 0; k < hsui::ModCount() + 1 && ex < 0; k++) { shot("list-down", 0x8000, 4); if (hsui::Shown(&ex) < 0 || !hsui::ShownHasPage()) ex = -1; }
        if (ex < 0) { printf("the d-pad did not reach the example mod in the list\n"); bad++; }
        shot("mod-settings-shown", 0, 2);              // its settings show, the focus on its name
        if (hsui::ShownView() != 1 || !hsui::FocusInList()) { printf("focus on the example's name did not show its settings\n"); bad++; }
        shot("mod-icon", 0x4000, 5);                   // Right: onto its info icon, still in the list, the settings still shown
        if (!hsui::FocusOnInfoIcon() || hsui::ShownView() != 1) { printf("Right from the name did not reach its info icon\n"); bad++; }
        shot("mod-icon-info", 0x1, 4);                 // A on the icon: its info, the focus stays on the icon
        if (hsui::ShownView() != 0 || !hsui::FocusOnInfoIcon()) { printf("A on the info icon did not show the info\n"); bad++; }
        shot("mod-icon-right", 0x4000, 5);             // Right from the icon: into the info
        if (hsui::FocusInList()) { printf("Right from the info icon did not go into the info\n"); bad++; }
        shot("mod-icon-back", 0x1000, 5);              // Left: back into the list
        hsui::Select(ex, 1); hsui::Opened(); shot("mod-name-again", 0, 4);
        shot("mod-settings", 0x1, 4);                  // A (Circle) on the name: into its settings page, focus on the first row
        if (hsui::ShownView() != 1 || hsui::FocusInList()) { printf("A on the name did not go into the settings page\n"); bad++; }
        shot("mod-settings-change", 0x1, 4);           // A on that row (the checkbox): a change, "Save *"
        // Y (0x8) held for half a second, then Ctrl + Tab: ImGui's window list (centred, the window titles) stays off
        // (frame counts it), and the focus stays in the page
        held = 30; shot("hold-y", 0x8, 30); held = 1; shot("hold-y-up", 0, 4);
        io.AddKeyEvent(ImGuiMod_Ctrl, true); io.AddKeyEvent(ImGuiKey_LeftCtrl, true); io.AddKeyEvent(ImGuiKey_Tab, true);
        shot("ctrl-tab", 0, 30);
        io.AddKeyEvent(ImGuiKey_Tab, false); io.AddKeyEvent(ImGuiKey_LeftCtrl, false); io.AddKeyEvent(ImGuiMod_Ctrl, false);
        shot("ctrl-tab-up", 0, 4);
        if (hsui::ShownView() != 1 || hsui::FocusInList()) { printf("Y held or Ctrl + Tab moved the focus out of the settings page\n"); bad++; }
        shot("page-left", 0x1000, 5);                  // Left: back onto this mod's name in the list, the page stays
        if (!hsui::FocusInList()) { printf("Left from the page did not reach the list\n"); bad++; }
        { int now; hsui::Shown(&now); if (now != ex || hsui::ShownView() != 1) { printf("Left from the page did not come back to this mod's entry\n"); bad++; } }
        shot("page-right-icon", 0x4000, 5);            // Right: its info icon, Right again: into the page
        shot("page-right", 0x4000, 5);
        if (hsui::FocusInList()) { printf("Right from the entry did not go into the page\n"); bad++; }
        shot("next-mod-page", 0x80, 4);                // R from inside a page: the next entry, at the same level
        shot("previous-mod-page", 0x40, 4);            // L: back on the example's page, the change still there
        { int now; hsui::Shown(&now); if (now != ex || hsui::ShownView() != 1) { printf("L did not come back to the example's page\n"); bad++; } }
        shot("back-to-list", 0x2, 4);                  // B: the focus back onto its name, the settings stay
        if (hsui::ShownView() != 1 || !hsui::FocusInList()) { printf("B did not go back to the list\n"); bad++; }
    }
    if (hsui::ModCount() > 1) {                    // R on the last mod wraps to HSML and stays there
        hsui::Select(hsui::ModCount() - 1, 0); hsui::Opened(); shot("last-mod", 0, 4);
        shot("r-wraps-to-hsml", 0x80, 10);
        { int now; if (hsui::Shown(&now) >= 0) { printf("R on the last mod did not stay on HSML\n"); bad++; } }
    }
    shot("rail-in", 0x800, 4);                     // Minus: the list as a strip of names in the top line
    hsui::Opened(); shot("strip-focus", 0, 4);     // as when the menu opens: focus on the selected name
    shot("strip-right", 0x4000, 4);                // Right: focus moves onto the next name, which shows that mod
    { int now; if (hsui::Shown(&now) < 0) { printf("Right in the strip did not move to the next name\n"); bad++; } }
    {   // the top strip with presses as a pad makes them (held for 6 frames): along the names and back, and from each
        // name down into what shows and up again
        held = 6;
        hsui::Select(-1, 0); hsui::Opened(); shot("strip-start", 0, 6);
        int n = hsui::ModCount(), now;
        for (int k = 0; k < n; k++) {
            shot("strip-walk-right", 0x4000, 12);
            if (hsui::Shown(&now) != k || !hsui::FocusInList()) { printf("strip: Right press %d shows entry %d (focus in the list: %d), not %d\n", k + 1, now, (int)hsui::FocusInList(), k); bad++; break; }
        }
        for (int k = n - 2; k >= -1; k--) {
            shot("strip-walk-left", 0x1000, 12);
            if (hsui::Shown(&now) != k || !hsui::FocusInList()) { printf("strip: Left press shows entry %d (focus in the list: %d), not %d\n", now, (int)hsui::FocusInList(), k); bad++; break; }
        }
        for (int k = -1; k < n; k++) {   // from every name: Down goes into what shows (when it has a row to take the focus), Up comes back to that name
            if (k >= 0) { shot("strip-next", 0x4000, 12); if (hsui::Shown(&now) != k) { printf("strip: could not walk on to entry %d (shows %d)\n", k, now); bad++; break; } }
            bool rows = k < 0 || hsui::ShownHasPage();   // HSML's page, or an info with its Settings button
            shot("strip-down", 0x8000, 12);
            if (rows && hsui::FocusInList()) { printf("strip: Down from entry %d did not go into what shows\n", k); bad++; }
            if (hsui::Shown(&now) != k) { printf("strip: Down from entry %d changed what shows to %d\n", k, now); bad++; }
            shot("strip-up", 0x2000, 12);
            if (!hsui::FocusInList() || hsui::Shown(&now) != k) { printf("strip: Up did not come back to entry %d (shows %d, focus in the list: %d)\n", k, now, (int)hsui::FocusInList()); bad++; break; }
            if (k >= 0 && hsui::ShownHasPage()) {   // its settings page: A, then Up and Down between the name and the page
                shot("strip-open", 0x1, 12);
                if (hsui::ShownView() != 1 || hsui::FocusInList()) { printf("strip: A on entry %d did not open its settings\n", k); bad++; }
                shot("strip-page-up", 0x2000, 12);                              // (the header's Save / Info buttons lie on the way)
                for (int u = 0; u < 2 && !hsui::FocusInList(); u++) shot("strip-page-up", 0x2000, 12);
                if (!hsui::FocusInList() || hsui::Shown(&now) != k || hsui::ShownView() != 1) { printf("strip: Up from the page did not come back to entry %d (shows %d, view %d, focus in the list: %d)\n", k, now, hsui::ShownView(), (int)hsui::FocusInList()); bad++; }
                shot("strip-page-down", 0x8000, 12);
                if (hsui::FocusInList()) { printf("strip: Down from entry %d did not go into its page\n", k); bad++; }
                shot("strip-page-back", 0x2, 12);
                if (hsui::ShownView() != 1 || !hsui::FocusInList()) { printf("strip: B did not go back to entry %d\n", k); bad++; }
            }
        }
        // the same walk in the side list
        hsui::g_set.railIn = 0;
        hsui::Select(-1, 0); hsui::Opened(); shot("list-start", 0, 6);
        for (int k = -1; k < n; k++) {
            if (k >= 0) { shot("list-next", 0x8000, 12); if (hsui::Shown(&now) != k) { printf("list: could not walk on to entry %d (shows %d)\n", k, now); bad++; break; } }
            bool rows = k < 0 || hsui::ShownHasPage();
            if (k >= 0) {   // a mod's entry: Right first reaches its info icon
                shot("list-right-icon", 0x4000, 12);
                if (!hsui::FocusOnInfoIcon()) { printf("list: Right from entry %d did not reach its info icon\n", k); bad++; }
            }
            shot("list-right", 0x4000, 12);
            if (rows && hsui::FocusInList()) { printf("list: Right from entry %d did not go into what shows\n", k); bad++; }
            shot("list-left", 0x1000, 12);
            for (int l = 0; l < 4 && !hsui::FocusInList(); l++) shot("list-left", 0x1000, 12);   // (Left moves through the row first: < from >)
            if (!hsui::FocusInList() || hsui::Shown(&now) != k) { printf("list: Left did not come back to entry %d (shows %d, focus in the list: %d)\n", k, now, (int)hsui::FocusInList()); bad++; break; }
        }
        hsui::g_set.railIn = 1;
        held = 1;
        shot("strip-end", 0, 2);
    }
    {   // the mouse needs no focus: a click on a name opens that mod without moving the pad's focus onto its first row;
        // the pad then goes on from the name that was clicked
        hsui::g_set.railIn = 0;
        hsui::Select(-1, 0); hsui::Opened(); shot("mouse-start", 0, 6);
        const ImGuiStyle& st = ImGui::GetStyle();
        float fs = ImGui::GetFontSize(), top = 40 * s + fs + st.FramePadding.y * 2 + st.WindowPadding.y + fs + st.ItemSpacing.y * 2 + st.WindowPadding.y;
        float rowH = fs * 2 + st.ItemSpacing.y * 1.5f;
        io.AddMousePosEvent(40 * s + st.WindowPadding.x * 2 + 60 * s, top + rowH * 1.5f);   // the first mod's entry (the second row)
        shot("mouse-hover", 0, 2);
        io.AddMouseButtonEvent(0, true); shot("mouse-down", 0, 2);
        io.AddMouseButtonEvent(0, false); shot("mouse-click", 0, 6);
        int now;
        if (hsui::Shown(&now) != 0 || hsui::ShownView() != (hsui::ShownHasPage() ? 1 : 0)) { printf("mouse: the click on the first mod's entry shows entry %d, view %d (wanted its settings)\n", now, hsui::ShownView()); bad++; }
        else if (!hsui::FocusInList()) { printf("mouse: the click moved the pad's focus off the clicked entry\n"); bad++; }
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        held = 6; shot("mouse-then-pad", 0x8000, 12); held = 1;   // Down on the pad: on from the clicked entry
        if (hsui::Shown(&now) != 1 && hsui::ModCount() > 1) { printf("mouse: the pad did not go on from the clicked entry (shows %d)\n", now); bad++; }
        // a mod's shortcut while the mouse spoke last and the focus rests on another mod's entry (the menu was closed
        // there): its page opens and stays (it flickered back to the entry with the focus)
        if (ex >= 0 && hsui::ModCount() > 1) {
            int other = ex == 0 ? 1 : 0;
            io.AddMousePosEvent(40 * s + st.WindowPadding.x * 2 + 60 * s, top + rowH * (1.5f + static_cast<float>(other)));
            shot("shortcut-hover", 0, 2);
            io.AddMouseButtonEvent(0, true); shot("shortcut-down", 0, 2);
            io.AddMouseButtonEvent(0, false); shot("shortcut-other-mod", 0, 6);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            if (hsui::Shown(&now) != other) { printf("shortcut: the click did not show the other mod (entry %d)\n", now); bad++; }
            hsui::OpenPage("hsml-example"); hsui::Opened();
            shot("shortcut-page", 0, 12);
            if (hsui::Shown(&now) != ex || hsui::ShownView() != 1) { printf("shortcut: the mod's page did not stay (entry %d, view %d; wanted %d, 1)\n", now, hsui::ShownView(), ex); bad++; }
            held = 6; shot("shortcut-pad", 0x8000, 12); held = 1;   // (the pad spoke last again, for the walks that follow)
        }
        hsui::g_set.railIn = 1;
        shot("mouse-end", 0, 2);
    }
    if (ex >= 0) {   // several images (the example has banner.png and banner2.png): the arrows in the image box and the count
        hsui::g_set.railIn = 0;
        hsui::Select(ex, 0); hsui::Opened(); shot("images-first", 0, 6);
        int n = 0, at = hsui::ShownImage(&n);
        float ax, ay;
        if (n < 2) { printf("images: the example shows %d image(s), wanted 2 (example/banner2.png)\n", n); bad++; }
        else if (at != 0) { printf("images: it does not start on the first image (%d)\n", at + 1); bad++; }
        else if (!hsui::ImageArrow(1, &ax, &ay)) { printf("images: no arrows in the image box\n"); bad++; }
        else {
            io.AddMousePosEvent(ax, ay); shot("images-hover", 0, 2);
            io.AddMouseButtonEvent(0, true); shot("images-press", 0, 2);
            io.AddMouseButtonEvent(0, false); shot("images-second", 0, 4);
            if (hsui::ShownImage(nullptr) != 1) { printf("images: a click on > shows image %d, not 2\n", hsui::ShownImage(nullptr) + 1); bad++; }
            int now; if (hsui::Shown(&now) != ex || hsui::ShownView() != 0) { printf("images: the click left the mod's info (entry %d, view %d)\n", now, hsui::ShownView()); bad++; }
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            // the pad goes on from the clicked arrow: Left is the other arrow (a stop beside the image), A there steps
            // back to the first image; Right and A: the second again
            held = 6; shot("images-pad-left", 0x1000, 12);
            if (hsui::FocusInList()) { printf("images: Left from > went to the list, not to <\n"); bad++; }
            shot("images-pad-a", 0x1, 12);
            if (hsui::ShownImage(nullptr) != 0) { printf("images: A on < shows image %d, not 1\n", hsui::ShownImage(nullptr) + 1); bad++; }
            shot("images-pad-right", 0x4000, 12);
            shot("images-pad-a2", 0x1, 12);
            if (hsui::ShownImage(nullptr) != 1) { printf("images: A on > shows image %d, not 2\n", hsui::ShownImage(nullptr) + 1); bad++; }
            shot("images-pad-a3", 0x1, 12);             // past the last one: the first again
            if (hsui::ShownImage(nullptr) != 0) { printf("images: > on the last image shows image %d, not 1\n", hsui::ShownImage(nullptr) + 1); bad++; }
            if (hsui::Shown(&now) != ex || hsui::ShownView() != 0) { printf("images: the pad on the arrows left the mod's info (entry %d, view %d)\n", now, hsui::ShownView()); bad++; }
            held = 1;
        }
        // On / Off: a click on Enabled leaves the wish for the next start (what the core reads), a second click takes it back
        hsui::Select(ex, 0); hsui::Opened(); shot("onoff-start", 0, 6);
        float ex_, ey_;
        if (!hsui::EnabledBox(&ex_, &ey_)) { printf("on / off: no Enabled box in the mod's info\n"); bad++; }
        else {
            auto click = [&](const char* name) {
                io.AddMousePosEvent(ex_, ey_); shot("onoff-hover", 0, 2);
                io.AddMouseButtonEvent(0, true); shot("onoff-press", 0, 2);
                io.AddMouseButtonEvent(0, false); shot(name, 0, 4);
            };
            click("onoff-off");
            if (strcmp(g_onoff, "off = HSML Example\n")) { printf("on / off: after a click the wish is \"%s\", not off = HSML Example\n", g_onoff); bad++; }
            click("onoff-back");
            if (g_onoff[0]) { printf("on / off: a second click left the wish \"%s\"\n", g_onoff); bad++; }
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            shot("onoff-pad", 0x1000, 4);   // (the pad spoke last again, for the walks that follow)
        }
        hsui::g_set.railIn = 1;
        shot("images-end", 0, 2);
    }
    {   // a narrow window (as dragged with the mouse): the info's text goes below the image, the pad still walks it
        int keepW = hsui::g_set.winW, keepH = hsui::g_set.winH;
        hsui::SettingsParse("win_w = 330\nwin_h = 520\nrail_in = 0\n");
        hsui::Select(-1, 0); hsui::Opened(); shot("narrow-hsml", 0, 6);
        held = 6;
        int now;
        for (int k = 0; k < hsui::ModCount(); k++) {
            shot("narrow-next", 0x8000, 12);
            if (hsui::Shown(&now) != k || hsui::ShownView() != (hsui::ShownHasPage() ? 1 : 0)) { printf("narrow: Down shows entry %d view %d, not what entry %d shows\n", now, hsui::ShownView(), k); bad++; break; }
            if (hsui::ShownHasPage()) {
                shot("narrow-open", 0x1, 12);
                if (hsui::ShownView() != 1 || hsui::FocusInList()) { printf("narrow: A did not open the settings of entry %d\n", k); bad++; }
                shot("narrow-back", 0x2, 12);
            }
        }
        held = 1;
        if (ex >= 0) { hsui::Select(ex, 0); shot("narrow-info", 0, 6); }   // the info at that width: the image shrinks, the box goes below
        char back[64]; snprintf(back, sizeof back, "win_w = %d\nwin_h = %d\nrail_in = 1\n", keepW, keepH);
        hsui::SettingsParse(back);
        shot("narrow-end", 0, 2);
    }
    if (ex >= 0) {   // Remember menu state off: the menu opens at its own page, not where it was left
        hsui::g_set.remember = 0;
        hsui::Select(ex, 1); shot("remember-before", 0, 2);
        hsui::Opened(); shot("remember-off", 0, 4);
        int now; if (hsui::Shown(&now) != -1) { printf("remember off: the menu opened at entry %d, not its own page\n", now); bad++; }
        hsui::g_set.remember = 1;
        hsui::Select(ex, 1); hsui::Opened(); shot("remember-on", 0, 4);
        if (hsui::Shown(&now) != ex) { printf("remember on: the menu opened at entry %d, not %d\n", now, ex); bad++; }
    }
    {   // the toggle button with the pad: A on it switches the layout and the focus stays on it (both ways)
        hsui::g_set.railIn = 0;
        hsui::Select(-1, 0); hsui::Opened(); shot("toggle-start", 0, 6);
        held = 6;
        shot("toggle-up", 0x2000, 12);                 // Up from HSML's entry: the << button above it
        if (!hsui::FocusOnToggle()) { printf("toggle: Up from the first entry did not reach the << button\n"); bad++; }
        else {
            shot("toggle-press", 0x1, 12);
            if (hsui::g_set.railIn != 1 || !hsui::FocusOnToggle()) { printf("toggle: A on << (side list %s) lost the focus\n", hsui::g_set.railIn ? "off" : "still on"); bad++; }
            shot("toggle-press-back", 0x1, 12);
            if (hsui::g_set.railIn != 0 || !hsui::FocusOnToggle()) { printf("toggle: A on >> lost the focus\n"); bad++; }
        }
        held = 1;
        // the edge between the list and the page, dragged 60 px to the right with the mouse: the list is wider, kept
        float sx, sy;
        int was = hsui::g_set.railW, saves = g_saves;
        if (!hsui::Splitter(&sx, &sy)) { printf("splitter: not drawn\n"); bad++; }
        else {
            io.AddMousePosEvent(sx, sy); shot("split-hover", 0, 2);
            io.AddMouseButtonEvent(0, true); shot("split-press", 0, 2);
            io.AddMousePosEvent(sx + 60 * s, sy); shot("split-drag", 0, 3);
            io.AddMouseButtonEvent(0, false); shot("split-wider", 0, 3);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            int want = (was > 0 ? was : 210) + 60;
            if (hsui::g_set.railW < want - 2 || hsui::g_set.railW > want + 2 || g_saves == saves) { printf("splitter: dragged 60 px, the list is %d px wide (wanted %d, saved %d)\n", hsui::g_set.railW, want, g_saves - saves); bad++; }
            shot("split-pad", 0x8000, 4);   // (the pad spoke last again)
        }
        hsui::g_set.railW = was; hsui::g_set.railIn = 1;
        shot("toggle-end", 0, 2);
    }
    if (hsui::ModCount() > 8) {                    // too many names for the strip: click the counter at its left end
        const ImGuiStyle& st = ImGui::GetStyle();
        float fs = ImGui::GetFontSize();
        float x = 40 * s + st.WindowPadding.x + ImGui::CalcTextSize(">>").x + st.FramePadding.x * 2 + st.ItemSpacing.x + fs;
        float y = 40 * s + fs + st.FramePadding.y * 2 + st.WindowPadding.y + fs * 0.5f;
        io.AddMousePosEvent(x, y);
        shot("strip-hover", 0, 2);
        io.AddMouseButtonEvent(0, true);
        shot("strip-press", 0, 1);
        io.AddMouseButtonEvent(0, false);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        shot("strip-earlier", 0, 4);
    }
    if (ex >= 0) {   // links: a click on the example's first link asks the host to open its address; A on the second the same
        hsui::g_set.railIn = 0;
        hsui::Select(ex, 0); hsui::Opened(); shot("links", 0, 6);
        float lx, ly;
        if (!hsui::LinkAt(1, &lx, &ly)) { printf("links: the example's two links are not shown\n"); bad++; }
        else {
            hsui::LinkAt(0, &lx, &ly);
            io.AddMousePosEvent(lx, ly); shot("link-hover", 0, 2);
            io.AddMouseButtonEvent(0, true); shot("link-press", 0, 2);
            io.AddMouseButtonEvent(0, false); shot("link-click", 0, 3);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            if (strcmp(g_opened, "https://example.com/hsml-example")) { printf("links: a click opened \"%s\", not the first link\n", g_opened); bad++; }
            g_opened[0] = 0;
            held = 6; shot("link-pad-right", 0x4000, 12); shot("link-pad-a", 0x1, 12); held = 1;   // (from the first link: Right is the second)
            if (strcmp(g_opened, "https://example.com/hsml-example/source")) { printf("links: A on the second link opened \"%s\"\n", g_opened); bad++; }
        }
        if (hsui::OpenLink("file:///C:/Windows/notepad.exe") || hsui::OpenLink("cmd.exe")) { printf("links: an address that is not http(s) was opened\n"); bad++; }
        // the older url = line: one link, named after its site
        hsui::ModSeen("Url Test", "", "name = Url Test\nurl = https://gamebanana.com/tools/25276\n", hsui::MOD_RUNNING);
        hsui::Select(hsui::ModCount() - 1, 0); shot("link-url", 0, 4);
        if (!hsui::LinkAt(0, &lx, &ly) || hsui::LinkAt(1, &lx, &ly)) { printf("links: url = did not give one link\n"); bad++; }
        hsui::g_set.railIn = 1;
    }
    {   // a mod the core did not load (HSML 2.1: with its reason): its info says why in one line, wrapped in a narrow window
        char dir[MAX_PATH]; snprintf(dir, sizeof dir, "%s" PSEP "no-such-folder", outDir);
        hsui::ModSeen("Needs Test", dir, "name = Needs Test\nversion = 1.0\nrequires = hsml 9.0\n", hsui::MOD_FAILED,
                      "needs no-such-mod, which did not load: needs HSML 9.0 or newer; this is 2.1.0");
        int keepW = hsui::g_set.winW, keepH = hsui::g_set.winH, keepRail = hsui::g_set.railIn;
        hsui::g_set.railIn = 0;
        hsui::Select(hsui::ModCount() - 1, 0); hsui::Opened(); shot("failed-info", 0, 4);
        float a0, a1, b0, b1;
        bool wide = hsui::ReasonShown(&a0, &a1);
        hsui::SettingsParse("win_w = 330\nwin_h = 520\n"); shot("failed-narrow", 0, 4);
        bool narrow = hsui::ReasonShown(&b0, &b1);
        if (!wide || !narrow) { printf("failed mod: its info shows no \"Not loaded\" line (%s window)\n", wide ? "narrow" : "wide"); bad++; }
        else if (b1 - b0 <= a1 - a0) { printf("failed mod: the reason is not wrapped in a narrow window (%.0f px high, %.0f wide)\n", b1 - b0, a1 - a0); bad++; }
        char back[64]; snprintf(back, sizeof back, "win_w = %d\nwin_h = %d\nrail_in = %d\n", keepW, keepH, keepRail);
        hsui::SettingsParse(back);
        shot("failed-end", 0, 2);
    }
    // ---- HSML 2.1, Phase 5: the Log page, the mod status, the start notice (T17); every page added or changed in 2.1 at
    // this Menu size, narrow and wide, in both list layouts, checked for text cut off at an edge, items on top of each
    // other and controls the pad can't reach (T20). Lines start with "T17" / "T20" when something is wrong
    {
        int t20 = 0;
        // the log: several mods, all three levels, long lines (with and without spaces, one longer than the page keeps)
        {
            const char* mods[] = {"hsml", "hsml-ui", "Immersive Camera", "Ragdoll Button", "needs-hsml9"};
            std::string longWords, longPath = "C:\\Games\\Hookshot\\mods\\Immersive Camera\\hsml\\";
            for (int k = 0; k < 14; k++) longWords += "the camera follows Link's head while first person is on ";
            for (int k = 0; k < 6; k++) longPath += "a-folder-name-without-spaces\\";
            longPath += "immersive-camera.dll";
            for (int i = 0; i < 300; i++) {
                int level = i % 13 == 5 ? 2 : i % 7 == 3 ? 1 : 0;
                const char* m = mods[i % 5];
                char t[160];
                snprintf(t, sizeof t, level == 2 ? "line %d: could not hook f_%08x (the first bytes can't be moved)" : level == 1 ? "line %d: settings file not found, the defaults are used" : "line %d: hooked", i, 0x82c415e0u + static_cast<unsigned>(i));
                if (i % 37 == 10) AddLine(level, m, longWords);
                else if (i % 41 == 20) AddLine(level, m, longPath);
                else AddLine(level, m, t);
            }
        }
        // a mod that asks for things in its mod.txt (its info's Needs / Works with / Conflicts with rows) and has a folder
#ifdef _WIN32
        char rdir[MAX_PATH]; GetFullPathNameA(outDir, sizeof rdir, rdir, nullptr);
#else
        char rdir[MAX_PATH]; if (!realpath(outDir, rdir)) snprintf(rdir, sizeof rdir, "%s", outDir);
#endif
        hsui::ModSeen("Reqs Test", rdir, "name = Reqs Test\nversion = 0.3\nauthor = Someone\nrequires = hsml 2.1\ndepends = immersive-camera 0.10.2\ndepends = ragdoll-button\n"
                      "optional = sprint-button\nconflicts = old-camera\nabout = A test mod whose mod.txt asks for HSML 2.1, two mods, works with one and conflicts with another.\n", hsui::MOD_RUNNING);
        int idxNeeds = -1, idxReqs = hsui::ModCount() - 1;
        {   // find the failed mod (added by the block before)
            for (int i = 0; i < hsui::ModCount(); i++) { hsui::Select(i, 0); frame(0); frame(0); float a, b; if (hsui::ReasonShown(&a, &b)) { idxNeeds = i; break; } }
            if (idxNeeds < 0) { printf("T17: no failed mod in the list\n"); t20++; }
        }

        hsui::Settings keep = hsui::g_set;
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        padSpeaks();
        char name[96];
        // three window sizes (Phase 5b): wide (the default), narrow as T20 / T21 say it (the page 360 px wide at Menu size
        // 100 %), and the smallest window Phase 5 checked (300 x 300)
        static const char* const SIZES[3] = {"win_w = 0\nwin_h = 0\n", "win_w = 360\nwin_h = 0\n", "win_w = 300\nwin_h = 300\n"};
        static const char* const TAGS[2][3] = {{"side-wide", "side-360", "side-300x300"}, {"top-wide", "top-360", "top-300x300"}};
        for (int rail = 0; rail < 2; rail++)
            for (int narrow = 0; narrow < 3; narrow++) {
                hsui::SettingsParse(SIZES[narrow]);
                hsui::g_set.railIn = rail;
                const char* tag = TAGS[rail][narrow];
                auto page = [&](const char* what, int sel, int view, bool walk) {
                    snprintf(name, sizeof name, "%s-%s", what, tag);
                    open(sel, view);
                    shot(name, 0, 2);
                    t20 += layout(name);
                    if (walk) t20 += reach(name);
                };
                page("t20-hsml-settings", -1, 0, true);
                {   // the reset question, with the focus on Cancel
                    unsigned r = idIn("Reset all HSML settings");
                    focusPress(r, 0x1);
                    snprintf(name, sizeof name, "t20-reset-ask-%s", tag);
                    if (GImGui->NavId != idUnder("Reset all HSML settings", "Cancel")) { printf("T20 %s: the reset question does not put the focus on Cancel\n", name); t20++; }
                    shot(name, 0, 2);
                    t20 += layout(name);
                    focusPress(idUnder("Reset all HSML settings", "Cancel"), 0x1);
                    if (!probeOf(idIn("Reset all HSML settings"))) { printf("T20 %s: Cancel did not take the question back\n", name); t20++; }
                }
                hsui::LogFilter(false, "");
                page("t20-log", -1, hsui::VIEW_LOG, true);
                hsui::LogFilter(true, "");
                page("t20-log-warnings", -1, hsui::VIEW_LOG, false);
                hsui::LogFilter(false, "Immersive Camera");
                page("t20-log-one-mod", -1, hsui::VIEW_LOG, false);
                hsui::LogFilter(false, "");
                {   // scrolled up with the pad: the bar back to the newest line shows
                    open(-1, hsui::VIEW_LOG);
                    unsigned area = idIn("##lines");
                    hsui::FocusProbed(area); frame(0); frame(0);
                    for (int k = 0; k < 6; k++) press(0x2000);
                    snprintf(name, sizeof name, "t20-log-scrolled-%s", tag);
                    bool bar; hsui::LogShown(nullptr, nullptr, &bar);
                    if (hsui::LogFollows() || !bar) { printf("T17 %s: Up on the lines did not scroll them up (follows %d, bar %d)\n", name, (int)hsui::LogFollows(), (int)bar); t20++; }
                    if (GImGui->NavId != area) { printf("T17 %s: scrolling with Up took the pad's focus off the lines\n", name); t20++; }
                    shot(name, 0, 2);
                    t20 += layout(name);
                    hsui::LogFilter(false, "");
                }
                g_ringOn = false;
                page("t20-log-empty", -1, hsui::VIEW_LOG, false);
                g_ringOn = true;
                if (idxNeeds >= 0) page("t20-failed-info", idxNeeds, 0, true);
                page("t20-requires-info", idxReqs, 0, true);
                if (ex >= 0) {   // the example mod's page (drawn by its DLL with the kit, probed through the kit's hook): both
                                 // tabs (ZR steps them; a second ZR brings the first back for the next size)
                    page("t20-example-log", ex, 1, true);
                    press(0x200);
                    page("t20-example-controls", ex, 1, true);
                    press(0x200);
                }
                if (idxNeeds >= 0) {   // the failed mod's red cross in the list or the strip, inside what shows
                    open(idxNeeds, 0);
                    ImGuiWindow* pw = pageWin();
                    unsigned pwid = pw ? pw->ID : 0;
                    bool cross = false;
                    for (int i = 0; i < npb; i++) {
                        const hsui::ProbeItem& p = pb[i];
                        if (p.kind == hsui::PROBE_MARK && p.shape == 2 && p.col == IM_COL32(230, 80, 70, 255) && p.x0 >= p.clip0 - 0.5f && p.x1 <= p.clip1 + 0.5f && p.window != pwid) cross = true;
                    }
                    if (!cross) { printf("T17 %s: no red cross for the failed mod in the %s\n", tag, rail ? "top strip" : "side list"); t20++; }
                }
            }
        hsui::SettingsParse("win_w = 0\nwin_h = 0\n");
        hsui::g_set.railIn = 0;

        // live: new lines show while the page is open; scrolled up, the view stays where it is; A goes back to the newest
        {
            open(-1, hsui::VIEW_LOG);
            uint64_t f0, l0; bool bar;
            hsui::LogShown(&f0, &l0, &bar);
            if (l0 != g_ring.back().seq) { printf("T17 live: the newest line shown is %llu, not %llu\n", (unsigned long long)l0, (unsigned long long)g_ring.back().seq); t20++; }
            AddLine(1, "Ragdoll Button", "a new line while the page is open");
            AddLine(0, "hsml", "and another one");
            frame(0); frame(0);
            uint64_t f1, l1; hsui::LogShown(&f1, &l1, &bar);
            if (l1 != g_ring.back().seq) { printf("T17 live: a new line did not show (newest shown %llu, not %llu)\n", (unsigned long long)l1, (unsigned long long)g_ring.back().seq); t20++; }
            shot("t17-log-live", 0, 1);
            unsigned area = idIn("##lines");
            hsui::FocusProbed(area); frame(0); frame(0);
            for (int k = 0; k < 3; k++) press(0x2000);
            uint64_t f2, l2; hsui::LogShown(&f2, &l2, &bar);
            for (int k = 0; k < 5; k++) AddLine(k == 2 ? 2 : 0, "hsml-ui", "lines that come while the user reads older ones");
            frame(0); frame(0);
            uint64_t f3, l3; hsui::LogShown(&f3, &l3, &bar);
            if (hsui::LogFollows() || f3 != f2 || !bar) { printf("T17 live: scrolled up, new lines moved the view (top %llu, was %llu; follows %d, bar %d)\n", (unsigned long long)f3, (unsigned long long)f2, (int)hsui::LogFollows(), (int)bar); t20++; }
            shot("t17-log-scrolled-new-lines", 0, 1);
            press(0x1);   // A on the lines: the newest again
            uint64_t f4, l4; hsui::LogShown(&f4, &l4, &bar);
            if (!hsui::LogFollows() || l4 != g_ring.back().seq || bar) { printf("T17 live: A did not go back to the newest line (follows %d, last %llu)\n", (int)hsui::LogFollows(), (unsigned long long)l4); t20++; }
            // the mouse: the wheel over the lines scrolls up; a click at the scroll bar's top shows the oldest lines,
            // with "Older lines: see hsml.log" (1..40 were pushed out)
            measure(0);
            const hsui::ProbeItem* pa = probeOf(idIn("##lines"));
            const hsui::ProbeItem* pbar = probeOf(idIn("##bar"));
            if (!pa || !pbar) { printf("T17 log: no lines area or scroll bar drawn\n"); t20++; }
            else {
                io.AddMousePosEvent((pa->x0 + pa->x1) * 0.5f, (pa->y0 + pa->y1) * 0.5f); frame(0);
                io.AddMouseWheelEvent(0, 1.f); frame(0); frame(0);
                if (hsui::LogFollows()) { printf("T17 log: the wheel did not scroll the lines\n"); t20++; }
                for (int k = 0; k < 40 && !hsui::LogFollows(); k++) { io.AddMouseWheelEvent(0, -1.f); frame(0); frame(0); }
                if (!hsui::LogFollows()) { printf("T17 log: the wheel down did not come back to the newest line\n"); t20++; }
                io.AddMousePosEvent((pbar->x0 + pbar->x1) * 0.5f, pbar->y0 + 2.f); frame(0);
                io.AddMouseButtonEvent(0, true); frame(0); frame(0); frame(0);
                io.AddMouseButtonEvent(0, false); frame(0); frame(0);
                uint64_t f5; hsui::LogShown(&f5, nullptr, nullptr);
                if (f5 != g_ring.front().seq) { printf("T17 log: a click at the scroll bar's top shows line %llu first, not the oldest (%llu)\n", (unsigned long long)f5, (unsigned long long)g_ring.front().seq); t20++; }
                shot("t17-log-oldest", 0, 1);
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                padSpeaks();
            }
            // Copy (the pad: A on it): every line the filter shows, as hsml.log has them; Open folder
            auto expect = [&](bool warn, const char* mod) {
                std::string e;
                for (const FakeLine& l : g_ring) {
                    if ((warn && l.level < 1) || (mod[0] && l.mod != mod)) continue;
                    char head[64]; const char* lv[3] = {"info", "warning", "error"};
                    snprintf(head, sizeof head, "%02u:%02u:%02u.%03u %-7s [", l.ms / 3600000u % 24u, l.ms / 60000u % 60u, l.ms / 1000u % 60u, l.ms % 1000u, lv[l.level]);
                    e += head; e += l.mod; e += "] "; e += l.text; e += "\n";
                }
                return e;
            };
            open(-1, hsui::VIEW_LOG);
            g_copied.clear();
            focusPress(idIn("###copy"), 0x1);
            if (g_copied != expect(false, "")) { printf("T17 copy: the clipboard text differs from the lines (%zu bytes, wanted %zu)\n", g_copied.size(), expect(false, "").size()); t20++; }
            hsui::LogFilter(true, "Immersive Camera"); frame(0);
            std::vector<char> buf(200000);
            hsui::LogCopy(buf.data(), static_cast<int>(buf.size()));
            if (expect(true, "Immersive Camera") != buf.data()) { printf("T17 copy: with a filter the text differs from what it shows\n"); t20++; }
            hsui::LogFilter(false, ""); frame(0);
            int shown = g_logShown;
            focusPress(idIn("Open folder"), 0x1);
            if (g_logShown != shown + 1) { printf("T17 log: A on Open folder did not ask the host to show hsml.log\n"); t20++; }
            // the gear: back to the settings
            focusPress(idIn("##settings"), 0x1);
            if (hsui::ShownView() != 0) { printf("T17 log: the gear did not go back to the settings\n"); t20++; }
        }
        // no log on this host (the Switch host before it has one): the page says so
        {
            hsui::Host h2 = host; h2.LogRead = nullptr;
            hsui::Init(h2, "preview", "offline");
            open(-1, hsui::VIEW_LOG);
            shot("t20-log-none", 0, 2);
            t20 += layout("t20-log-none");
            hsui::Init(host, "preview", "offline");
        }
        // the Folder row (PC): a click opens the folder the core reported, nothing from mod.txt
        {
            open(idxReqs, 0); frame(0);
            float fx, fy;
            if (!hsui::FolderLink(&fx, &fy)) { printf("T20 folder: the info's Folder row is no link\n"); t20++; }
            else {
                g_folderOpened.clear();
                io.AddMousePosEvent(fx, fy); frame(0);
                io.AddMouseButtonEvent(0, true); frame(0); io.AddMouseButtonEvent(0, false); frame(0); frame(0);
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                if (g_folderOpened != rdir) { printf("T20 folder: a click opened \"%s\", not \"%s\"\n", g_folderOpened.c_str(), rdir); t20++; }
                padSpeaks();
            }
        }
        // keyboard only: arrows, Enter, Esc, Page Down / Up
        {
            hsui::Select(-1, 0); hsui::Opened(); frame(0); frame(0); frame(0);
            key(ImGuiKey_RightArrow);
            if (hsui::FocusInList()) { printf("T20 keys: Right from HSML's entry did not go into its page\n"); t20++; }
            for (int k = 0; k < 4 && GImGui->NavId != idIn("Show log"); k++) key(ImGuiKey_UpArrow);
            key(ImGuiKey_Enter);
            if (hsui::ShownView() != hsui::VIEW_LOG) { printf("T20 keys: Enter on Show log did not show the Log page\n"); t20++; }
            key(ImGuiKey_Escape);
            if (!hsui::FocusInList()) { printf("T20 keys: Esc did not go back to the list\n"); t20++; }
            key(ImGuiKey_PageDown);
            int now; hsui::Shown(&now);
            if (now != 0) { printf("T20 keys: Page Down showed entry %d, not the first mod\n", now); t20++; }
            key(ImGuiKey_PageUp);
            hsui::Shown(&now);
            if (now != -1) { printf("T20 keys: Page Up showed entry %d, not HSML's\n", now); t20++; }
            shot("t20-keys", 0, 1);
        }
        // the reset: Reset all, then Reset: every setting at its default
        {
            hsui::g_set.startNotice = 0; hsui::g_set.padLog = 1; hsui::g_set.openTime = 1200;
            open(-1, 0);
            focusPress(idIn("Reset all HSML settings"), 0x1);
            focusPress(idUnder("Reset all HSML settings", "Reset"), 0x1);
            hsui::Settings d;
            if (hsui::g_set.startNotice != d.startNotice || hsui::g_set.padLog != d.padLog || hsui::g_set.openTime != d.openTime || hsui::g_set.menuSize != d.menuSize) { printf("T20 reset: the settings are not the defaults after Reset\n"); t20++; }
            hsui::g_set = keep;
            hsui::SettingsParse("win_w = 0\n");
            frame(0);
        }
        // settings: log_detail (an older pad_log = 1 reads as verbose), start_notice; the text fits the hosts' buffers
        {
            hsui::Settings k2 = hsui::g_set;
            hsui::g_set.padLog = 0; hsui::SettingsParse("pad_log = 1\n");
            bool a = hsui::g_set.padLog == 1;
            hsui::SettingsParse("pad_log = 1\nlog_detail = 0\n");
            bool b = hsui::g_set.padLog == 0;
            hsui::g_set.padLog = 1; hsui::g_set.startNotice = 0;
            char t[4096]; int n = hsui::SettingsWrite(t, sizeof t);
            hsui::g_set.padLog = 0; hsui::g_set.startNotice = 1;
            hsui::SettingsParse(t);
            bool c = hsui::g_set.padLog == 1 && hsui::g_set.startNotice == 0;
            hsui::Host sw = host; sw.pc = false; sw.brand = "Mod Menu"; sw.brandShort = "Menu";
            hsui::Init(sw, "preview", "offline");
            int nsw = hsui::SettingsWrite(t, sizeof t);
            hsui::Init(host, "preview", "offline");
            printf("settings text: %d bytes on PC (buffer 2048), %d on Switch (buffer 1536)\n", n, nsw);
            if (!a || !b || !c || n >= 2048 || nsw >= 1536) { printf("T20 settings: pad_log as verbose %d, log_detail first %d, written and read back %d, sizes %d / %d\n", a, b, c, n, nsw); t20++; }
            hsui::g_set = k2;
        }
        // the start notice (the menu closed): drawn inside the game's picture, with the cross; it takes no input; 6 s and
        // gone for good; not after the menu was opened; not when it is off. Also on a narrow picture: wrapped
        {
            closed = true;
            for (int pass = 0; pass < 2; pass++) {
                dispW = pass ? 300.f * s : 0.f;
                hsui::NoticeRestart();
                measure(0);
                const hsui::ProbeItem* nb = nullptr; bool cross = false;
                for (int i = 0; i < npb; i++) { if (pb[i].kind == hsui::PROBE_NOTICE) nb = &pb[i]; if (pb[i].kind == hsui::PROBE_MARK && pb[i].shape == 2) cross = true; }
                const char* what = pass ? "start notice, narrow picture" : "start notice";
                float dw = dispW > 0 ? dispW : static_cast<float>(w);
                if (!nb || !cross) { printf("T20 %s: not drawn (or without its cross)\n", what); t20++; continue; }
                if (nb->x0 < 0 || nb->x1 > dw || nb->y1 > h) { printf("T20 %s: outside the picture (x %.0f..%.0f of %.0f)\n", what, nb->x0, nb->x1, dw); t20++; }
                t20 += layout(what);
                io.AddMousePosEvent((nb->x0 + nb->x1) * 0.5f, (nb->y0 + nb->y1) * 0.5f); frame(0); frame(0);
                if (io.WantCaptureMouse) { printf("T20 %s: it takes the mouse\n", what); t20++; }
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                shot(pass ? "t20-start-notice-narrow" : "t20-start-notice", 0, 1);
            }
            dispW = 0;
            hsui::NoticeRestart();
            for (int f = 0; f < 6 * 60 + 5; f++) frame(0);
            bool gone = !hsui::NoticeWanted();
            for (int f = 0; f < 60; f++) frame(0);
            hsui::NoticeRestart(); frame(0); hsui::Opened();
            bool opened = !hsui::NoticeWanted();
            hsui::NoticeRestart(); hsui::g_set.startNotice = 0;
            bool off = !hsui::NoticeWanted();
            hsui::g_set.startNotice = 1;
            if (!gone || !opened || !off) { printf("T20 start notice: gone after 6 s %d, gone once the menu opened %d, not shown when off %d\n", gone, opened, off); t20++; }
            closed = false;
            hsui::NoticeRestart();
            hsui::Opened();
        }
        hsui::g_set = keep;
        if (t20) printf("T17 / T20: %d problem(s)\n", t20); else printf("T17 / T20: ok\n");
        bad += t20;
    }
    printf("settings saved %d time(s), %d imgui assert(s)\n", g_saves, g_asserts);
    if (!pageOk) { printf("the mod's page did not register\n"); bad++; }
    if (g_asserts) bad++;
    printf(bad ? "ui preview: FAILED (%d)\n" : "ui preview: %d pictures ok\n", bad ? bad : shots);
    return bad;
}

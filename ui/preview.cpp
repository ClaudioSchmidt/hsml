// sh build.sh ui-preview: the shared menu without the game. Stands in for the core and the PC host: lists the mods of
// a mods folder (as the core would report them, nothing is loaded from there), loads one mod DLL for real (the
// example) so its page registers and draws through the API, runs the menu (menu.cpp) with pad presses and writes
// PNGs through the CPU painter (ui_paint.cpp, the one the Switch host will use).
// Usage: ui_preview <out dir> <mods dir | -> <mod dll | -> <that mod's folder (mod.txt)> [menu size %]
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cfloat>
#include <string>
#include <vector>
#include "imgui.h"
#include "menu.hpp"
#include "ui_paint.hpp"
#include "image_win.hpp"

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
static bool Any(const char* pattern) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}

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

int main(int argc, char** argv) {
    if (argc < 5) { printf("usage: ui_preview <out dir> <mods dir | -> <mod dll | -> <that mod's folder> [menu size %%]\n"); return 255; }
    const char* outDir = argv[1];
    hsui::Host host{};
    host.pc = true; host.Log = HostLog; host.Save = HostSave; host.KeyName = HostKeyName; host.Capturing = HostCapturing; host.Image = HostImage; host.ImageCount = HostImageCount; host.OnOff = HostOnOff; host.OpenUrl = HostOpenUrl;
    hsui::Init(host, "preview", "offline");
    if (argc > 5) hsui::g_set.menuSize = atoi(argv[5]);
    float s = static_cast<float>(hsui::g_set.menuSize) / 100.f;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    unsigned char* px; int tw, th;
    io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
    uipaint::Atlas atlas = {px, tw, th, io.Fonts->TexUvWhitePixel.x, io.Fonts->TexUvWhitePixel.y};
    hsui::Style(s, true);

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
    bool pageOk = true;
    if (strcmp(argv[3], "-")) {   // one mod loaded for real: its HsmlInit registers its page through the API
        static HsmlApi api = {HSML_VERSION, sizeof(HsmlApi), 0x100000000000ull, 0x80020000ull, outDir, HostOf, Hook, ApiLog, HostSym, HookHost,
                              "offline", "", "preview", MenuRegister, MenuOpenPage, Zero, Zero};
        char meta[4096], path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\mod.txt", argv[4]);
        const char* folder = "HSML Example";
        hsui::ModSeen(folder, argv[4], ReadText(path, meta, sizeof meta) ? meta : nullptr, hsui::MOD_LOADING);
        HMODULE m = LoadLibraryA(argv[3]);
        auto init = m ? reinterpret_cast<HsmlInitFn>(reinterpret_cast<void*>(GetProcAddress(m, "HsmlInit"))) : nullptr;
        if (!init) { printf("could not load %s (error %lu)\n", argv[3], GetLastError()); return 255; }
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
    auto shot = [&](const char* name, unsigned long long buttons, int frames) {
        for (int f = 0; f < frames; f++) {
            io.DisplaySize = ImVec2(static_cast<float>(w), static_cast<float>(h));
            io.DeltaTime = 1.f / 60;
            hsui::FeedPad(f < held ? buttons : 0, 0, 0);
            ImGui::NewFrame();
            hsui::Build();
            ImGui::Render();
        }
        ImDrawData* dd = ImGui::GetDrawData();
        uipaint::Target t = {reinterpret_cast<uint32_t*>(img.data()), w, h, w};
        uipaint::Stats st{};
        uipaint::Paint(dd, t, atlas, 0xff402818u, &st);
        char path[600]; snprintf(path, sizeof path, "%s/%d-%s.png", outDir, ++shots, name);
        bool ok = WritePng(path, img.data(), w, h);
        printf("%s: %d triangles (%d quads, %d glyphs, %d other)%s\n", path, dd->TotalIdxCount / 3, st.quads, st.glyphs, st.tris, ok ? "" : " (NOT WRITTEN)");
        if (!ok || dd->TotalIdxCount < 300) bad++;
    };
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
        hsui::ModSeen("Url Test", "", "name = Url Test\nurl = https://gamebanana.com/mods/741559\n", hsui::MOD_RUNNING);
        hsui::Select(hsui::ModCount() - 1, 0); shot("link-url", 0, 4);
        if (!hsui::LinkAt(0, &lx, &ly) || hsui::LinkAt(1, &lx, &ly)) { printf("links: url = did not give one link\n"); bad++; }
        hsui::g_set.railIn = 1;
    }
    printf("settings saved %d time(s), %d imgui assert(s)\n", g_saves, g_asserts);
    if (!pageOk) { printf("the mod's page did not register\n"); bad++; }
    if (g_asserts) bad++;
    printf(bad ? "ui preview: FAILED (%d)\n" : "ui preview: %d pictures ok\n", bad ? bad : shots);
    return bad;
}

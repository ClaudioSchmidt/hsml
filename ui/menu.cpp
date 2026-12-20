// hsml-ui: the shared menu (see menu.hpp).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cfloat>
#include <cstddef>
#include <initializer_list>
#include "imgui.h"
#include "imgui_internal.h"
#include "menu.hpp"
#include "hsml_kit.hpp"   // (sdk/: the pages' rows, heads, marks, measures and colours; mods draw with the same kit)

namespace hsui {

Settings g_set;

namespace {

Host g_host;
char g_release[32] = "?", g_port[64] = "?";
float g_screenK = 1.f;           // ScreenScale
float g_fontK = 1.f;             // FontScale
// the menu's name where players read it: HSML on PC, the host's brand elsewhere (Host::brand)
const char* Brand() { return g_host.brand ? g_host.brand : "HSML"; }
const char* BrandShort() { return g_host.brandShort ? g_host.brandShort : "HSML"; }
float MenuScale() { return static_cast<float>(g_set.menuSize) / 100.f * g_screenK; }

// a link of a mod (mod.txt: "link = <text> | <address>", or the older "url = <address>", named after its site)
struct Link { char text[40], addr[200]; };
constexpr int MAX_LINKS = 4;
struct Mod {
    char folder[128], dir[300], name[80], version[32], author[64], about[240], license[64], regName[64];
    Link links[MAX_LINKS]; int nlinks;
    int state;
    char why[300];               // MOD_FAILED: why it did not load, as the core said ("" = it did not say)
    // what its mod.txt asks for (requires, depends / optional, conflicts), as the info's rows show it ("" = nothing)
    char needs[96], works[96], conflicts[96];
    bool hasPage, badPage;
    HsmlMenuPage page;
    int wish;                    // On / Off asked for in the menu, for the next game start: 0 none, 1 on, 2 off
    bool imagesAsked;
    int images, imgAt;           // how many images its folder has (once imagesAsked), and the one on screen
};
constexpr int MAX_MODS = 48;
Mod g_mods[MAX_MODS];
int g_nmods;
int g_sel = -1, g_view;          // -1 = HSML's own entry; view 0 = info, 1 = the mod's page
volatile int g_wantSel = -2;     // OpenPage from another thread
bool g_focusRail, g_focusPage;
int g_hold;                      // frames in which focus does not pick an entry: a focus move asked for is still on its way
int g_focEntry = -2, g_focEntryWas = -2;   // the list entry that has the pad's focus: this frame so far / the frame before (-2 none)
bool g_inList, g_wasInList;      // the pad's focus is on an entry of the mod list: this frame so far / the frame before
bool g_focusRailNext;            // focus the shown entry in the next frame (asked after the list was drawn)
bool g_mouseLast;                // the last input was the mouse: nothing here moves the focus then (the mouse needs none)
bool g_winApply = true;          // set the window's size from the settings in the next frame
int g_sizeEdit = -1;             // the Menu size slider's value while it is dragged
ImVec2 g_enabledAt; bool g_enabledShown;   // the info's Enabled box as drawn in this frame (its centre)
ImVec2 g_arrow[2]; bool g_arrowShown;   // the info's image arrows as drawn in this frame (their centres)
bool g_onIcon, g_wasOnIcon;      // the pad's focus is on an entry's info icon: this frame so far / the frame before
bool g_onToggle, g_wasOnToggle;  // ... on the side list's toggle button
ImVec2 g_splitAt; bool g_splitShown;   // the edge between the side list and the page as drawn (its centre)
ImRect g_pageRect;               // the page (right of the side list) as drawn in the frame before
ImGuiID g_headId[2]; ImGuiWindow* g_headWin;   // a mod's settings page's head buttons (Save, Info; else Info) and their window, as drawn
ImGuiWindow* g_railWin;          // the side list's window, as drawn
bool g_navEaten;                 // a d-pad / arrow move was used inside the page (the Log page scrolled): no crossing over
int g_resetAsk;                  // "Reset all settings" asks first (hsk::Confirm's state): 0 the button, else the question
double g_noticeT; bool g_noticeDone;   // the start notice: how long it has shown; gone for good
double g_copiedT = -10;          // the Log page's Copy: when it last copied (its label says so for a moment)

// ---- layout probe (the preview's checks, menu.hpp): every probed item as drawn, with the clip rect around it ----
ProbeItem* g_probe; int g_probeCap; int* g_probeN;
unsigned g_focusReq;             // FocusProbed: the pad's focus goes onto this item when it is drawn next
// (c0 / c1: the left and right edge it must stay inside, when not its window's: the Log page's lines)
void ProbeRect(ImVec2 a, ImVec2 b, int line, int kind, unsigned id = 0, int shape = 0, ImU32 col = 0, float c0 = 0.f, float c1 = 0.f, const char* src = "menu.cpp") {
    if (!g_probe || *g_probeN >= g_probeCap) return;
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (c1 <= c0) { c0 = w->ClipRect.Min.x; c1 = w->ClipRect.Max.x; }
    g_probe[(*g_probeN)++] = {a.x, a.y, b.x, b.y, c0, c1, w->ID, id, line, kind, shape, col, src, 0u, false};
}
void Probe(int line, const char* src = "menu.cpp") {   // the item just drawn
    ImGuiContext& g = *GImGui;
    if (g_focusReq && g.LastItemData.ID == g_focusReq) {   // (scrolled into view too, as a move of the pad does)
        ImGui::SetFocusID(g_focusReq, g.CurrentWindow); ImGui::SetNavCursorVisible(true); ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY); g_focusReq = 0;
    }
    if (!g_probe) return;
    bool nav = g.LastItemData.ID && !(g.LastItemData.ItemFlags & (static_cast<int>(ImGuiItemFlags_NoNav) | static_cast<int>(ImGuiItemFlags_Disabled)));
    ProbeRect(g.LastItemData.Rect.Min, g.LastItemData.Rect.Max, line, nav ? PROBE_NAV : PROBE_ITEM, g.LastItemData.ID, 0, 0, 0.f, 0.f, src);
}
#define PR() Probe(__LINE__)
// The kit's items report here through ImGui's io.UserData (sdk/hsml_kit.hpp, ProbeHook): HSML's own pages and a mod's
// page drawn with the kit (its own copy of the kit, in its DLL) alike. Set while the preview probes or focuses an item
void KitItem(void*, const char* src, int line) { Probe(line, src); }
void KitRect(void*, float x0, float y0, float x1, float y1, int kind, int shape, unsigned col, float c0, float c1, const char* src, int line) {
    ProbeRect(ImVec2(x0, y0), ImVec2(x1, y1), line, kind, 0, shape, col, c0, c1, src);
}
// (the kit's LineTools: the line's text, then its tools)
void KitLineText(void*, unsigned lineId, float x0, float y0, float x1, float y1, const char* src, int line) {
    ProbeRect(ImVec2(x0, y0), ImVec2(x1, y1), line, PROBE_LINETEXT, lineId, 0, 0, 0.f, 0.f, src);
}
void KitTool(void*, unsigned lineId, const char* src, int line) {
    int n = g_probeN ? *g_probeN : 0;
    Probe(line, src);
    if (g_probe && *g_probeN > n) g_probe[*g_probeN - 1].owner = lineId;
}
void KitTree(void*, const char* src, int line) {
    int n = g_probeN ? *g_probeN : 0;
    Probe(line, src);
    if (g_probe && *g_probeN > n) g_probe[*g_probeN - 1].openable = true;
}
hsk::ProbeHook g_kitHook = {hsk::PROBE_MAGIC2, nullptr, KitItem, KitRect, KitLineText, KitTool, KitTree};
void KitHookOn() { if (ImGui::GetCurrentContext()) ImGui::GetIO().UserData = &g_kitHook; }

constexpr int RAIL_MIN = 120, RAIL_DEFAULT = 210;   // the side list's width at Menu size 100 %
const ImU32 COL_GOOD = hsk::GOOD, COL_WARN = hsk::WARN, COL_BAD = hsk::BAD;   // (the kit's state colours)
const char* const* const TRIG_NAMES = hsk::TRIGGER_NAMES;
using hsk::MARK_DOT; using hsk::MARK_RING; using hsk::MARK_CROSS;
// The keys of the menu, one text each, where the top line and the Controls section show them (PC: the keyboard's too)
const char* KeyHint(int k) {
    switch (k) {
        case 0: return "A: Select";
        case 1: return g_host.pc ? "R / L or Page Down / Up: Select mod" : "R / L: Select mod";
        default: return g_host.pc ? "Minus or F2: Toggle side panel" : "Minus: Toggle side panel";
    }
}
const char* const HSML_AUTHOR = "ClaudioSchmidt";   // (the GitHub name, as the mods have it)
const Link HSML_LINKS[] = {{"GameBanana", "https://gamebanana.com/tools/25276"}, {"GitHub", "https://github.com/ClaudioSchmidt/hsml"}};   // HSML's own pages: Source in About
// recording the open buttons: 0 off, 1 waiting until the pad is let go, 2 recording (pad thread; the result goes to
// g_capResult, which the menu's frame takes and saves)
volatile int g_padCap, g_capResult = -1;
// a tooltip for the item just drawn (the kit's: after a short pause, by the mouse or the pad's focus, wrapped at 40
// letters; mouseOnly: the mouse only)
void Tip(const char* text, bool mouseOnly = false) { hsk::Tip(text, mouseOnly); }

void Cp(char* d, size_t cap, const char* s) { snprintf(d, cap, "%s", s ? s : ""); }
bool Same(const char* a, const char* b) {
    for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return false;
    return !*a && !*b;
}
void Logf(const char* fmt, const char* a, const char* b = "") {
    if (!g_host.Log) return;
    char t[512]; snprintf(t, sizeof t, fmt, a, b);
    g_host.Log(t);
}

// a link's text from its address: the site's name for the usual ones, else its domain
void SiteName(const char* addr, char* out, size_t cap) {
    const char* h = strstr(addr, "://"); h = h ? h + 3 : addr;
    if (!strncmp(h, "www.", 4)) h += 4;
    char d[64]; size_t n = 0;
    while (h[n] && h[n] != '/' && h[n] != ':' && n < sizeof d - 1) { d[n] = h[n]; n++; }
    d[n] = 0;
    static const struct { const char* host; const char* name; } known[] = {
        {"gamebanana.com", "GameBanana"}, {"github.com", "GitHub"}, {"gitlab.com", "GitLab"}, {"nexusmods.com", "Nexus Mods"}, {"codeberg.org", "Codeberg"}};
    for (auto& k : known) if (!strcmp(d, k.host)) { Cp(out, cap, k.name); return; }
    Cp(out, cap, d[0] ? d : addr);
}
void AddLink(Mod& m, const char* text, const char* addr) {
    if (m.nlinks >= MAX_LINKS || !addr[0]) return;
    for (int i = 0; i < m.nlinks; i++) if (!strcmp(m.links[i].addr, addr)) return;   // a folder reported twice reads its meta twice
    Link& l = m.links[m.nlinks++];
    Cp(l.addr, sizeof l.addr, addr);
    if (text && text[0]) Cp(l.text, sizeof l.text, text); else SiteName(addr, l.text, sizeof l.text);
}

// one more entry of a requirement row ("a, b"); an entry already there (a folder reported twice) is not doubled
void AddReq(char* row, size_t cap, const char* entry) {
    if (!entry[0] || strstr(row, entry)) return;
    size_t n = strlen(row);
    snprintf(row + n, cap - n, "%s%s", n ? ", " : "", entry);
}
// mod.txt's requirement lines as the core reads them (loader/core.cpp): "hsml 2.1", "<id> [<version>]": the version is
// the last word when it starts with a digit. Shown as "HSML 2.1 or newer", "<id> 1.2 or newer", "<id>"
void ReqText(const char* v, bool hsml, char* out, size_t cap) {
    char id[96]; Cp(id, sizeof id, v);
    const char* ver = "";
    if (char* sp = strrchr(id, ' ')) if (sp[1] >= '0' && sp[1] <= '9') { *sp = 0; ver = sp + 1; while (sp > id && (sp[-1] == ' ' || sp[-1] == '\t')) *--sp = 0; }
    if (hsml && Same(id, "hsml")) snprintf(out, cap, ver[0] ? "HSML %s or newer" : "HSML", ver);
    else if (ver[0]) snprintf(out, cap, "%s %s or newer", id, ver);
    else snprintf(out, cap, "%s", id);
}

// mod.txt: "key = value" lines; # starts a comment line
void Meta(Mod& m, const char* text) {
    while (text && *text) {
        const char* e = strchr(text, '\n');
        size_t n = e ? static_cast<size_t>(e - text) : strlen(text);
        char line[400]; if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, text, n); line[n] = 0;
        text = e ? e + 1 : nullptr;
        char* eq = strchr(line, '=');
        char* k = line; while (*k == ' ' || *k == '\t' || static_cast<unsigned char>(*k) == 0xef || static_cast<unsigned char>(*k) == 0xbb || static_cast<unsigned char>(*k) == 0xbf) k++;
        if (!eq || *k == '#') continue;
        *eq = 0;
        char* v = eq + 1; while (*v == ' ' || *v == '\t') v++;
        for (char* t = v + strlen(v); t > v && (t[-1] == ' ' || t[-1] == '\r' || t[-1] == '\t'); ) *--t = 0;
        for (char* t = k + strlen(k); t > k && (t[-1] == ' ' || t[-1] == '\t'); ) *--t = 0;
        if (!strcmp(k, "name")) Cp(m.name, sizeof m.name, v);
        else if (!strcmp(k, "version")) Cp(m.version, sizeof m.version, v);
        else if (!strcmp(k, "author")) Cp(m.author, sizeof m.author, v);
        else if (!strcmp(k, "about")) Cp(m.about, sizeof m.about, v);
        else if (!strcmp(k, "url")) AddLink(m, nullptr, v);
        else if (!strcmp(k, "link")) {   // "<text> | <address>"; no "|": the address alone
            char* bar = strchr(v, '|');
            if (!bar) { AddLink(m, nullptr, v); continue; }
            *bar = 0;
            char* a = bar + 1; while (*a == ' ' || *a == '\t') a++;
            for (char* t = v + strlen(v); t > v && (t[-1] == ' ' || t[-1] == '\t'); ) *--t = 0;
            AddLink(m, v, a);
        }
        else if (!strcmp(k, "license")) Cp(m.license, sizeof m.license, v);
        else if (!strcmp(k, "requires") || !strcmp(k, "depends") || !strcmp(k, "optional") || !strcmp(k, "conflicts")) {
            if (!v[0]) continue;
            char t[128]; ReqText(v, k[0] == 'r', t, sizeof t);
            if (k[0] == 'r' || k[0] == 'd') AddReq(m.needs, sizeof m.needs, t);
            else if (k[0] == 'o') AddReq(m.works, sizeof m.works, t);
            else AddReq(m.conflicts, sizeof m.conflicts, t);
        }
    }
}
Mod* ByFolder(const char* folder) {
    for (int i = 0; i < g_nmods; i++) if (!strcmp(g_mods[i].folder, folder)) return &g_mods[i];
    return nullptr;
}
int ByName(const char* mod) {
    for (int i = 0; i < g_nmods; i++) if (Same(g_mods[i].regName, mod)) return i;
    for (int i = 0; i < g_nmods; i++) if (Same(g_mods[i].name, mod) || Same(g_mods[i].folder, mod)) return i;
    return -2;
}
Mod* Add(const char* folder) {
    if (g_nmods >= MAX_MODS) return nullptr;
    Mod& m = g_mods[g_nmods++];
    m = {};
    Cp(m.folder, sizeof m.folder, folder);
    Cp(m.name, sizeof m.name, folder + (folder[0] == '_' || folder[0] == '-'));
    return &m;
}

// focus goes to the next item; with a pad or the keyboard in use its frame shows at once, so A works without a move first
// First the window itself: the item focused so far may sit in a window drawn later in this frame, and it would take
// the nav window back there, which cancels the request (ImGui's SetNavWindow drops a pending move)
// The request itself is SetKeyboardFocusHere's without its activation: that one starts text entry on a slider or a
// number field, and then the row has the input and the menu's own buttons do nothing
int g_wayIn;                     // frames left in which the pad's way into a page may still land (WayInNotOnArrows)
void FocusNext() {
    ImGuiContext& g = *GImGui;
    if (g_mouseLast) return;   // a click chose it: no focus frame, no scrolling to a first row. ImGui keeps the clicked
                               // item as the place the pad goes on from, so the pad resumes there
    g_wayIn = 4;
    ImGui::SetWindowFocus();
    ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down, ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi | ImGuiNavMoveFlags_NoSetNavCursorVisible,
                                ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
    g.NavTabbingDir = 1;
    g.NavTabbingCounter = 1;
    ImGuiInputSource src = GImGui->NavInputSource;
    if (src == ImGuiInputSource_Gamepad || src == ImGuiInputSource_Keyboard) ImGui::SetNavCursorVisible(true);
}
// A page's tab strip that scrolls (the kit's BeginTabs) draws its < > arrows before its tabs, so the way in (FocusNext,
// or Right from the list onto the item nearest in height) would land on <, which A would only scroll. Landed there in
// the frames after a way in: the focus goes onto the tab that shows instead (Down then goes into its first row). The
// arrows stay where they are for the mouse, and the d-pad can still move onto them from the page (Phase 5c). The same
// for a d-pad move straight from the list or the strip names onto an arrow
void WayInNotOnArrows() {
    if (g_wayIn <= 0 && !g_wasInList) return;
    if (g_wayIn > 0) g_wayIn--;
    ImGuiContext& g = *GImGui;
    if (!g.NavId) return;
    for (int i = 0; i < g.TabBars.GetMapSize(); i++) {
        ImGuiTabBar* tb = g.TabBars.TryGetMapData(i);
        if (!tb || tb->CurrFrameVisible != g.FrameCount || !tb->SelectedTabId) continue;
        if (g.NavId != ImHashStr("##<", 0, tb->ID) && g.NavId != ImHashStr("##>", 0, tb->ID)) continue;
        ImGui::SetFocusID(tb->SelectedTabId, tb->Window);
        ImGui::SetNavCursorVisible(true);
        g_wayIn = 0;
        return;
    }
}

bool Dirty(const Mod& m) { return m.hasPage && m.page.Save && (!m.page.Dirty || m.page.Dirty(m.page.user)); }
// the status, where the list's dot shows it: a tooltip on the entry (the mouse only)
const char* StateText(const Mod& m) {
    if (m.badPage) return "Loaded; its page was built for another menu version";
    switch (m.state) {
        case MOD_RUNNING: return m.wish == 2 ? "Loaded; off at the next game start" : Dirty(m) ? "Unsaved changes" : "Loaded";
        case MOD_FAILED: return "Not loaded: see hsml.log";
        case MOD_LOADING: return "Starting";
        default: return m.wish == 1 ? "Off; on at the next game start" : "Off";
    }
}

void ToggleRail() { g_set.railIn = !g_set.railIn; if (g_host.Save) g_host.Save(); }

ImU32 DotOf(const Mod& m) {
    return m.state == MOD_RUNNING ? (Dirty(m) ? COL_WARN : COL_GOOD) : m.state == MOD_FAILED ? COL_BAD : ImGui::GetColorU32(ImGuiCol_TextDisabled);
}
// what an entry shows when it is chosen: the mod's settings page, or its info when it has none (its info icon shows
// the info of a mod with a page)
int DefView(int i) { return i >= 0 && i < g_nmods && g_mods[i].hasPage ? 1 : 0; }
// An entry was chosen: it shows its settings (or its info). enter (A): the pad's focus goes in, onto the first row.
// Without it (the pad's focus moved onto the entry, or a click) the focus stays where it is
void Pick(int i, bool enter) {
    g_sel = i;
    g_view = DefView(i);
    if (enter) { g_focusPage = true; g_hold = 3; }
}
// What the pad and the mouse do on an entry (just drawn; focused: the entry or its info icon has the pad's focus).
// The d-pad moves freely, as everywhere in the window. Focus moved onto an entry, or a click on it, shows its settings
// (its info when it has none); A also takes the focus in. The info icon (A or a click) shows the mod's info. Focus
// that comes back into the list from the right side (left from a page, up from under the top strip) goes to the
// entry that is shown, not to whichever entry sits at that height: it would show another mod
void EntryInput(int i, bool act, bool info, bool focused) {
    g_inList |= focused;
    if (info) { g_sel = i; g_view = 0; g_hold = 3; return; }   // (the focus stays on the icon: Right goes on into the info)
    if (act) {
        if (g_mouseLast) { g_sel = i; g_view = DefView(i); g_hold = 3; }
        else Pick(i, true);
        return;
    }
    if (ImGui::IsMouseDown(0)) return;   // (a mouse press focuses the item under it at once: the click decides, above)
    if (focused) g_focEntry = i;
    if (!focused || g_hold || g_sel == i) return;
    if (!g_wasInList) { g_focusRailNext = true; g_hold = 3; return; }
    // Only focus that moved onto this entry shows it. Focus that just rests here must not: another entry was chosen
    // without the focus following (a mod's shortcut opened its page, or R / L stepped, while the mouse spoke last, so
    // no focus is moved), and this one would take the menu back at once
    if (i == g_focEntryWas) return;
    Pick(i, false);
}
// the list's own highlight: dark enough for the grey second line (ImGui's default one is a light blue)
const ImVec4 LIST_SEL(0.15f, 0.27f, 0.45f, 1.f), LIST_HOVER(0.19f, 0.34f, 0.57f, 1.f), LIST_ACTIVE(0.23f, 0.41f, 0.68f, 1.f);
const ImU32 COL_SUB_LIT = IM_COL32(205, 214, 228, 255);   // the second line on a highlighted entry
// ---- layout pieces: the kit's (sdk/hsml_kit.hpp); what only these pages need is below ----
// A status mark (the kit's shapes: loaded / unsaved a filled dot, off a ring, not loaded a cross)
void StatusMark(ImDrawList* dl, ImVec2 c, float r, ImU32 col, int shape) { hsk::Mark(dl, c, r, col, shape); }
int MarkOf(const Mod& m) { return m.state == MOD_FAILED ? MARK_CROSS : m.state == MOD_OFF ? MARK_RING : MARK_DOT; }
using hsk::SameLineIfFits;
using hsk::Span;
using hsk::Spans;

// A text that works as a link (PC: it opens something): the list's blue, a button for the mouse and the pad, underlined
// under the pointer or the pad's focus. Wider than the row: wrapped (then brighter instead of underlined)
const ImVec4 COL_LINK = hsk::LINK;
bool LinkText(const char* id, const char* text) {
    ImU32 col = ImGui::GetColorU32(COL_LINK);
    ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(text);
    float w = ImGui::GetContentRegionAvail().x;
    bool one = ts.x <= w;
    Span sp = {text, col, 0.f};
    float maxX = p.x + ts.x, h = one ? ts.y : Spans(nullptr, p, w, 0.f, &sp, 1, &maxX);
    bool press = ImGui::InvisibleButton(id, ImVec2(ImMax(maxX - p.x, 1.f), h), ImGuiButtonFlags_EnableNav);
    ImGui::RenderNavCursor(ImRect(p, ImVec2(maxX, p.y + h)), ImGui::GetItemID());
    bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (one) {
        dl->AddText(p, col, text);
        if (hot) dl->AddLine(ImVec2(p.x, p.y + ts.y), ImVec2(p.x + ts.x, p.y + ts.y), col, ImMax(1.f, ImGui::GetFontSize() / 14.f));
    } else {
        sp.col = hot ? ImGui::GetColorU32(ImGuiCol_Text) : col;
        Spans(dl, p, w, 0.f, &sp, 1);
    }
    return press;
}
// The icons are drawn (the menu's font has no icon glyphs). Info: a ring with an "i"; gear: a wheel with 8 teeth
void InfoGlyph(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    dl->AddCircle(c, r, col, 0, ImMax(1.f, r * 0.14f));
    float w = ImMax(1.f, r * 0.2f);
    dl->AddRectFilled(ImVec2(c.x - w * 0.5f, c.y - r * 0.12f), ImVec2(c.x + w * 0.5f, c.y + r * 0.55f), col);
    dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.42f), w * 0.65f, col);
}
void GearGlyph(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    for (int k = 0; k < 8; k++) {
        float a = static_cast<float>(k) * IM_PI / 4.f, ca = ImCos(a), sa = ImSin(a);
        dl->AddLine(ImVec2(c.x + ca * r * 0.55f, c.y + sa * r * 0.55f), ImVec2(c.x + ca * r, c.y + sa * r), col, r * 0.32f);
    }
    dl->AddCircle(c, r * 0.6f, col, 0, r * 0.3f);
}
// a button with an icon (side: its height; w: its width, 0 = square). framed: a button's background as every button
// has (beside other buttons); else only under the mouse (in a list entry). The pad's focus frame as every item's
bool IconButton(const char* id, float side, void (*glyph)(ImDrawList*, ImVec2, float, ImU32), ImU32 col, bool framed = false, float w = 0.f) {
    if (w <= 0.f) w = side;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool press = ImGui::InvisibleButton(id, ImVec2(w, side), ImGuiButtonFlags_EnableNav);   // (ImGui leaves invisible buttons out of the pad's moves by default)
    ImGuiID iid = ImGui::GetItemID();
    ImRect bb(p, ImVec2(p.x + w, p.y + side));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (framed || hov || act)
        dl->AddRectFilled(bb.Min, bb.Max, ImGui::GetColorU32(act ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button), ImGui::GetStyle().FrameRounding);
    ImGui::RenderNavCursor(bb, iid);
    glyph(dl, ImVec2(p.x + w * 0.5f, p.y + side * 0.5f), ImMin(w, side) * (framed ? 0.3f : 0.34f), col);
    return press;
}

// one entry of the rail: a status dot, the name and a second line; a mod's entry also an info icon at its right end,
// centred in height (info: it was pressed; focused: the entry or the icon has the pad's focus)
// icon: 0 none, 1 the info icon (a button), 2 a gear (a picture: the menu's own entry, where the mods have their info)
bool RailEntry(int id, const char* name, const char* sub, ImU32 dot, int shape, bool selected, int icon, bool* info, bool* focused, const char* tip) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushID(id);
    float lh = ImGui::GetTextLineHeight();
    float h = lh * 2 + st.ItemSpacing.y * 0.5f;
    float side = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    bool act = ImGui::Selectable("##e", selected, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, h));
    if (tip) Tip(tip, true);
    bool lit = selected || ImGui::IsItemHovered() || ImGui::IsItemFocused();
    *focused = ImGui::IsItemFocused();
    ImVec2 after = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float r = hsk::MarkR();
    if (dot) StatusMark(dl, ImVec2(p.x + r + st.FramePadding.x * 0.5f, p.y + lh * 0.5f), r, dot, shape);
    float x = p.x + r * 2 + st.FramePadding.x * 1.5f;
    float textEnd = icon ? p.x + w - side - st.ItemInnerSpacing.x : p.x + w;
    dl->PushClipRect(p, ImVec2(textEnd, p.y + h), true);
    dl->AddText(ImVec2(x, p.y), ImGui::GetColorU32(ImGuiCol_Text), name);
    dl->AddText(ImVec2(x, p.y + lh + st.ItemSpacing.y * 0.5f), lit ? COL_SUB_LIT : ImGui::GetColorU32(ImGuiCol_TextDisabled), sub);
    dl->PopClipRect();
    *info = false;
    if (icon == 2) GearGlyph(dl, ImVec2(p.x + w - side * 0.5f, p.y + h * 0.5f), side * 0.34f, lit ? COL_SUB_LIT : ImGui::GetColorU32(ImGuiCol_TextDisabled));
    if (icon == 1) {
        ImGui::SetCursorScreenPos(ImVec2(p.x + w - side, p.y + (h - side) * 0.5f));
        *info = IconButton("##i", side, InfoGlyph, lit ? COL_SUB_LIT : ImGui::GetColorU32(ImGuiCol_TextDisabled));
        Tip("Info");
        if (ImGui::IsItemFocused()) { *focused = true; g_onIcon = true; }
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy(ImVec2(0, 0));   // (the cursor moved back: this keeps the window's content size and the next row's place)
    }
    ImGui::PopID();
    return act;
}

void Rail() {
    ImGui::PushStyleColor(ImGuiCol_Header, LIST_SEL);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, LIST_HOVER);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, LIST_ACTIVE);
    bool info, foc;
    if (g_focusRail && g_sel == -1) FocusNext();
    char own[48]; snprintf(own, sizeof own, "%s Settings", BrandShort());
    bool act = RailEntry(0, own, "Size, controls, log", 0, MARK_DOT, g_sel == -1, 2, &info, &foc, nullptr);
    EntryInput(-1, act, info, foc);
    for (int i = 0; i < g_nmods; i++) {
        const Mod& m = g_mods[i];
        if (g_focusRail && g_sel == i) FocusNext();
        act = RailEntry(i + 1, m.name, m.version, DotOf(m), MarkOf(m), g_sel == i, 1, &info, &foc, StateText(m));
        EntryInput(i, act, info, foc);
    }
    ImGui::PopStyleColor(3);
    g_focusRail = false;
}

// The list toggled in: no side bar, the mods as a strip of names in the top line (status dot + name each, the
// selected one marked). When they don't fit it scrolls sideways, with a counter at each end ("< 17", "3 >")
bool Chip(int id, const char* name, ImU32 dot, int shape, bool selected) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushID(id);
    float lh = ImGui::GetTextLineHeight(), r = hsk::MarkR();
    float lead = dot ? r * 2 + st.ItemInnerSpacing.x : 0;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool act = ImGui::Selectable("##c", selected, 0, ImVec2(ImGui::CalcTextSize(name).x + lead, lh));
    bool lit = selected || ImGui::IsItemHovered() || ImGui::IsItemFocused();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (dot) StatusMark(dl, ImVec2(p.x + r, p.y + lh * 0.5f), r, dot, shape);
    dl->AddText(ImVec2(p.x + lead, p.y), ImGui::GetColorU32(lit ? ImGuiCol_Text : ImGuiCol_TextDisabled), name);
    ImGui::PopID();
    return act;
}

// a counter at one end of the strip: how many mods are out of view on that side; a click brings them in
bool StripMore(const char* label, float w, bool any) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // the pad walks the names (and R / L the mods), not these
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(st.FramePadding.x, 0));
    ImGui::BeginDisabled(!any);
    bool press = ImGui::Button(label, ImVec2(w, 0));
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    ImGui::PopItemFlag();
    return press;
}

void Strip() {
    static int shown = -3, hidL, hidR;   // hidL / hidR: names out of view at each end, from the frame before
    static float push;                   // a counter was clicked: scroll by this much
    const ImGuiStyle& st = ImGui::GetStyle();
    float gap = st.ItemSpacing.x * 2.5f, lh = ImGui::GetTextLineHeight();
    bool over = hidL || hidR;
    float bw = ImGui::CalcTextSize("< 00").x + st.FramePadding.x * 2;
    char l[24], r[24];
    snprintf(l, sizeof l, hidL ? "< %d###l" : "<###l", hidL);
    snprintf(r, sizeof r, hidR ? "%d >###r" : ">###r", hidR);
    int step = 0;
    if (over) { if (StripMore(l, bw, hidL != 0)) step = -1; ImGui::SameLine(); }
    float w = ImGui::GetContentRegionAvail().x - (over ? bw + st.ItemSpacing.x : 0);
    // Room for the names' whole boxes with a margin: a box is taller and wider than its text by the item spacing, and
    // where it reaches out of the child by a pixel (it did at Menu sizes like 143 %: rounding), ImGui lets go of the
    // focused item on a d-pad move (its clamp for gamepad moves), and a move that then finds nothing leaves no focus
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - st.ItemSpacing.y);
    ImGui::BeginChild("strip", ImVec2(w, lh + st.ItemSpacing.y * 2), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    ImGui::SetCursorPos(ImVec2(st.ItemSpacing.x, st.ItemSpacing.y));
    ImGui::PushStyleColor(ImGuiCol_Header, LIST_SEL);   // (popped before EndChild: they are on this child's stack)
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, LIST_HOVER);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, LIST_ACTIVE);
    if (push != 0) { ImGui::SetScrollX(ImGui::GetScrollX() + push); push = 0; }
    float x0 = ImGui::GetWindowPos().x, x1 = x0 + ImGui::GetWindowSize().x;
    int nl = 0, nr = 0;
    for (int i = -1; i < g_nmods; i++) {
        if (i >= 0) ImGui::SameLine(0, gap);
        if (g_focusRail && g_sel == i) FocusNext();
        bool act = i < 0 ? Chip(0, BrandShort(), 0, MARK_DOT, g_sel == -1)
                         : Chip(i + 1, g_mods[i].name, DotOf(g_mods[i]), MarkOf(g_mods[i]), g_sel == i);
        if (i >= 0) Tip(StateText(g_mods[i]), true);
        EntryInput(i, act, false, ImGui::IsItemFocused());
        // out of view = cut by more than the highlight's margin (a name's box is wider than its text by the item spacing)
        if (ImGui::GetItemRectMin().x < x0 - st.ItemSpacing.x) nl++; else if (ImGui::GetItemRectMax().x > x1 + st.ItemSpacing.x) nr++;
        if (g_sel == i && shown != i) { ImGui::SetScrollHereX(0.5f); shown = i; }   // the selected one stays in view
    }
    ImGui::PopStyleColor(3);
    g_focusRail = false;
    ImGui::EndChild();
    if (over) { ImGui::SameLine(); if (StripMore(r, bw, hidR != 0)) step = 1; }
    hidL = nl; hidR = nr;
    if (step) push = static_cast<float>(step) * w * 0.7f;
}

// The head of a mod's info, one layout for every mod: its image in a fixed 16:9 box at the left (any size and shape,
// fitted inside, never cropped; no image: the mod's initials on a colour made from its name), beside it the name,
// version and author in one line, the about text. A page narrower than the box: the box shrinks with it (16:9)
// Several images (banner, banner2 ..): "<" and ">" in the box's lower corners with "2 / 4" between them; it stays on
// the first one until the user steps. Only the image on screen is asked from the host
void InfoHead(Mod& m, float s) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // 240 x 135 at Menu size 100 % (its own rule, in pixels x Menu size: a picture, not text, so not the kit's em units)
    float bw = ImMin(240.f * s, ImMax(ImGui::GetContentRegionAvail().x, 60.f * s)), bh = bw * 9.f / 16.f;
    ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + bw, p.y + bh);
    unsigned long long tex = 0; int iw = 0, ih = 0;
    if (!m.imagesAsked) { m.imagesAsked = true; m.images = g_host.ImageCount && m.dir[0] ? g_host.ImageCount(m.dir) : 0; }
    if (m.imgAt >= m.images) m.imgAt = 0;
    bool has = g_host.Image && m.images > 0 && g_host.Image(m.dir, m.imgAt, &tex, &iw, &ih) && iw > 0 && ih > 0;
    if (has) {
        dl->AddRectFilled(p, q, IM_COL32(0, 0, 0, 255), st.FrameRounding);
        float k = ImMin(bw / static_cast<float>(iw), bh / static_cast<float>(ih)), w = static_cast<float>(iw) * k, h = static_cast<float>(ih) * k;
        ImVec2 a(ImFloor(p.x + (bw - w) * 0.5f), ImFloor(p.y + (bh - h) * 0.5f)), b(a.x + w, a.y + h);
        if (tex) dl->AddImage(static_cast<ImTextureID>(tex), a, b);
        else {   // a host that can't draw images (the preview): where the image would sit
            dl->AddRectFilled(a, b, IM_COL32(62, 84, 118, 255));
            char t[32]; snprintf(t, sizeof t, "%d x %d", iw, ih);
            ImVec2 ts = ImGui::CalcTextSize(t);
            dl->AddText(ImVec2(a.x + (w - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), IM_COL32_WHITE, t);
        }
    } else {
        float hue = static_cast<float>(ImHashStr(m.name) % 360u) / 360.f;
        dl->AddRectFilled(p, q, ImColor::HSV(hue, 0.5f, 0.38f), st.FrameRounding);
        char ini[3] = {}; int n = 0;
        for (const char* c = m.name; *c && n < 2; c++) if ((c == m.name || c[-1] == ' ') && *c != ' ') ini[n++] = static_cast<char>(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        ImFont* f = ImGui::GetFont();
        float fs = ImGui::GetFontSize() * 3.f;
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, ini);
        dl->AddText(f, fs, ImVec2(p.x + (bw - ts.x) * 0.5f, p.y + (bh - ts.y) * 0.5f), IM_COL32_WHITE, ini);
    }
    if (m.images > 1) {
        float fh = ImGui::GetFrameHeight(), pad = st.FramePadding.y;
        float y = q.y - fh - pad;
        dl->AddRectFilled(ImVec2(p.x, y - pad), q, IM_COL32(0, 0, 0, 150), st.FrameRounding, ImDrawFlags_RoundCornersBottom);
        char cnt[16]; snprintf(cnt, sizeof cnt, "%d / %d", m.imgAt + 1, m.images);
        ImVec2 ts = ImGui::CalcTextSize(cnt);
        dl->AddText(ImVec2(p.x + (bw - ts.x) * 0.5f, y + (fh - ts.y) * 0.5f), IM_COL32_WHITE, cnt);
        int step = 0;
        ImGui::PushID("img");
        ImGui::SetCursorScreenPos(ImVec2(p.x + pad, y));
        if (g_focusPage && !m.hasPage) { FocusNext(); g_focusPage = false; }   // a mod without a settings page: the pad's way in
                                                                                 // (with one: its Settings button, below)
        if (ImGui::Button("<", ImVec2(fh, fh))) step = -1;
        PR();
        g_arrow[0] = ImVec2(p.x + pad + fh * 0.5f, y + fh * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(q.x - pad - fh, y));
        if (ImGui::Button(">", ImVec2(fh, fh))) step = 1;
        PR();
        g_arrow[1] = ImVec2(q.x - pad - fh * 0.5f, y + fh * 0.5f);
        ImGui::PopID();
        g_arrowShown = true;
        if (step) m.imgAt = (m.imgAt + step + m.images) % m.images;   // shows from the next frame on
        ImGui::SetCursorScreenPos(p);
    }
    ImGui::Dummy(ImVec2(bw, bh));
    SameLineIfFits(hsk::TEXT_MIN_EM * hsk::Em(), st.ItemSpacing.x * 2);   // (the kit's rule: the text beside the image when it gets TEXT_MIN_EM, else below)
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.f);
    ImGui::SetWindowFontScale(1.5f);
    ImGui::TextUnformatted(m.name); PR();
    ImGui::SetWindowFontScale(1.f);
    // (its status is in the list and the top strip: user)
    if (m.version[0] && m.author[0]) ImGui::TextDisabled("%s  -  by %s", m.version, m.author);
    else if (m.version[0]) ImGui::TextDisabled("%s", m.version);
    else if (m.author[0]) ImGui::TextDisabled("by %s", m.author);
    if (m.version[0] || m.author[0]) PR();
    if (m.about[0]) { ImGui::Spacing(); ImGui::TextUnformatted(m.about); PR(); }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
}

// a row of the info's Details (an empty value: no row); links in the list's blue
void InfoRow(const char* label, const char* value, bool link = false) {
    if (!value[0]) return;
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label); PR();
    ImGui::TableNextColumn();
    if (link) ImGui::PushStyleColor(ImGuiCol_Text, COL_LINK);
    ImGui::TextWrapped("%s", value); PR();
    if (link) ImGui::PopStyleColor();
}

// A row of links: their texts in the list's blue next to each other (to the next line when the row is full). Where
// the host can open them (PC): each is a button for the mouse and the pad, underlined under the pointer, the address
// as its tooltip. Else (Switch): text, the address as its tooltip
ImVec2 g_linkAt[MAX_LINKS]; int g_linksShown;
ImVec2 g_folderAt; bool g_folderShown;   // the info's Folder link as drawn in this frame (its centre)
ImVec2 g_reasonAt; bool g_reasonShown;   // the info's "Not loaded" line as drawn in this frame: its top and bottom (x, y)
void LinkRow(const char* label, const Link* links, int n) {
    if (n <= 0) return;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label); PR();
    ImGui::TableNextColumn();
    for (int i = 0; i < n; i++) {
        ImVec2 ts = ImGui::CalcTextSize(links[i].text);
        if (i) SameLineIfFits(ts.x, st.ItemSpacing.x * 3);
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (g_host.OpenUrl) { if (LinkText("##l", links[i].text)) OpenLink(links[i].addr); }
        else ImGui::TextColored(COL_LINK, "%s", links[i].text);
        PR();
        Tip(links[i].addr);
        if (i < MAX_LINKS) { g_linkAt[i] = ImVec2(p.x + ts.x * 0.5f, p.y + ts.y * 0.5f); g_linksShown = i + 1; }
        ImGui::PopID();
    }
}

// every wish as the core reads it at the next start
void WriteOnOff() {
    if (!g_host.OnOff) return;
    char t[8192]; int n = 0; t[0] = 0;
    for (int i = 0; i < g_nmods && n < static_cast<int>(sizeof t) - 200; i++)
        if (g_mods[i].wish) n += snprintf(t + n, sizeof t - n, "%s = %s\n", g_mods[i].wish == 1 ? "on" : "off", g_mods[i].folder);
    g_host.OnOff(t);
}

// A mod's info: the head (image, name, version and author, about), a row with its Settings button and the Enabled
// box (the box goes below when the page is too narrow for both), then its Details. The pad's way in: the Settings
// button (without one: the image arrows, else the Enabled box)
void ModInfo(Mod& m, float s) {
    const ImGuiStyle& st = ImGui::GetStyle();
    InfoHead(m, s);
    ImGui::Spacing(); ImGui::Spacing();
    bool row = false;   // something drawn in the action row
    if (m.hasPage) {
        if (g_focusPage) { FocusNext(); g_focusPage = false; }
        float fh = ImGui::GetFrameHeight();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float tw = ImGui::CalcTextSize("Settings").x;
        if (ImGui::Button("##settings", ImVec2(fh + tw + st.FramePadding.x * 2, fh))) { g_view = 1; g_focusPage = true; g_hold = 3; return; }
        PR();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        GearGlyph(dl, ImVec2(p.x + st.FramePadding.x + fh * 0.4f, p.y + fh * 0.5f), fh * 0.3f, ImGui::GetColorU32(ImGuiCol_Text));
        dl->AddText(ImVec2(p.x + st.FramePadding.x + fh, p.y + st.FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), "Settings");
        row = true;
    } else if (m.badPage) {
        ImGui::TextWrapped("This mod's settings page was built for another version of the menu. The mod runs and its settings file still works.");
        PR();
    } else if (m.state == MOD_RUNNING) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("No settings page"); PR();
        row = true;
    } else if (m.state == MOD_FAILED) {   // its state and the core's reason (wrapped on a narrow page); the Enabled box goes below
        float y0 = ImGui::GetCursorScreenPos().y;
        hsk::StateLine(MARK_CROSS, COL_BAD, "Not loaded:", m.why[0] ? m.why : "see hsml.log");
        g_reasonAt = ImVec2(y0, ImGui::GetItemRectMax().y); g_reasonShown = true;
    }
    if (g_host.OnOff && m.dir[0]) {   // On / Off: its folder is renamed at the next game start (a loaded mod can't be taken out)
        if (row) SameLineIfFits(hsk::TickW("Enabled"), hsk::WideGap());   // (else below the Settings button)
        bool now = m.state != MOD_OFF, want = m.wish ? m.wish == 1 : now;
        if (g_focusPage) { FocusNext(); g_focusPage = false; }
        if (ImGui::Checkbox("Enabled", &want)) { m.wish = want == now ? 0 : want ? 1 : 2; WriteOnOff(); }
        PR();
        Tip("Takes effect at the next game start.");
        g_enabledAt = ImVec2(ImGui::GetItemRectMin().x + ImGui::GetFrameHeight() * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        g_enabledShown = true;
        if (m.wish) {
            const char* t = m.wish == 1 ? "on at the next game start" : "off at the next game start";
            SameLineIfFits(ImGui::CalcTextSize(t).x);
            hsk::Label(t, COL_WARN);
        }
    }
    g_focusPage = false;   // (nothing here to take it)
    if (!m.nlinks && !m.license[0] && !m.dir[0] && !m.needs[0] && !m.works[0] && !m.conflicts[0]) return;
    ImGui::Spacing();
    hsk::Section("Details");
    if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        LinkRow("Source", m.links, m.nlinks);   // (its pages, its code: the author's choice)
        InfoRow("License", m.license);
        InfoRow("Needs", m.needs);              // (mod.txt's requires and depends lines, HSML 2.1)
        InfoRow("Works with", m.works);         // (optional)
        InfoRow("Conflicts with", m.conflicts);
        if (m.dir[0] && g_host.OpenFolder) {    // PC: a click or A opens it (the folder the core reported, never mod.txt's text)
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("Folder"); PR();
            ImGui::TableNextColumn();
            if (LinkText("##folder", m.folder)) g_host.OpenFolder(m.dir);
            PR();
            Tip("Opens this mod's folder");
            g_folderAt = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f); g_folderShown = true;
        } else if (m.dir[0]) InfoRow("Folder", m.folder);   // (a host without mod folders: Switch)
        ImGui::EndTable();
    }
}

void FillFrame(HsmlMenuFrame& fr, float s) {
    fr = {};
    fr.size = sizeof fr;
    fr.imguiContext = ImGui::GetCurrentContext();
    ImGuiMemAllocFunc af; ImGuiMemFreeFunc ff;
    ImGui::GetAllocatorFunctions(&af, &ff, &fr.imguiAllocUser);
    fr.imguiAlloc = af; fr.imguiFree = ff;
    fr.scale = s;
}

void ModPage(Mod& m, float s) {
    const ImGuiStyle& st = ImGui::GetStyle();
    bool dirty = Dirty(m);
    const char* save = dirty ? "Save *" : "Save";
    float side = ImGui::GetFrameHeight(), bw = side;   // the info icon
    if (m.page.Save) bw += ImGui::CalcTextSize(save).x + st.FramePadding.x * 2 + st.ItemSpacing.x;
    // the head: the mod's name, wrapped in the room the buttons leave (the kit's rule: text wraps, it is not cut), its
    // version beside it when both fit on one line (the list shows it too); Save and Info at the right end
    const char* sub = m.version;
    float x0 = ImGui::GetCursorPosX(), room = ImGui::GetContentRegionAvail().x - bw - hsk::WideGap(), nameW = ImGui::CalcTextSize(m.name).x;
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(x0 + ImMax(room, ImGui::GetFontSize() * 4.f));
    ImGui::TextUnformatted(m.name); PR();
    ImGui::PopTextWrapPos();
    if (sub[0] && nameW + st.ItemSpacing.x + ImGui::CalcTextSize(sub).x <= room) { ImGui::SameLine(); ImGui::TextDisabled("%s", sub); PR(); }
    ImGui::SameLine(ImMax(ImGui::GetWindowWidth() - bw - st.WindowPadding.x, x0));
    if (m.page.Save) {
        if (dirty) ImGui::PushStyleColor(ImGuiCol_Text, COL_WARN);
        bool press = ImGui::Button(save);
        if (dirty) ImGui::PopStyleColor();
        PR();
        g_headId[0] = ImGui::GetItemID();
        Tip("Writes this mod's settings file.");
        if (press) m.page.Save(m.page.user);
        ImGui::SameLine();
    }
    if (IconButton("##info", side, InfoGlyph, ImGui::GetColorU32(ImGuiCol_Text), true)) g_view = 0;   // (the focus stays on it)
    PR();
    g_headId[g_headId[0] ? 1 : 0] = ImGui::GetItemID(); g_headWin = ImGui::GetCurrentWindow();
    Tip("Info");
    ImGui::Separator();
    ImGui::BeginChild("modpage", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
    if (g_focusPage) { FocusNext(); g_focusPage = false; }
    HsmlMenuFrame fr;
    FillFrame(fr, s);
    ImGuiErrorRecoveryState rec;   // a page that leaves a Begin / Push open doesn't break the menu's frame
    ImGui::ErrorRecoveryStoreState(&rec);
    m.page.Draw(m.page.user, &fr);
    ImGui::ErrorRecoveryTryToRecoverState(&rec);
    ImGui::EndChild();
}

void SaveSet() { if (g_host.Save) g_host.Save(); }
const char* ButtonsText(int mask, char* out, int cap) {
    int n = 0; out[0] = 0;
    for (int k = 0; k < 16; k++) if ((mask >> k) & 1) n += snprintf(out + n, cap - n, "%s%s", n ? " + " : "", PadButtonName(k));
    if (!n) snprintf(out, cap, "none");
    return out;
}

// "3 mods loaded, 1 not loaded" (2.1): what the core did with the mods, with its mark (the list's shapes)
void ModsSummary(char* t, int cap, ImU32* col, int* shape) {
    int run = 0, bad = 0, off = 0;
    for (int i = 0; i < g_nmods; i++) { run += g_mods[i].state == MOD_RUNNING; bad += g_mods[i].state == MOD_FAILED; off += g_mods[i].state == MOD_OFF; }
    int n = 0;
    if (!run && !bad && !off) n = snprintf(t, cap, "No mods found");
    else n = snprintf(t, cap, "%d mod%s loaded", run, run == 1 ? "" : "s");
    if (bad && n < cap) n += snprintf(t + n, cap - n, ", %d not loaded", bad);
    if (off && n < cap) snprintf(t + n, cap - n, ", %d off", off);
    *col = bad ? COL_BAD : run ? COL_GOOD : ImGui::GetColorU32(ImGuiCol_TextDisabled);
    *shape = bad ? MARK_CROSS : run ? MARK_DOT : MARK_RING;
}

// The Controls section: what opens the menu, as one binding row of the kit (as the mods' controls): Buttons (Set records
// one, or two pressed together; X: none), Trigger, Time, PC key; each with its reset. Narrow: a block. Then the keys
// inside the menu
bool g_timeEdit;                 // the open time was changed: kept when the slider is let go (not on every step of a drag)
void HsmlControls() {
    if (g_capResult >= 0) { g_set.openButtons = g_capResult; g_capResult = -1; SaveSet(); }
    static const char* const HELP[5] = {"", "Press Set, then one button or two together, then let go. X: none.",
                                        "Tap: one press. Double tap: two presses within the time. Hold: held for the time.",
                                        "Double tap: the most time between the two presses. Hold: how long to hold.",
                                        "Press Set, then the keyboard key to use (Esc: none). X: none."};
    const Settings def;
    bool keyCol = g_host.pc && g_host.KeyName;
    char bt[64], dbt[64], kn[64] = "", dkn[64] = "";
    ButtonsText(g_set.openButtons, bt, sizeof bt);
    ButtonsText(def.openButtons, dbt, sizeof dbt);
    bool keyCap = keyCol && g_host.Capturing && g_host.Capturing();
    if (keyCol) { if (g_set.openKey) g_host.KeyName(g_set.openKey, kn, sizeof kn); else Cp(kn, sizeof kn, "none"); g_host.KeyName(def.openKey, dkn, sizeof dkn); }
    float nameW = ImMax(ImGui::CalcTextSize(bt).x, ImGui::CalcTextSize("press...").x);
    float keyW = ImMax(ImGui::CalcTextSize(kn).x, ImGui::CalcTextSize("press a key").x);
    static const char* const ACTIONS[1] = {"Open menu"};
    hsk::Binds b;
    if (!hsk::BeginBinds(b, "open", keyCol, nameW, keyW, HELP, ACTIONS, 1)) return;
    hsk::BindCell(b, 0); hsk::BindAction(ACTIONS[0], "What opens and closes this menu.");
    hsk::BindCell(b, 1);
    switch (hsk::BindSet(b, 1, bt, g_padCap != 0, "press...", g_set.openButtons != 0, g_set.openButtons == def.openButtons, dbt, HELP[1])) {
        case hsk::BIND_SET: StartPadCapture(); break;
        case hsk::BIND_CANCEL: g_padCap = 0; break;
        case hsk::BIND_CLEAR: g_padCap = 0; g_set.openButtons = 0; SaveSet(); break;
        case hsk::BIND_RESET: g_padCap = 0; g_set.openButtons = def.openButtons; SaveSet(); break;
    }
    hsk::BindCell(b, 2);
    if (hsk::Choice("##trig", &g_set.openTrigger, TRIG_NAMES, 3, HELP[2], &def.openTrigger)) SaveSet();
    hsk::BindCell(b, 3);
    {
        float sec = static_cast<float>(g_set.openTime) / 1000.f, dsec = static_cast<float>(def.openTime) / 1000.f;
        ImGui::BeginDisabled(g_set.openTrigger == TRIG_TAP);
        if (hsk::SliderF("##time", &sec, 0.2f, 2.f, "%.2f s", HELP[3], &dsec)) { g_set.openTime = static_cast<int>(sec * 1000.f + 0.5f); g_timeEdit = true; }
        ImGui::EndDisabled();
        if (g_timeEdit && !ImGui::IsAnyItemActive()) { g_timeEdit = false; SaveSet(); }
    }
    if (keyCol) {
        hsk::BindCell(b, 4);
        // (the host ends a key recording with the next key itself: no Cancel)
        switch (hsk::BindSet(b, 4, kn, keyCap, "press a key", g_set.openKey != 0, g_set.openKey == def.openKey, dkn, HELP[4], false)) {
            case hsk::BIND_SET: if (g_host.CaptureKey) g_host.CaptureKey(); break;
            case hsk::BIND_CLEAR: g_set.openKey = 0; SaveSet(); break;
            case hsk::BIND_RESET: g_set.openKey = def.openKey; SaveSet(); break;
        }
    }
    hsk::EndBinds();   // (user 2026-11-26: no text lines; the menu's keys stand in the top line)
}

// About: laid out as a mod's info (name large, release and author, what it is, Details rows), and what the list's marks mean
void HsmlAbout() {
    hsk::Section("About");
    ImGui::PushTextWrapPos(0.f);
    ImGui::SetWindowFontScale(1.5f);
    if (g_host.brand) ImGui::TextUnformatted(Brand()); else ImGui::TextUnformatted("HSML Mod Menu");
    PR();
    ImGui::SetWindowFontScale(1.f);
    ImGui::PopTextWrapPos();
    char t[160];
    snprintf(t, sizeof t, "%s  -  by %s", g_release, HSML_AUTHOR);
    hsk::Hint(t);
    ImGui::Spacing();
    // (one text on every host: it describes HSML, whose menu this is on both)
    hsk::Para("Mod loader for Hookshot based PC ports of Ocarina of Time (Switch 2), with a shared mod menu (PC / Switch emulator).");
    ImGui::Spacing();
    int run = 0, pages = 0;
    for (int i = 0; i < g_nmods; i++) { run += g_mods[i].state == MOD_RUNNING; pages += g_mods[i].hasPage; }
    if (ImGui::BeginTable("about", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        int nl = 0; for (const Link& l : HSML_LINKS) nl += l.addr[0] != 0;
        LinkRow("Source", HSML_LINKS, nl);
        InfoRow("License", "MIT");
        snprintf(t, sizeof t, g_host.pc ? "%s (PC)" : "%s", g_port);
        InfoRow("Port", t);
        snprintf(t, sizeof t, "%d loaded, %d configurable", run, pages);
        InfoRow("Mods", t);
        snprintf(t, sizeof t, "Dear ImGui %s by Omar Cornut (MIT)", IMGUI_VERSION);
        InfoRow("Built with", t);
        if (g_host.brand) InfoRow("", "Fast Travel's screen path by HanSoloBlaster and afiaka87 (MIT)");
        // what the list's marks mean: a mark and its word are one piece, the row wraps between pieces
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextDisabled("Status"); PR();
        ImGui::TableNextColumn();
        static const struct { ImU32 col; int shape; const char* text; } dots[] = {
            {COL_GOOD, MARK_DOT, "loaded"}, {COL_WARN, MARK_DOT, "unsaved changes"}, {COL_BAD, MARK_CROSS, "not loaded"}, {0, MARK_RING, "off"}};
        for (int i = 0; i < 4; i++) {
            if (i) SameLineIfFits(hsk::MarkTextW(dots[i].text), hsk::WideGap());
            hsk::MarkText(dots[i].shape, dots[i].col, dots[i].text);
        }
        ImGui::EndTable();
    }
}

// The menu's own page: Log (what loaded, the way to the Log page, its settings), Menu (size, side list, controller,
// remember, reset), Controls (what opens the menu, the keys inside it) and About (laid out as a mod's info). Its rows
// share one label column (the kit's rule), so the controls of both sections line up
void HsmlPage() {
    if (g_focusPage) { FocusNext(); g_focusPage = false; }   // onto the first row
    const char* labels[8]; int nl = 0;
    labels[nl++] = "Log detail";
    if (g_host.pc) labels[nl++] = "Start notice";
    labels[nl++] = "Menu size";
    if (g_host.sharpText) labels[nl++] = "Text";
    labels[nl++] = "Enable sidebar";
    if (g_host.pc || g_host.touch) labels[nl++] = "Controller input in menu";
    labels[nl++] = "Remember menu state";
    const hsk::Rows rows = hsk::LabelColumn(labels, nl);
    const float tickMin = ImGui::GetFrameHeight();   // (a tick box never goes below its label)

    hsk::Section("Log");
    {   // where the user lands: what loaded and what not, and the Log page one press away
        char t[96]; ImU32 col; int shape;
        ModsSummary(t, sizeof t, &col, &shape);
        hsk::MarkText(shape, col, t, true);
        SameLineIfFits(hsk::ButtonW("Show log"), hsk::WideGap());
        if (hsk::Button("Show log", g_host.LogRead ? "The newest lines of the log, as they come." : "This platform keeps no log.")) { g_view = VIEW_LOG; g_focusPage = true; g_hold = 3; }
    }
    {
        static const char* const DETAIL[] = {"Normal", "Verbose"};
        const char* help = "Verbose: also a line for every change of the controller's buttons (to find out why a button does nothing).";
        hsk::Row(rows, "Log detail", help, hsk::ChoiceW(DETAIL, 2));
        int d = g_set.padLog != 0;
        if (hsk::Choice("##detail", &d, DETAIL, 2, help)) { g_set.padLog = d; SaveSet(); }
    }
    if (g_host.pc) {
        const char* help = "When a mod did not load: one line on the game's picture for 6 seconds at start.";
        hsk::Row(rows, "Start notice", help, tickMin);
        bool on = g_set.startNotice != 0;
        if (hsk::Tick("##notice", &on, help)) { g_set.startNotice = on; SaveSet(); }
    }

    hsk::Section("Menu");
    if (g_sizeEdit < 0) g_sizeEdit = g_set.menuSize;
    hsk::Row(rows, "Menu size", "Scales the whole menu.", ImGui::CalcTextSize("300 %").x * 3);
    ImGui::SliderInt("##size", &g_sizeEdit, 75, 300, "%d %%");   // set when the slider is let go: the window would move under it
    PR();
    Tip("Scales the whole menu.");
    if (ImGui::IsItemDeactivatedAfterEdit()) { g_set.menuSize = g_sizeEdit; SaveSet(); }
    else if (!ImGui::IsItemActive()) g_sizeEdit = g_set.menuSize;
    if (g_host.sharpText) {   // (PC: from Windows' own font file; nothing is shipped)
        static const char* const TEXT[] = {"Classic", "Sharp"};
        const char* help = "Sharp: Windows' Segoe UI drawn at the menu's own size, crisp at every Menu size. Mods' pages use it too.";
        hsk::Row(rows, "Text", help, hsk::ChoiceW(TEXT, 2));
        int t = g_set.textSharp != 0;
        if (hsk::Choice("##text", &t, TEXT, 2, help)) { g_set.textSharp = t; SaveSet(); }
    }
    {
        const char* help = "Off: the mods are listed in the top line instead.";
        hsk::Row(rows, "Enable sidebar", help, tickMin);
        bool side = !g_set.railIn;
        if (hsk::Tick("##sidebar", &side, help)) ToggleRail();
    }
    if (g_host.pc || g_host.touch) {   // (only where a mouse or a finger can work the menu instead)
        // (PC, user 2026-11-26: only the controller needs the choice; the keyboard plays the game either way)
        const char* help = g_host.pc ? "On: the controller works the menu. Off: the game keeps the controller. Either way the mouse works the menu and the keyboard plays the game (it types while a text field is open)."
                                     : "Off: the game keeps the controller while the menu is open; touch works the menu.";
        hsk::Row(rows, "Controller input in menu", help, tickMin);
        bool takes = !g_set.passInput;
        if (hsk::Tick("##controller", &takes, help)) { g_set.passInput = !takes; SaveSet(); }
    }
    {
        char help[96]; snprintf(help, sizeof help, "Reopens where you left off. Off: opens at %s Settings.", BrandShort());
        hsk::Row(rows, "Remember menu state", help, tickMin);
        bool rem = g_set.remember != 0;
        if (hsk::Tick("##remember", &rem, help)) { g_set.remember = rem; SaveSet(); }
    }
    {   // every setting of this page back to its default, after a question (the focus goes to Cancel)
        char t[64], q[80];
        snprintf(t, sizeof t, "Reset all %s settings", BrandShort());
        snprintf(q, sizeof q, "Reset every %s setting to its default?", BrandShort());
        if (hsk::Confirm(t, q, &g_resetAsk, "Reset", "Size, list, controls and log settings back to their defaults. Asks first.")) {
            g_set = Settings(); g_sizeEdit = -1; g_winApply = true; g_padCap = 0;
            SaveSet(); Logf("menu: settings reset to their defaults%s", "");
        }
    }

    hsk::Section("Controls");
    HsmlControls();
    HsmlAbout();
}

// ---- Log page (HSML Settings > Log, 2.1): the newest lines of the host's log, live ----
// Each frame while it shows, LogRead(newest, null) says whether a line came; only then (or when the filter or the
// scroll position changed) the ring is read once from its oldest line, and only what the view can show is kept: at
// most LOG_KEEP lines that pass the filter, LOG_TEXT characters each (a longer one ends in "...": Copy gives it whole),
// the mods' names for the filter and a few line numbers around the top line, for scrolling. Not a copy of the ring:
// one block of ~38 KB from ImGui's allocator at the first showing, kept
constexpr int LOG_KEEP = 128, LOG_TEXT = 256, LOG_MOD = 24, LOG_NAMES = 24, LOG_NEAR = 16;
struct LogKept { uint64_t seq; uint32_t ms; int level; char mod[LOG_MOD]; char text[LOG_TEXT]; };
struct LogView {
    bool warnOnly; char mod[LOG_MOD];         // the filter: warnings and errors only; one mod ("" = all)
    bool follow; uint64_t top;                // the newest line stays in view; else (scrolled up) the view starts at top
    uint64_t ref;                             // the top line shown in the frame before: prev, next and before count from it
    LogKept kept[LOG_KEEP]; int nKept, head;  // follow: the newest lines that pass (a ring from head); else the first from top on
    char names[LOG_NAMES][LOG_MOD]; int nNames;   // the mods in the ring (the filter's choices)
    uint64_t prev[LOG_NEAR]; int nPrev;       // the lines that pass right before ref (oldest first)
    uint64_t next[LOG_NEAR]; int nNext;       // ... right after it
    int total, before;                        // the lines that pass; ... before ref
    uint64_t firstSeq, newest;                // the ring's oldest line (above 1: older ones were pushed out); LogRead's newest
    int jump; uint64_t jumpSeq;               // the scroll bar asks for the jump-th line that passes (-1: no)
    bool dirty, read;                         // read again this frame; read at least once
    uint64_t shownFirst, shownLast; int shown; bool bar;   // as drawn
    ImGuiID area; int runDir, run; double runT;            // the lines' item; a held d-pad's repeats (faster when held)
};
LogView* g_log;
const ImU32 COL_MOD = IM_COL32(140, 172, 220, 255);   // a log line's mod name
const char* const LEVEL_WORD[3] = {"info", "warning", "error"};

bool LogPasses(const LogView& v, int level, const char* mod) {
    return !(v.warnOnly && level < HSML_LOG_WARNING) && !(v.mod[0] && strncmp(v.mod, mod, LOG_MOD - 1));
}
void LogCollect(void* user, const LogLine* l) {   // (the host's lock is held: copy and return)
    LogView& v = *static_cast<LogView*>(user);
    const char* mod = l->mod ? l->mod : "";
    if (!v.firstSeq) v.firstSeq = l->seq;
    int k = 0;
    while (k < v.nNames && strncmp(v.names[k], mod, LOG_MOD - 1)) k++;
    if (k == v.nNames && k < LOG_NAMES) Cp(v.names[v.nNames++], LOG_MOD, mod);
    if (!LogPasses(v, l->level, mod)) return;
    if (v.total++ == v.jump) v.jumpSeq = l->seq;
    if (l->seq < v.ref) {
        v.before++;
        if (v.nPrev == LOG_NEAR) { memmove(v.prev, v.prev + 1, sizeof v.prev[0] * (LOG_NEAR - 1)); v.nPrev--; }
        v.prev[v.nPrev++] = l->seq;
    } else if (l->seq > v.ref && v.nNext < LOG_NEAR) v.next[v.nNext++] = l->seq;
    LogKept* d = nullptr;
    if (v.follow) {
        if (v.nKept < LOG_KEEP) d = &v.kept[(v.head + v.nKept++) % LOG_KEEP];
        else { d = &v.kept[v.head]; v.head = (v.head + 1) % LOG_KEEP; }
    } else if (l->seq >= v.top && v.nKept < LOG_KEEP) d = &v.kept[v.nKept++];
    if (!d) return;
    d->seq = l->seq; d->ms = l->ms; d->level = l->level < 0 ? 0 : l->level > 2 ? 2 : l->level;
    Cp(d->mod, LOG_MOD, mod);
    const char* t = l->text ? l->text : "";
    size_t n = strlen(t);
    if (n < LOG_TEXT) memcpy(d->text, t, n + 1);
    else {   // (cut on a character's start)
        size_t c = LOG_TEXT - 4;
        while (c > 0 && (static_cast<unsigned char>(t[c]) & 0xc0) == 0x80) c--;
        memcpy(d->text, t, c); memcpy(d->text + c, "...", 4);
    }
}
const LogKept& LogAt(const LogView& v, int i) { return v.kept[(v.head + i) % LOG_KEEP]; }   // the i-th kept, oldest first
void LogPass(LogView& v) {
    v.nKept = v.head = v.nNames = v.nPrev = v.nNext = v.total = v.before = 0;
    v.firstSeq = v.jumpSeq = 0;
    v.newest = g_host.LogRead(0, LogCollect, &v);
    v.dirty = false; v.read = true;
}
void LogUpdate(LogView& v) {
    uint64_t n = g_host.LogRead(v.newest, nullptr, nullptr);
    if (n != v.newest || v.dirty || !v.read || v.jump >= 0) LogPass(v);
    if (v.jump >= 0) {
        if (v.jumpSeq) { v.top = v.ref = v.jumpSeq; v.follow = false; }
        v.jump = -1;
        LogPass(v);
    }
}
// lines < 0: towards the older lines (up), > 0: the newer ones; past the newest the view follows again
void LogScroll(LogView& v, int lines) {
    if (lines < 0) {
        int k = ImMin(-lines, v.nPrev);
        if (!k) return;
        v.top = v.prev[v.nPrev - k]; v.follow = false;
    } else {
        if (v.follow) return;
        int k = ImMin(lines, v.nNext);
        if (k) v.top = v.next[k - 1]; else v.follow = true;
    }
    v.ref = v.top; v.dirty = true;
}
void LogFollowNewest(LogView& v) { if (!v.follow) { v.follow = true; v.dirty = true; } }

// one line: time, level word (in its colour: it reads without the colour too), mod, text, wrapped inside w. Wide: time
// and level are columns and the text's rows start under the text; narrow: the rows after the first are indented
float DrawLogLine(ImDrawList* dl, const LogKept& k, ImVec2 p, float w, bool wide, float colT, float colL, float* maxX) {
    char tm[16];
    snprintf(tm, sizeof tm, "%02u:%02u:%02u", k.ms / 3600000u % 24u, k.ms / 60000u % 60u, k.ms / 1000u % 60u);
    ImU32 dis = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    ImU32 lc = k.level == 2 ? COL_BAD : k.level == 1 ? COL_WARN : dis;
    Span sp[4] = {{tm, dis, wide ? colT : 0.f}, {LEVEL_WORD[k.level], lc, wide ? colL : 0.f}, {k.mod, COL_MOD, 0.f}, {k.text, ImGui::GetColorU32(ImGuiCol_Text), 0.f}};
    return Spans(dl, p, w, wide ? colT + colL : ImGui::GetFontSize(), sp, 4, maxX);
}

// The lines in the rectangle a..b: following, the newest at the bottom (all of them from the top when they fit); scrolled
// up, from the top line down. Only whole lines. "Older lines: see hsml.log" above the oldest when lines were pushed out
void LogLines(LogView& v, ImVec2 a, ImVec2 b) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float pad = st.FramePadding.x, fs = ImGui::GetFontSize(), gap = st.ItemSpacing.y * 0.5f;
    ImVec2 p0(a.x + pad, a.y + st.FramePadding.y);
    float w = b.x - a.x - pad * 2, H = b.y - p0.y - st.FramePadding.y;
    float space = ImGui::GetFont()->GetCharAdvance(' ') * fs / ImGui::GetFont()->FontSize;
    float colT = ImGui::CalcTextSize("00:00:00").x + space * 2, colL = ImGui::CalcTextSize("warning").x + space * 2;
    bool wide = !hsk::Narrow(w);   // (the kit's rule, as the Controls table: under NARROW_EM letters the columns go)
    const char* noteText = g_host.pc ? "Older lines: see hsml.log" : "Older lines are gone";
    float noteH = fs + gap;
    int first = 0, last = -1;
    float sum = 0.f;
    bool note = false;
    if (v.follow) {
        for (int i = v.nKept - 1; i >= 0; i--) {
            float h = DrawLogLine(nullptr, LogAt(v, i), p0, w, wide, colT, colL, nullptr) + gap;
            if (sum + h > H && i < v.nKept - 1) break;
            sum += h; first = i;
        }
        last = v.nKept - 1;
        bool all = first == 0 && v.nKept == v.total;
        note = all && v.firstSeq > 1 && sum + noteH <= H;
        if (!all) p0.y = b.y - st.FramePadding.y - sum;   // (bottom aligned: the newest line at the bottom)
    } else {
        note = v.before == 0 && v.firstSeq > 1;
        if (note) sum = noteH;
        for (int i = 0; i < v.nKept; i++) {
            float h = DrawLogLine(nullptr, LogAt(v, i), p0, w, wide, colT, colL, nullptr) + gap;
            if (sum + h > H && i > 0) break;
            sum += h; last = i;
        }
        // the newest line shown with room to spare: following again (from the next frame)
        if (last == v.nKept - 1 && v.nKept < LOG_KEEP && v.before + v.nKept >= v.total) { v.follow = true; v.dirty = true; }
    }
    dl->PushClipRect(a, b, true);
    float y = p0.y;
    if (note) {
        dl->AddText(ImVec2(p0.x, y), ImGui::GetColorU32(ImGuiCol_TextDisabled), noteText);
        ProbeRect(ImVec2(p0.x, y), ImVec2(p0.x + ImGui::CalcTextSize(noteText).x, y + fs), __LINE__, PROBE_TEXT, 0, 0, 0, a.x, b.x);
        y += noteH;
    }
    v.shown = 0; v.shownFirst = v.shownLast = 0;
    for (int i = first; i <= last && i < v.nKept; i++) {
        const LogKept& k = LogAt(v, i);
        float maxX, h = DrawLogLine(dl, k, ImVec2(p0.x, y), w, wide, colT, colL, &maxX);
        ProbeRect(ImVec2(p0.x, y), ImVec2(maxX, y + h), __LINE__, PROBE_TEXT, 0, 0, 0, a.x, b.x);
        if (!v.shown) v.shownFirst = k.seq;
        v.shownLast = k.seq; v.shown++;
        y += h + gap;
    }
    dl->PopClipRect();
    if (v.shownFirst && v.shownFirst != v.ref) { v.ref = v.shownFirst; v.dirty = true; }   // (prev / next from the line now on top)
}

// The page: a head row (Log, how many lines; Copy and Open folder on PC; the gear back to the settings), the filter row,
// the lines, and under them, when scrolled up, the way back to the newest line. The pad: Down from the filter onto
// the lines, then the d-pad or the stick scrolls them (faster when held; Up past the oldest line goes back to the
// filter), A shows the newest again. The mouse: the wheel, the scroll bar, the bar under the lines
void LogPage(float s) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGuiContext& g = *GImGui;
    (void)s;
    if (!g_log && g_host.LogRead) {
        g_log = static_cast<LogView*>(ImGui::MemAlloc(sizeof(LogView)));
        if (g_log) { memset(static_cast<void*>(g_log), 0, sizeof(LogView)); g_log->follow = true; g_log->jump = -1; }
    }
    LogView* v = g_host.LogRead ? g_log : nullptr;
    if (v) {
        // the d-pad, the stick or an arrow key on the lines scrolls them (ImGui's own move is taken back); at the oldest
        // line Up moves on to the filter as usual, and Down does nothing more while the newest line shows
        if (v->area && g.NavId == v->area && g.NavMoveSubmitted && !(g.NavMoveFlags & (ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi))
            && (g.NavMoveDir == ImGuiDir_Up || g.NavMoveDir == ImGuiDir_Down)) {
            bool up = g.NavMoveDir == ImGuiDir_Up;
            double now = ImGui::GetTime();
            v->run = v->runDir == g.NavMoveDir && now - v->runT < 0.35 ? v->run + 1 : 0;
            v->runDir = g.NavMoveDir; v->runT = now;
            int step = v->run >= 12 ? 6 : v->run >= 4 ? 2 : 1;
            if (up ? v->nPrev > 0 : !v->follow) { LogScroll(*v, up ? -step : step); ImGui::NavMoveRequestCancel(); g_navEaten = true; }
        }
        LogUpdate(*v);
    }

    // the head row
    float side = ImGui::GetFrameHeight();
    float copyW = ImMax(ImGui::CalcTextSize("Copy").x, ImGui::CalcTextSize("Copied").x) + st.FramePadding.x * 2;
    float folderW = ImGui::CalcTextSize("Open folder").x + st.FramePadding.x * 2;
    bool copy = v && g_host.CopyText, folder = g_host.ShowLogFile != nullptr;
    float bw = side + (copy ? copyW + st.ItemSpacing.x : 0.f) + (folder ? folderW + st.ItemSpacing.x : 0.f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Log"); PR();
    if (v) {   // (how many lines, when it fits beside "Log" with the buttons)
        char n[32]; snprintf(n, sizeof n, "%d line%s", v->total, v->total == 1 ? "" : "s");
        if (hsk::Fits(ImGui::CalcTextSize(n).x + hsk::WideGap() + bw)) { ImGui::SameLine(); ImGui::TextDisabled("%s", n); PR(); }
    }
    hsk::SameLineRight(bw);   // (the buttons at the right end, or of the next row when the page is too narrow)
    if (copy) {
        bool just = ImGui::GetTime() - g_copiedT < 1.5;
        if (ImGui::Button(just ? "Copied###copy" : "Copy###copy", ImVec2(copyW, 0))) {
            int n = LogCopy(nullptr, 0);
            if (char* t = n > 0 ? static_cast<char*>(ImGui::MemAlloc(static_cast<size_t>(n) + 1)) : nullptr) {
                LogCopy(t, n + 1);
                if (g_host.CopyText(t)) g_copiedT = ImGui::GetTime();
                ImGui::MemFree(t);
            }
        }
        PR();
        Tip("Copies the lines the filter shows, as plain text (for a bug report).");
        ImGui::SameLine();
    }
    if (folder) {
        if (ImGui::Button("Open folder")) g_host.ShowLogFile();
        PR();
        Tip("Shows hsml.log in its folder (it has every line of this run).");
        ImGui::SameLine();
    }
    char back[48]; snprintf(back, sizeof back, "%s Settings", BrandShort());
    if (IconButton("##settings", side, GearGlyph, ImGui::GetColorU32(ImGuiCol_Text), true)) { g_view = VIEW_INFO; g_focusPage = true; g_hold = 3; }
    PR();
    Tip(back);
    ImGui::Separator();
    if (!v) {
        if (g_focusPage) g_focusPage = false;
        ImGui::TextDisabled("No log on this platform."); PR();
        return;
    }

    // the filter row
    if (ImGui::Checkbox("Warnings and errors only", &v->warnOnly)) { v->dirty = true; LogFollowNewest(*v); }
    PR();
    Tip("Leaves out the info lines.");
    {
        float least = ImGui::CalcTextSize("All mods").x;
        for (int i = 0; i < v->nNames; i++) least = ImMax(least, ImGui::CalcTextSize(v->names[i]).x);
        least = ImMin(least, ImGui::CalcTextSize("Immersive Camera").x) + ImGui::GetFrameHeight() + st.FramePadding.x * 2;
        SameLineIfFits(ImGui::CalcTextSize("Mod").x + st.ItemSpacing.x + least, hsk::WideGap());
        hsk::Label("Mod");
        SameLineIfFits(least);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##mod", v->mod[0] ? v->mod : "All mods")) {
            if (ImGui::Selectable("All mods", !v->mod[0])) { v->mod[0] = 0; v->dirty = true; LogFollowNewest(*v); }
            for (int i = 0; i < v->nNames; i++)
                if (ImGui::Selectable(v->names[i][0] ? v->names[i] : "(none)", !strcmp(v->mod, v->names[i]))) { Cp(v->mod, LOG_MOD, v->names[i]); v->dirty = true; LogFollowNewest(*v); }
            ImGui::EndCombo();
        }
        PR();
        Tip("The lines of one mod only.");
    }
    if (v->dirty) LogUpdate(*v);   // (the filter changed: the lines that pass, in this frame already)

    // the lines and the scroll bar beside them
    float barH = v->follow ? 0.f : ImGui::GetFrameHeight() + st.ItemSpacing.y;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float h = ImMax(avail.y - barH, ImGui::GetTextLineHeightWithSpacing() * 4 + st.FramePadding.y * 2);
    float sw = st.ScrollbarSize, w = ImMax(avail.x - sw, 1.f);
    ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    if (g_focusPage) { FocusNext(); g_focusPage = false; }   // (Show log: the pad goes onto the lines)
    if (ImGui::InvisibleButton("##lines", ImVec2(w, h), ImGuiButtonFlags_EnableNav) && !g_mouseLast) LogFollowNewest(*v);   // A / Enter: the newest
    v->area = ImGui::GetItemID();
    bool focused = ImGui::IsItemFocused(), hovered = ImGui::IsItemHovered();
    PR();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Border), st.FrameRounding);
    ImGui::RenderNavCursor(ImRect(a, b), v->area);
    if (v->total == 0) {
        const char* t = v->nNames ? "No lines match the filter." : "No lines yet.";
        dl->AddText(ImVec2(a.x + st.FramePadding.x, a.y + st.FramePadding.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), t);
        ProbeRect(ImVec2(a.x + st.FramePadding.x, a.y + st.FramePadding.y), ImVec2(a.x + st.FramePadding.x + ImGui::CalcTextSize(t).x, a.y + st.FramePadding.y + ImGui::GetFontSize()),
                  __LINE__, PROBE_TEXT, 0, 0, 0, a.x, b.x);
        v->shown = 0; v->shownFirst = v->shownLast = 0;
    } else LogLines(*v, a, b);
    ImGui::SameLine(0, 0);
    {   // the scroll bar (the mouse): where the view is among the lines that pass; dragged or clicked, the view goes there
        ImVec2 t0 = ImGui::GetCursorScreenPos();
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##bar", ImVec2(sw, h));
        ImGui::PopItemFlag();
        PR();
        hovered |= ImGui::IsItemHovered();
        int room = v->total - v->shown;
        if (room > 0 && v->shown > 0) {
            float th = ImMax(h * static_cast<float>(v->shown) / static_cast<float>(v->total), sw * 1.5f);
            int at = v->follow ? room : ImClamp(v->before, 0, room);
            float y = t0.y + (h - th) * static_cast<float>(at) / static_cast<float>(room);
            bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
            dl->AddRectFilled(t0, ImVec2(t0.x + sw, t0.y + h), ImGui::GetColorU32(ImGuiCol_ScrollbarBg));
            dl->AddRectFilled(ImVec2(t0.x + sw * 0.2f, y), ImVec2(t0.x + sw * 0.8f, y + th),
                              ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_ScrollbarGrabActive : hot ? ImGuiCol_ScrollbarGrabHovered : ImGuiCol_ScrollbarGrab), st.ScrollbarRounding);
            if (ImGui::IsItemActive()) {
                float f = (ImGui::GetIO().MousePos.y - t0.y - th * 0.5f) / ImMax(h - th, 1.f);
                int want = static_cast<int>(ImClamp(f, 0.f, 1.f) * static_cast<float>(room) + 0.5f);
                if (want >= room) LogFollowNewest(*v);
                else if (want != at) v->jump = want;
            }
        }
    }
    if (hovered && ImGui::GetIO().MouseWheel != 0.f) LogScroll(*v, -static_cast<int>(ImGui::GetIO().MouseWheel * 3.f));
    // scrolled up: the way back to the newest line (the mouse; the pad and the keys: A or Enter on the lines)
    v->bar = !v->follow;
    if (v->bar) {
        int newer = ImMax(v->total - v->before - v->shown, 0);
        char t[80];
        snprintf(t, sizeof t, "%sShow the newest lines (%d more)###newest", focused && !g_mouseLast ? "A: " : "", newer);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::Button(t, ImVec2(-FLT_MIN, 0))) LogFollowNewest(*v);
        ImGui::PopItemFlag();
        PR();
    }
}

int NextEntry(int from, int step) {   // R / L walk every entry: HSML's, then each mod
    int n = g_nmods + 1;
    return (from + 1 + step + n) % n - 1;
}

}  // namespace

void Init(const Host& host, const char* release, const char* port) {
    g_host = host;
    Cp(g_release, sizeof g_release, release);
    Cp(g_port, sizeof g_port, port);
}

void SettingsParse(const char* text) {
    int oldPad = -1; bool newPad = false, detail = false;
    while (text && *text) {
        char k[32]; int v;
        if (sscanf(text, " %31[a-z_] = %d", k, &v) == 2) {
            if (!strcmp(k, "menu_size")) g_set.menuSize = v < 75 ? 75 : v > 300 ? 300 : v;
            else if (!strcmp(k, "open_key")) g_set.openKey = v < 0 || v > 255 ? 0 : v;
            else if (!strcmp(k, "open_buttons")) {   // at most two buttons
                int m = v & 0xffff, n = 0;
                for (int b = 0; b < 16; b++) if ((m >> b) & 1) { if (++n > 2) m &= ~(1 << b); }
                g_set.openButtons = m; newPad = true;
            }
            else if (!strcmp(k, "open_trigger")) g_set.openTrigger = v == TRIG_TAP || v == TRIG_HOLD ? v : TRIG_DOUBLE;
            else if (!strcmp(k, "open_time")) g_set.openTime = v < 200 ? 200 : v > 2000 ? 2000 : v;
            else if (!strcmp(k, "open_pad")) oldPad = v;
            else if (!strcmp(k, "rail_in")) g_set.railIn = v != 0;
            else if (!strcmp(k, "log_detail")) { g_set.padLog = v != 0; detail = true; }
            else if (!strcmp(k, "pad_log")) { if (!detail) g_set.padLog = v != 0; }   // (before 2.1: verbose)
            else if (!strcmp(k, "start_notice")) g_set.startNotice = v != 0;
            else if (!strcmp(k, "text_sharp")) g_set.textSharp = v != 0;
            else if (!strcmp(k, "pass_input")) g_set.passInput = v != 0;
            else if (!strcmp(k, "remember")) g_set.remember = v != 0;
            else if (!strcmp(k, "win_w")) { g_set.winW = v < 0 ? 0 : v > 8000 ? 8000 : v; g_winApply = true; }
            else if (!strcmp(k, "win_h")) { g_set.winH = v < 0 ? 0 : v > 8000 ? 8000 : v; g_winApply = true; }
            else if (!strcmp(k, "rail_w")) { g_set.railW = v <= 0 ? 0 : v < RAIL_MIN ? RAIL_MIN : v > 2000 ? 2000 : v; g_winApply = true; }
        }
        text = strchr(text, '\n');
        if (text) text++;
    }
    // a settings file from before (open_pad): what it meant, as buttons and a trigger
    if (oldPad >= 0 && !newPad) {
        g_set.openTime = 800;
        switch (oldPad) {
            case 0: g_set.openButtons = 0; break;
            case 3: g_set.openButtons = 1 << 4; g_set.openTrigger = TRIG_DOUBLE; break;
            case 4: g_set.openButtons = (1 << 4) | (1 << 5); g_set.openTrigger = TRIG_TAP; break;
            default: g_set.openButtons = 1 << 5; g_set.openTrigger = TRIG_DOUBLE; break;   // 2 R3 twice; 1, 5, 6 (Plus / Minus gestures)
        }
    }
}
int SettingsWrite(char* out, int cap) {
    int n = 0;
    auto put = [&](const char* fmt, auto... a) { int k = snprintf(out + (n < cap ? n : cap), n < cap ? static_cast<size_t>(cap - n) : 0, fmt, a...); if (k > 0) n += k; };
    put("# %s settings (written by the menu's own page)\n"
        "menu_size = %d\n"
        "# open_key: Windows virtual key code, 0 = none (45 = Insert, 36 = Home / Pos1)\n"
        "open_key = %d\n"
        "# open_buttons: the pad's buttons that open the menu, a sum of 1 A, 2 B, 4 X, 8 Y, 16 L3, 32 R3, 64 L, 128 R,\n"
        "# 256 ZL, 512 ZR, 1024 Plus, 2048 Minus, 4096 Left, 8192 Up, 16384 Right, 32768 Down (two at most); 0 = none\n"
        "open_buttons = %d\n"
        "# open_trigger: 0 tap, 1 double tap, 2 hold; open_time: ms, a double tap's most time between the presses or a hold's time\n"
        "open_trigger = %d\n"
        "open_time = %d\n"
        "rail_in = %d\n"
        "# log_detail: 0 normal, 1 verbose (also a line for every change of the pad's buttons)\n"
        "log_detail = %d\n", g_host.brand ? g_host.brand : "HSML menu", g_set.menuSize, g_set.openKey, g_set.openButtons, g_set.openTrigger, g_set.openTime,
        g_set.railIn, g_set.padLog);
    if (g_host.pc)
        put("# start_notice: 1 = when a mod did not load, a line on the game's picture for 6 s at start\n"
            "start_notice = %d\n"
            "# text_sharp: 1 = the text from Windows' Segoe UI at the menu's own size; 0 = the built-in font, scaled\n"
            "text_sharp = %d\n", g_set.startNotice, g_set.textSharp);
    put("# pass_input: 1 = the game keeps the controller while the menu is open (the mouse works the menu, and a click on it\n"
        "# doesn't reach the game); 0 = the controller works the menu and the game gets none of its buttons. PC: the\n"
        "# keyboard plays the game either way\n"
        "pass_input = %d\n"
        "# remember: 1 = the menu opens where it was left; 0 = at its own settings page\n"
        "remember = %d\n"
        "# win_w / win_h: the window as dragged with the mouse, at Menu size 100 %%: the page's width (without the side list)\n"
        "# and the window's height. 0 = the default (768 x 534)\n"
        "win_w = %d\n"
        "win_h = %d\n"
        "# rail_w: the side list's width as dragged, at Menu size 100 %%; 0 = the default (210)\n"
        "rail_w = %d\n", g_set.passInput, g_set.remember, g_set.winW, g_set.winH, g_set.railW);
    return n;
}

void ModSeen(const char* folder, const char* dir, const char* meta, int state, const char* reason) {
    Mod* m = ByFolder(folder);
    if (!m) m = Add(folder);
    if (!m) return;
    if (dir) Cp(m->dir, sizeof m->dir, dir);
    if (meta) Meta(*m, meta);
    // its HsmlInit returned 0: the core has taken its hooks out, so its page goes too (HSML 2.1)
    if (state == MOD_FAILED && m->state == MOD_LOADING) { m->hasPage = false; m->page = {}; }
    // a folder with two DLLs reports twice: running wins over the other's failure
    if (!(m->state == MOD_RUNNING && state == MOD_FAILED)) { m->state = state; Cp(m->why, sizeof m->why, state == MOD_FAILED ? reason : nullptr); }
}

int Register(const char* folder, const char* mod, const HsmlMenuPage* page) {
    // (a page of the first version 3 builds ends before Overlay: it has none of the optional parts)
    if (!mod || !page || page->size < offsetof(HsmlMenuPage, Overlay) || !page->Draw) return 0;
    Mod* m = folder ? ByFolder(folder) : nullptr;
    if (!m) { int i = ByName(mod); m = i >= 0 ? &g_mods[i] : Add(mod); if (m && i < 0) m->state = MOD_RUNNING; }
    if (!m) return 0;
    Cp(m->regName, sizeof m->regName, mod);
    const uint32_t sizes[8] = {sizeof(ImGuiIO), sizeof(ImGuiStyle), sizeof(ImVec2), sizeof(ImVec4), sizeof(ImDrawVert),
                               sizeof(ImDrawIdx), sizeof(ImGuiContext), sizeof(ImGuiWindow)};
    bool same = page->imguiVersion && !strcmp(page->imguiVersion, IMGUI_VERSION);
    for (int i = 0; i < 8; i++) same &= page->imguiSizes[i] == sizes[i];
    if (!same) {
        m->badPage = true; m->hasPage = false;
        Logf("menu: %s: page not used: built for another Dear ImGui layout or version (%s, this menu has " IMGUI_VERSION "); rebuild the mod against this HSML", mod, page->imguiVersion ? page->imguiVersion : "?");
        return 0;
    }
    m->page = {};
    memcpy(&m->page, page, page->size < sizeof(HsmlMenuPage) ? page->size : sizeof(HsmlMenuPage));
    m->hasPage = true; m->badPage = false;
    char parts[96]; snprintf(parts, sizeof parts, "%s%s%s", m->page.Save ? " (with Save)" : "", m->page.Overlay ? " (draws on the game's picture)" : "", m->page.Input ? " (gets keys)" : "");
    Logf("menu: %s: page registered%s", mod, parts);
    return 1;
}

void OpenPage(const char* mod) { int i = mod ? ByName(mod) : -1; g_wantSel = i == -2 ? -1 : i; }
bool ShowsPage(const char* mod) { int i = mod ? ByName(mod) : -2; return i >= 0 && g_wantSel == -2 && g_sel == i && g_view == 1; }
void Select(int index, int view) { g_sel = index < -1 || index >= g_nmods ? -1 : index; g_view = view; g_focusPage = true; g_hold = 3; }
int ModCount() { return g_nmods; }
int Shown(int* index) { if (index) *index = g_sel; return g_sel; }
int ShownView() { return g_view; }
bool ShownHasPage() { return g_sel >= 0 && g_mods[g_sel].hasPage; }
bool FocusInList() { return g_inList; }
bool FocusOnInfoIcon() { return g_onIcon; }
bool LinkAt(int which, float* x, float* y) {
    if (which < 0 || which >= g_linksShown) return false;
    *x = g_linkAt[which].x; *y = g_linkAt[which].y;
    return true;
}
bool ReasonShown(float* y0, float* y1) { if (g_reasonShown) { *y0 = g_reasonAt.x; *y1 = g_reasonAt.y; } return g_reasonShown; }
bool OpenLink(const char* url) {
    if (!url || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) { Logf("menu: link not opened (only http:// and https://): %s", url ? url : ""); return false; }
    return g_host.OpenUrl && g_host.OpenUrl(url);
}
bool FocusOnToggle() { return g_onToggle; }
bool Splitter(float* x, float* y) {
    if (!g_splitShown) return false;
    *x = g_splitAt.x; *y = g_splitAt.y;
    return true;
}
int ShownImage(int* count) {
    if (g_sel < 0) { if (count) *count = 0; return 0; }
    if (count) *count = g_mods[g_sel].images;
    return g_mods[g_sel].imgAt;
}
bool EnabledBox(float* x, float* y) {
    if (!g_enabledShown) return false;
    *x = g_enabledAt.x; *y = g_enabledAt.y;
    return true;
}
bool ImageArrow(int which, float* x, float* y) {
    if (!g_arrowShown) return false;
    *x = g_arrow[which ? 1 : 0].x; *y = g_arrow[which ? 1 : 0].y;
    return true;
}

bool OverlayWanted() {
    for (int i = 0; i < g_nmods; i++) {
        const HsmlMenuPage& p = g_mods[i].page;
        if (g_mods[i].hasPage && p.Overlay && (!p.OverlayWanted || p.OverlayWanted(p.user))) return true;
    }
    return false;
}
void Overlays() {
    HsmlMenuFrame fr;
    FillFrame(fr, MenuScale());
    for (int i = 0; i < g_nmods; i++) {
        const HsmlMenuPage& p = g_mods[i].page;
        if (!g_mods[i].hasPage || !p.Overlay || (p.OverlayWanted && !p.OverlayWanted(p.user))) continue;
        ImGuiErrorRecoveryState rec;
        ImGui::ErrorRecoveryStoreState(&rec);
        p.Overlay(p.user, &fr);
        ImGui::ErrorRecoveryTryToRecoverState(&rec);
    }
}
// a key or a pad press goes to the first mod that says it used it; the wheel and the lost focus to every mod
int Input(int kind, int a, int b) {
    bool key = kind == HSML_IN_KEY_DOWN || kind == HSML_IN_KEY_UP || kind == HSML_IN_PAD;
    for (int i = 0; i < g_nmods; i++) {
        const HsmlMenuPage& p = g_mods[i].page;
        if (g_mods[i].hasPage && p.Input && p.Input(p.user, kind, a, b) && key) return 1;
    }
    return 0;
}
// (user 2026-11-26) the window's own title bar: its arrow folds the menu to that bar (PC, Linux; a panel has no arrow),
// its X closes the menu. Folded: the game has the controller (FeedPad gives the menu nothing; the hosts ask Folded), the
// mouse unfolds it, and every opening shows it unfolded. TakeClose: true once after the X, the host then closes
bool g_folded, g_unfold, g_wantClose;
bool Folded() { return g_folded; }
bool TakeClose() { bool w = g_wantClose; g_wantClose = false; return w; }
void Opened() {
    g_unfold = true; g_folded = false;
    g_noticeDone = true;   // (the start notice has done its job)
    g_resetAsk = 0;
    if (!g_set.remember) { g_sel = -1; g_view = 0; }   // (a mod's shortcut still opens at its page: OpenPage comes after)
    g_focusRail = true; g_focusPage = false; g_hold = 3;
}
void ScreenScale(float k) { g_screenK = k > 0.f ? k : 1.f; }
void FontScale(float k) { g_fontK = k > 0.f ? k : 1.f; }

int FailedCount() { int n = 0; for (int i = 0; i < g_nmods; i++) n += g_mods[i].state == MOD_FAILED; return n; }
bool NoticeWanted() { return g_host.pc && g_set.startNotice && !g_noticeDone && FailedCount() > 0; }
void NoticeRestart() { g_noticeT = 0; g_noticeDone = false; }
// one line at the top of the game's picture, in the middle: the cross, "1 mod did not load: open the menu, Log" on the
// menu's dark ground, sized with Menu size; wrapped when the picture is narrower. No window, so it takes no input
void Notice() {
    if (!NoticeWanted()) return;
    ImGuiIO& io = ImGui::GetIO();
    g_noticeT += static_cast<double>(io.DeltaTime);
    if (g_noticeT >= 6.0) { g_noticeDone = true; return; }
    int n = FailedCount();
    char t[96];
    snprintf(t, sizeof t, n == 1 ? "1 mod did not load: open the menu, Log" : "%d mods did not load: open the menu, Log", n);
    // (its own measures, in pixels x Menu size: it sits on the game's picture, outside the menu's window, where the
    // kit's rows and flow rules don't apply; the text wraps with the kit's Spans)
    float s = MenuScale(), lh = ImGui::GetFontSize(), r = hsk::MarkR(), pad = 8.f * s;
    float lead = r * 2 + ImGui::GetStyle().ItemSpacing.x;
    Span sp = {t, IM_COL32_WHITE, 0.f};
    float most = ImMax(io.DisplaySize.x - 2.f * (16.f * s + pad) - lead, lh * 4), w = ImMin(ImGui::CalcTextSize(t).x, most), maxX;
    float h = Spans(nullptr, ImVec2(0, 0), w, 0.f, &sp, 1, &maxX);
    w = maxX;
    ImVec2 a(ImFloor((io.DisplaySize.x - w - lead - pad * 2) * 0.5f), ImFloor(24.f * s)), b(a.x + w + lead + pad * 2, a.y + h + pad * 2);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(a, b, IM_COL32(15, 15, 18, 235));
    dl->AddRect(a, b, COL_BAD, 0.f, 0, ImMax(1.f, s));
    StatusMark(dl, ImVec2(a.x + pad + r, a.y + pad + lh * 0.5f), r, COL_BAD, MARK_CROSS);
    Spans(dl, ImVec2(a.x + pad + lead, a.y + pad), w + 1.f, 0.f, &sp, 1);
    ProbeRect(a, b, __LINE__, PROBE_NOTICE, 0, 0, 0, 0.f, io.DisplaySize.x);
}

bool LogFollows() { return !g_log || g_log->follow; }
int LogShown(uint64_t* first, uint64_t* last, bool* newerBar) {
    if (!g_log) { if (first) *first = 0; if (last) *last = 0; if (newerBar) *newerBar = false; return 0; }
    if (first) *first = g_log->shownFirst;
    if (last) *last = g_log->shownLast;
    if (newerBar) *newerBar = g_log->bar;
    return g_log->shown;
}
void LogFilter(bool warnOnly, const char* mod) {
    if (!g_log) return;
    g_log->warnOnly = warnOnly; Cp(g_log->mod, LOG_MOD, mod); g_log->dirty = true; g_log->follow = true;
}
// every line the filter shows, whole, as hsml.log has it ("hh:mm:ss.mmm level   [mod] text"); out null: the length only
namespace {
struct CopyCtx { char* out; int cap, n; const LogView* v; };
void CopyLine(void* user, const LogLine* l) {
    CopyCtx& c = *static_cast<CopyCtx*>(user);
    const char* mod = l->mod ? l->mod : "";
    if (!LogPasses(*c.v, l->level, mod)) return;
    int lv = l->level < 0 ? 0 : l->level > 2 ? 2 : l->level;
    int k = snprintf(c.out ? c.out + (c.n < c.cap ? c.n : c.cap) : nullptr, c.out && c.n < c.cap ? static_cast<size_t>(c.cap - c.n) : 0,
                     "%02u:%02u:%02u.%03u %-7s [%s] %s\n", l->ms / 3600000u % 24u, l->ms / 60000u % 60u, l->ms / 1000u % 60u, l->ms % 1000u,
                     LEVEL_WORD[lv], mod, l->text ? l->text : "");
    if (k > 0) c.n += k;
}
}  // namespace
int LogCopy(char* out, int cap) {
    if (!g_log || !g_host.LogRead) { if (out && cap > 0) out[0] = 0; return 0; }
    CopyCtx c = {out, cap, 0, g_log};
    g_host.LogRead(0, CopyLine, &c);
    if (out && cap > 0) out[c.n < cap ? c.n : cap - 1] = 0;
    return out && c.n >= cap ? cap - 1 : c.n;
}
void SetProbe(ProbeItem* items, int cap, int* count) { g_probe = items; g_probeCap = cap; g_probeN = count; KitHookOn(); }
void FocusProbed(unsigned id) { g_focusReq = id; KitHookOn(); }
bool FolderLink(float* x, float* y) { if (g_folderShown) { *x = g_folderAt.x; *y = g_folderAt.y; } return g_folderShown; }

// as Immersive First Person's menu: the dark style, sizes times scale; painted = opaque, no textured lines (CPU painter)
void Style(float scale, bool painted) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark();
    st.ScaleAllSizes(scale);
    ImGui::GetIO().FontGlobalScale = scale / g_fontK;   // (Sharp text: 1, the font is built at the menu's size)
    if (painted) {
        st.Colors[ImGuiCol_WindowBg].w = 1.f;
        st.Colors[ImGuiCol_PopupBg].w = 1.f;
        st.AntiAliasedLinesUseTex = false;
        st.WindowRounding = 0;
    }
}

// Switch layout: A (bit 0) activates, B (bit 1) cancels. Y (bit 3) is not handed on: ImGui's FaceLeft is its
// NavGamepadMenu, a tap moves the focus into the title bar (fold arrow, X) and a hold shows its window switcher, a plain
// list of the window titles in the middle of the screen (user 2026-11-26, while a slider was held); the menu uses no Y
void FeedPad(unsigned long long b, float lx, float ly) {
    static unsigned long long last;
    if (g_folded) { b = 0; lx = ly = 0; }   // (folded: the pad is the game's)
    static const struct { int bit; ImGuiKey k; } map[] = {
        {0, ImGuiKey_GamepadFaceDown}, {1, ImGuiKey_GamepadFaceRight}, {2, ImGuiKey_GamepadFaceUp},
        {6, ImGuiKey_GamepadL1}, {7, ImGuiKey_GamepadR1}, {8, ImGuiKey_GamepadL2}, {9, ImGuiKey_GamepadR2},
        {10, ImGuiKey_GamepadStart}, {11, ImGuiKey_GamepadBack},
        {12, ImGuiKey_GamepadDpadLeft}, {13, ImGuiKey_GamepadDpadUp}, {14, ImGuiKey_GamepadDpadRight}, {15, ImGuiKey_GamepadDpadDown}};
    ImGuiIO& io = ImGui::GetIO();
    if (g_padCap) { b = 0; lx = ly = 0; }   // (recording the open buttons: the pad works nothing in the menu)
    for (auto& m : map) {
        bool now = (b >> m.bit) & 1;
        if (now != (((last >> m.bit) & 1) != 0)) io.AddKeyEvent(m.k, now);
    }
    last = b;
    auto ax = [&](ImGuiKey neg, ImGuiKey pos, float v) {
        const float dz = 0.25f;
        io.AddKeyAnalogEvent(neg, v < -dz, v < -dz ? (-v - dz) / (1 - dz) : 0);
        io.AddKeyAnalogEvent(pos, v > dz, v > dz ? (v - dz) / (1 - dz) : 0);
    };
    ax(ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, lx);
    ax(ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickUp, ly);
}

const char* PadButtonName(int bit) {
    static const char* const n[16] = {"A", "B", "X", "Y", "L3", "R3", "L", "R", "ZL", "ZR", "Plus", "Minus", "D-pad Left", "D-pad Up", "D-pad Right", "D-pad Down"};
    return bit >= 0 && bit < 16 ? n[bit] : "?";
}
void OpenGestureText(char* out, int cap) {
    char bt[64];
    snprintf(out, cap, "%s, %s, %.2f s", ButtonsText(g_set.openButtons, bt, sizeof bt), TRIG_NAMES[g_set.openTrigger], static_cast<double>(g_set.openTime) / 1000.0);
}
void StartPadCapture() { g_capResult = -1; g_padCap = 1; }
bool PadCapturing() { return g_padCap != 0; }

// The open gesture, on every read of the pads (b: the buttons held on all pads). One button: its press is the event;
// two: the second going down while the first is held, or within CHORD_ROOM of it (a port may hand a button on as a
// pulse of a single read: Triforce does so with Plus and Minus, pad log 2026-11-21). Tap: the event opens; double tap:
// a second event within openTime; hold: all of them held for openTime, once per hold.
// While the open buttons are recorded: first until nothing is held, then every button pressed (the first two) until
// nothing has been held for 0.4 s, so the second of two may come a moment later
bool PadGesture(unsigned long long b, double now) {
    static unsigned long long last; static double went[16], lastEvent = -10, holdStart = -1, freeSince = -1; static bool init, holdDone;
    static int capMask;
    if (!init) { for (double& t : went) t = -10; init = true; }
    unsigned long long down = b & ~last;
    last = b;
    for (int i = 0; i < 16; i++) if ((down >> i) & 1) went[i] = now;
    unsigned long long held = b & 0xffff;
    if (g_padCap == 1) { if (!held) { g_padCap = 2; capMask = 0; freeSince = -1; } return false; }
    if (g_padCap == 2) {
        for (int i = 0; i < 16; i++) {
            if (!((down >> i) & 1) || ((capMask >> i) & 1)) continue;
            int n = 0; for (int k = 0; k < 16; k++) n += (capMask >> k) & 1;
            if (n < 2) capMask |= 1 << i;
        }
        if (held) freeSince = -1;
        else if (capMask) {
            if (freeSince < 0) freeSince = now;
            else if (now - freeSince >= 0.4) { g_capResult = capMask; g_padCap = 0; }
        }
        return false;
    }
    int mask = g_set.openButtons & 0xffff, k1 = -1, k2 = -1;
    for (int i = 0; i < 16; i++) if ((mask >> i) & 1) { if (k1 < 0) k1 = i; else if (k2 < 0) k2 = i; }
    if (k1 < 0) return false;
    if (g_set.openTrigger == TRIG_HOLD) {
        if ((held & static_cast<unsigned long long>(mask)) != static_cast<unsigned long long>(mask)) { holdStart = -1; holdDone = false; return false; }
        if (holdStart < 0) holdStart = now;
        if (!holdDone && now - holdStart >= static_cast<double>(g_set.openTime) / 1000.0) { holdDone = true; return true; }
        return false;
    }
    bool event;
    if (k2 < 0) event = (down >> k1) & 1;
    else {
        auto on = [&](int k) { return ((b >> k) & 1) || now - went[k] < CHORD_ROOM; };
        event = (((down >> k1) & 1) || ((down >> k2) & 1)) && on(k1) && on(k2);
        if (event) went[k1] = went[k2] = -10;   // (used: the next event needs both again)
    }
    if (!event) return false;
    if (g_set.openTrigger == TRIG_TAP) return true;
    if (now - lastEvent <= static_cast<double>(g_set.openTime) / 1000.0) { lastEvent = -10; return true; }
    lastEvent = now;
    return false;
}

void Build() {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& st = ImGui::GetStyle();
    float s = MenuScale();
    // no Ctrl + Tab window switcher either (see FeedPad; Ctrl reaches ImGui for Ctrl + click on a slider)
    g.ConfigNavWindowingKeyNext = g.ConfigNavWindowingKeyPrev = ImGuiKey_None;
    // which device spoke last: any mouse button or the wheel, or any pad button / stick / navigation key
    if (ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2) || io.MouseWheel != 0.f) g_mouseLast = true;
    else {
        bool nav = false;
        for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadRStickDown; k++) nav |= ImGui::IsKeyDown(static_cast<ImGuiKey>(k));
        for (ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_Space, ImGuiKey_Tab,
                           ImGuiKey_Escape, ImGuiKey_F2, ImGuiKey_PageUp, ImGuiKey_PageDown}) nav |= ImGui::IsKeyDown(k);
        if (nav) g_mouseLast = false;
    }
    if (g_hold > 0) g_hold--;
    g_arrowShown = false; g_enabledShown = false; g_splitShown = false; g_linksShown = 0; g_reasonShown = false; g_folderShown = false;
    // (a frame in which ImGui holds no focused item, as during its clamp for a gamepad move, says nothing about where the focus is)
    static bool hadNav = true;
    if (hadNav) { g_wasInList = g_inList; g_focEntryWas = g_focEntry; g_wasOnIcon = g_onIcon; g_wasOnToggle = g_onToggle; }
    g_inList = false; g_focEntry = -2; g_onIcon = false; g_onToggle = false;
    if (int w = g_wantSel; w != -2) { g_wantSel = -2; g_sel = w; g_view = DefView(w); g_focusPage = true; g_focusRail = false; g_hold = 3; }
    if (g_focusRailNext) { g_focusRailNext = false; g_focusRail = true; }
    if (g_sel >= g_nmods) g_sel = -1;

    // shortcuts, unless a field or a popup has the input
    bool capturing = g_host.Capturing && g_host.Capturing();
    ImGui::SetKeyOwner(ImGuiKey_PageDown, ImHashStr("hsml-menu-keys"));
    ImGui::SetKeyOwner(ImGuiKey_PageUp, ImHashStr("hsml-menu-keys"));
    if (!capturing && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) || ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
            ToggleRail();
            if (g_wasInList) { g_focusRail = true; g_hold = 3; }   // the focus stays on the shown entry, now in the other layout
        }
        // (Page Down / Up: R / L on the keyboard. The menu owns these keys: ImGui's own paging would move the focus too)
        const ImGuiID keys = ImHashStr("hsml-menu-keys");
        int step = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)
                 + ImGui::IsKeyPressed(ImGuiKey_PageDown, ImGuiInputFlags_None, keys) - ImGui::IsKeyPressed(ImGuiKey_PageUp, ImGuiInputFlags_None, keys);
        if (step) {   // the next / previous entry shows (its settings, or its info); the focus stays on its side: in the
                      // list on the entry, in the page on the first row
            g_sel = NextEntry(g_sel, step);
            g_view = DefView(g_sel);
            g_focusPage = !g_wasInList && !g_wasOnToggle;
            g_focusRail = !g_focusPage;
            g_hold = 3;
        }
        // B / Esc: from the page back onto the shown entry in the list (what shows stays)
        if (!g_wasInList && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))) { g_focusRail = true; g_hold = 3; }
    }

    // The d-pad moves freely, from wherever the focus is: ImGui's own move. It only links items that overlap in height
    // (or, in the top strip, in width), so from many entries nothing lies "to the right", and from many rows nothing
    // "to the left". Where a move towards the other side found nothing:
    //   - Right from the list: the page's item nearest in height (below first, then above), as if the page were level
    //   - Left from the page: the entry that is shown (any other entry would show another mod)
    //   - the top strip: Down onto the page's first row, Up onto the shown name
    //   - Up in a mod's settings page (side list): its head's buttons (Save, Info) at the right end, which lie in no
    //     row's way up from a first row at the left (a tab strip) (5b)
    static int seek;            // the search for the nearest item: 1 below, 2 above (asked this frame), 0 none
    static float seekY;         // ... from this height
    static ImGuiID seekFrom;
    {
        static ImGuiID fromId, lastNav; static int dir, wait; static bool fromList, up;
        bool rail = !g_set.railIn;
        if (seek) {   // the search asked in the frame before found something, or it goes on above
            if (g.NavId != seekFrom && g.NavId) seek = 0;
            else if (seek == 1) seek = 2;
            else { seek = 0; g_focusPage = true; g_hold = 3; }   // (nothing either way: the first row)
        }
        auto press = [](ImGuiKey a, ImGuiKey b, ImGuiKey c) { return ImGui::IsKeyPressed(a, false) || ImGui::IsKeyPressed(b, false) || ImGui::IsKeyPressed(c, false); };
        // (ImGui lets go of the focused item, NavId 0, when a gamepad move starts from an item that is not wholly
        // inside its window: lastNav is the item focused before that, and a move that then found nothing must not
        // end with no focus at all)
        if (g_navEaten) { wait = 0; g_navEaten = false; }   // (the page used that press itself: the Log page scrolled)
        // (Up from a mod's page: ImGui's own move found nothing, or an entry of the list up and to the left)
        bool headUp = wait == 1 && up && !fromList && g_headWin && g_headId[0] && fromId != g_headId[0] && fromId != g_headId[1]
                    && (g.NavId == fromId || g.NavId == 0 || (g_railWin && g.NavWindow == g_railWin));
        if (headUp && fromId && !g.ActiveId) { wait = 0; ImGui::SetFocusID(g_headId[0], g_headWin); ImGui::SetNavCursorVisible(true); }
        if (wait > 0 && --wait == 0 && fromId && (g.NavId == fromId || g.NavId == 0) && !g.ActiveId) {
            if (dir > 0 && fromList) {
                ImGuiWindow* nw = g.NavWindow;
                if (rail && nw && !nw->NavRectRel[0].IsInverted() && g_pageRect.GetWidth() > 0) {
                    ImRect r = ImGui::WindowRectRelToAbs(nw, nw->NavRectRel[0]);
                    seekY = (r.Min.y + r.Max.y) * 0.5f; seekFrom = g.NavId ? g.NavId : fromId; seek = 1; g_wayIn = 5;
                    if (!g.NavId) g.NavId = fromId;
                } else { g_focusPage = true; g_hold = 3; }
            }
            else if (dir < 0 && !fromList) { g_focusRail = true; g_hold = 3; }
            else if (g.NavId == 0) { if (fromList) { g_focusRail = true; g_hold = 3; } else g.NavId = fromId; }
        }
        bool toPage = rail ? press(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow) : press(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow);
        bool toList = rail ? press(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow) : press(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow);
        bool along = rail ? press(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow) || press(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow)
                          : press(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow) || press(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow);
        if (g.NavId) lastNav = g.NavId;
        if ((toPage || toList || along) && !capturing && !g.ActiveId && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            dir = toPage ? 1 : toList ? -1 : 0; fromId = lastNav; fromList = g_wasInList; wait = 1; seek = 0;
            up = rail && press(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow);
        }
    }

    float railW = 0.f;
    if (!g_set.railIn) railW = static_cast<float>(g_set.railW > 0 ? g_set.railW : RAIL_DEFAULT) * s;
    // The window can be dragged to any size (its corners and edges): the page, the info and the mods' own pages lay
    // themselves out for the width they get. The size is kept as the page's width and the window's height at Menu size
    // 100 %, so it scales with Menu size and toggling the side list keeps the page as wide as it was
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;
    if (g_host.panel) wf |= ImGuiWindowFlags_NoCollapse;
    float chrome = st.WindowPadding.x * 2 + (g_set.railIn ? 0.f : st.ItemSpacing.x);
    static float setS; static int setRail = -1; static ImVec2 setSize;
    if (g_host.panel) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        wf |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;   // (the title bar as on PC; the host moves and sizes the panel)
    } else {
        ImVec2 least(railW + 300.f * s + chrome, 240.f * s);
        if (least.x > io.DisplaySize.x) least.x = io.DisplaySize.x;
        if (least.y > io.DisplaySize.y) least.y = io.DisplaySize.y;
        ImGui::SetNextWindowSizeConstraints(least, io.DisplaySize);
        if (g_winApply || s != setS || g_set.railIn != setRail) {   // from the settings: at the start, on another Menu size, on the list toggled
            ImVec2 size(railW + static_cast<float>(g_set.winW > 0 ? g_set.winW : 768) * s + chrome, static_cast<float>(g_set.winH > 0 ? g_set.winH : 534) * s);
            if (size.x > io.DisplaySize.x) size.x = io.DisplaySize.x;
            if (size.y > io.DisplaySize.y) size.y = io.DisplaySize.y;
            if (size.x < least.x) size.x = least.x;
            if (size.y < least.y) size.y = least.y;
            ImGui::SetNextWindowSize(size);
            setSize = size; setS = s; setRail = g_set.railIn; g_winApply = false;
        }
        ImGui::SetNextWindowPos(ImVec2(40.f * s, 40.f * s), ImGuiCond_FirstUseEver);
    }
    char title[96];
    snprintf(title, sizeof title, "%s v%s###hsml", g_host.brand ? Brand() : "HSML Mod Menu", g_release);
    bool stays = true;
    if (g_unfold) { ImGui::SetNextWindowCollapsed(false); g_unfold = false; }
    bool shown = ImGui::Begin(title, &stays, wf);
    if (!stays) g_wantClose = true;
    g_folded = !g_host.panel && ImGui::IsWindowCollapsed();
    if (!shown) { ImGui::End(); return; }
    if (!g_set.railIn) {   // the side list takes at most half of the window
        float most = ImMax((ImGui::GetWindowWidth() - chrome) * 0.5f, static_cast<float>(RAIL_MIN) * s);
        railW = ImClamp(railW, static_cast<float>(RAIL_MIN) * s, most);
    }
    if (!g_host.panel && !ImGui::IsMouseDown(0)) {   // dragged to another size and let go: kept
        ImVec2 now = ImGui::GetWindowSize();
        if (ImFabs(now.x - setSize.x) >= 1.f || ImFabs(now.y - setSize.y) >= 1.f) {
            setSize = now;
            g_set.winW = static_cast<int>((now.x - railW - chrome) / s + 0.5f);
            g_set.winH = static_cast<int>(now.y / s + 0.5f);
            if (g_set.winW < 1) g_set.winW = 1;
            if (g_host.Save) g_host.Save();
        }
    }

    // (while the search for the nearest item runs, only the page's items take part)
    bool onlyPage = seek != 0;
    if (seek) {
        ImGuiDir d = seek == 1 ? ImGuiDir_Down : ImGuiDir_Up;
        ImGui::NavMoveRequestSubmit(d, d, ImGuiNavMoveFlags_None, ImGuiScrollFlags_KeepVisibleEdgeY);
        g.NavScoringRect = ImRect(g_pageRect.Min.x, seekY, g_pageRect.Min.x + 1.f, seekY);   // (from the page's left edge: of two items as near, the left one)
        g.NavScoringNoClipRect = g.NavScoringRect;
    }
    if (onlyPage) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (ImGui::SmallButton(g_set.railIn ? ">>###rail" : "<<###rail")) ToggleRail();   // (one id for both: the focus stays on it)
    g_onToggle = ImGui::IsItemFocused();
    Tip(g_set.railIn ? (g_host.pc ? "Show the side panel (Minus or F2)" : "Show the side panel (Minus)")
                     : (g_host.pc ? "Hide the side panel (Minus or F2)" : "Hide the side panel (Minus)"));
    ImGui::SameLine();
    if (g_set.railIn) Strip();
    else {   // (the menu's name and version are in the title)
        // the menu's keys (the Controls section's texts), at the right end when they fit there; else left out (the
        // Controls section has them)
        char hint[160];
        snprintf(hint, sizeof hint, "%s    %s    %s", KeyHint(0), KeyHint(1), KeyHint(2));
        float hw = ImGui::CalcTextSize(hint).x;
        if (hsk::Fits(hw, hsk::WideGap())) {
            hsk::SameLineRight(hw);
            ImGui::TextDisabled("%s", hint);
        }
    }
    ImGui::Separator();

    if (!g_set.railIn) {
        ImGui::BeginChild("rail", ImVec2(railW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
        g_railWin = ImGui::GetCurrentWindow();
        Rail();
        ImGui::EndChild();
        // the edge between the list and the page: dragged with the mouse (or a finger), it sets the list's width; the
        // window keeps its size
        ImGui::SameLine(0, 0);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float sw = st.ItemSpacing.x, sh = ImGui::GetContentRegionAvail().y;
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##split", ImVec2(sw, ImMax(sh, 1.f)));
        ImGui::PopItemFlag();
        static float dragW;
        if (ImGui::IsItemActivated()) dragW = railW / s;
        if (ImGui::IsItemActive() && io.MouseDelta.x != 0.f) {
            dragW += io.MouseDelta.x / s;
            float most = ImMax((ImGui::GetWindowWidth() - chrome) * 0.5f / s, static_cast<float>(RAIL_MIN));
            g_set.railW = static_cast<int>(ImClamp(dragW, static_cast<float>(RAIL_MIN), most) + 0.5f);
        }
        if (ImGui::IsItemDeactivated()) {   // let go: kept, and the page's width with it (the window did not change)
            g_set.winW = ImMax(1, static_cast<int>((ImGui::GetWindowWidth() - static_cast<float>(g_set.railW) * s - chrome) / s + 0.5f));
            if (g_host.Save) g_host.Save();
        }
        bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        Tip("Drag to resize", true);
        {   // its grab handle: three dots at the middle, brighter under the mouse
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float r = ImMax(1.5f, sw * 0.22f), gap = r * 3.2f, cx = p.x + sw * 0.5f, cy = p.y + sh * 0.5f;
            ImU32 col = ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_SeparatorActive : hot ? ImGuiCol_Text : ImGuiCol_TextDisabled);
            for (int k = -1; k <= 1; k++) dl->AddCircleFilled(ImVec2(cx, cy + static_cast<float>(k) * gap), r, col);
        }
        g_splitAt = ImVec2(p.x + sw * 0.5f, p.y + sh * 0.5f); g_splitShown = true;
        ImGui::SameLine(0, 0);
    }
    if (onlyPage) ImGui::PopItemFlag();
    ImGui::BeginChild("page", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    g_headWin = nullptr; g_headId[0] = g_headId[1] = 0;   // (a mod's settings page sets them)
    g_pageRect = ImRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
    if (g_sel < 0) { if (g_view == VIEW_LOG) LogPage(s); else HsmlPage(); }
    else if (g_view == 1 && g_mods[g_sel].hasPage) ModPage(g_mods[g_sel], s);
    else ModInfo(g_mods[g_sel], s);
    ImGui::EndChild();
    WayInNotOnArrows();
    hadNav = GImGui->NavId != 0;
    ImGui::End();
}

}  // namespace hsui

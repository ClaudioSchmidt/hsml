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

namespace hsui {

Settings g_set;

namespace {

Host g_host;
char g_release[32] = "?", g_port[64] = "?";
float g_screenK = 1.f;           // ScreenScale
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

constexpr int RAIL_MIN = 120, RAIL_DEFAULT = 210;   // the side list's width at Menu size 100 %
const ImU32 COL_GOOD = IM_COL32(60, 190, 90, 255), COL_WARN = IM_COL32(255, 180, 40, 255), COL_BAD = IM_COL32(230, 80, 70, 255);
const char* const TRIG_NAMES[] = {"Tap", "Double tap", "Hold"};
const char* const HSML_AUTHOR = "Clausioporosis";   // (the GameBanana name, as the mods have it)
const Link HSML_LINKS[] = {{"GameBanana", "https://gamebanana.com/mods/741559"}, {"GitHub", "https://github.com/ClaudioSchmidt/hsml"}};   // HSML's own pages: Source in About
// recording the open buttons: 0 off, 1 waiting until the pad is let go, 2 recording (pad thread; the result goes to
// g_capResult, which the menu's frame takes and saves)
volatile int g_padCap, g_capResult = -1;
// a tooltip for the item just drawn: after a short pause, by the mouse or the pad's focus (mouseOnly: the mouse only)
void Tip(const char* text, bool mouseOnly = false) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | (mouseOnly ? ImGuiHoveredFlags_NoNavOverride : 0))) ImGui::SetTooltip("%s", text);
}

void Cp(char* d, size_t cap, const char* s) { snprintf(d, cap, "%s", s ? s : ""); }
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
    }
}

bool Same(const char* a, const char* b) {
    for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return false;
    return !*a && !*b;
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
void FocusNext() {
    ImGuiContext& g = *GImGui;
    if (g_mouseLast) return;   // a click chose it: no focus frame, no scrolling to a first row. ImGui keeps the clicked
                               // item as the place the pad goes on from, so the pad resumes there
    ImGui::SetWindowFocus();
    ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down, ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi | ImGuiNavMoveFlags_NoSetNavCursorVisible,
                                ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
    g.NavTabbingDir = 1;
    g.NavTabbingCounter = 1;
    ImGuiInputSource src = GImGui->NavInputSource;
    if (src == ImGuiInputSource_Gamepad || src == ImGuiInputSource_Keyboard) ImGui::SetNavCursorVisible(true);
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
void Dot(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool hollow) {
    if (hollow) dl->AddCircle(c, r, col, 0, 1.5f); else dl->AddCircleFilled(c, r, col);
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
bool RailEntry(int id, const char* name, const char* sub, ImU32 dot, bool hollow, bool selected, int icon, bool* info, bool* focused, const char* tip) {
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
    float r = lh * 0.26f;
    if (dot) Dot(dl, ImVec2(p.x + r + st.FramePadding.x * 0.5f, p.y + lh * 0.5f), r, dot, hollow);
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
    bool act = RailEntry(0, own, "Size and controls", 0, false, g_sel == -1, 2, &info, &foc, nullptr);
    EntryInput(-1, act, info, foc);
    for (int i = 0; i < g_nmods; i++) {
        const Mod& m = g_mods[i];
        if (g_focusRail && g_sel == i) FocusNext();
        act = RailEntry(i + 1, m.name, m.version, DotOf(m), m.state == MOD_OFF, g_sel == i, 1, &info, &foc, StateText(m));
        EntryInput(i, act, info, foc);
    }
    ImGui::PopStyleColor(3);
    g_focusRail = false;
}

// The list toggled in: no side bar, the mods as a strip of names in the top line (status dot + name each, the
// selected one marked). When they don't fit it scrolls sideways, with a counter at each end ("< 17", "3 >")
bool Chip(int id, const char* name, ImU32 dot, bool hollow, bool selected) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::PushID(id);
    float lh = ImGui::GetTextLineHeight(), r = lh * 0.26f;
    float lead = dot ? r * 2 + st.ItemInnerSpacing.x : 0;
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool act = ImGui::Selectable("##c", selected, 0, ImVec2(ImGui::CalcTextSize(name).x + lead, lh));
    bool lit = selected || ImGui::IsItemHovered() || ImGui::IsItemFocused();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (dot) Dot(dl, ImVec2(p.x + r, p.y + lh * 0.5f), r, dot, hollow);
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
        bool act = i < 0 ? Chip(0, BrandShort(), 0, false, g_sel == -1)
                         : Chip(i + 1, g_mods[i].name, DotOf(g_mods[i]), g_mods[i].state == MOD_OFF, g_sel == i);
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
    float bw = ImMin(240.f * s, ImMax(ImGui::GetContentRegionAvail().x, 60.f * s)), bh = bw * 9.f / 16.f;   // 240 x 135 at Menu size 100 %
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
        g_arrow[0] = ImVec2(p.x + pad + fh * 0.5f, y + fh * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(q.x - pad - fh, y));
        if (ImGui::Button(">", ImVec2(fh, fh))) step = 1;
        g_arrow[1] = ImVec2(q.x - pad - fh * 0.5f, y + fh * 0.5f);
        ImGui::PopID();
        g_arrowShown = true;
        if (step) m.imgAt = (m.imgAt + step + m.images) % m.images;   // shows from the next frame on
        ImGui::SetCursorScreenPos(p);
    }
    ImGui::Dummy(ImVec2(bw, bh));
    if (ImGui::GetContentRegionAvail().x >= bw + 240.f * s) ImGui::SameLine(0, st.ItemSpacing.x * 2);   // narrow page: the text goes below
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.f);
    ImGui::SetWindowFontScale(1.5f);
    ImGui::TextUnformatted(m.name);
    ImGui::SetWindowFontScale(1.f);
    // (its status is in the list and the top strip: user)
    if (m.version[0] && m.author[0]) ImGui::TextDisabled("%s  -  by %s", m.version, m.author);
    else if (m.version[0]) ImGui::TextDisabled("%s", m.version);
    else if (m.author[0]) ImGui::TextDisabled("by %s", m.author);
    if (m.about[0]) { ImGui::Spacing(); ImGui::TextUnformatted(m.about); }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
}

// a row of the info's Details (an empty value: no row); links in the list's blue
const ImVec4 COL_LINK(0.45f, 0.66f, 0.95f, 1.f);
void InfoRow(const char* label, const char* value, bool link = false) {
    if (!value[0]) return;
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    if (link) ImGui::PushStyleColor(ImGuiCol_Text, COL_LINK);
    ImGui::TextWrapped("%s", value);
    if (link) ImGui::PopStyleColor();
}

// A row of links: their texts in the list's blue next to each other (to the next line when the row is full). Where
// the host can open them (PC): each is a button for the mouse and the pad, underlined under the pointer, the address
// as its tooltip. Else (Switch): text, the address as its tooltip
ImVec2 g_linkAt[MAX_LINKS]; int g_linksShown;
void LinkRow(const char* label, const Link* links, int n) {
    if (n <= 0) return;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImU32 col = ImGui::GetColorU32(COL_LINK);
    for (int i = 0; i < n; i++) {
        ImVec2 ts = ImGui::CalcTextSize(links[i].text);
        if (i && ImGui::GetContentRegionAvail().x - ImGui::GetItemRectSize().x - st.ItemSpacing.x * 3 >= ts.x) ImGui::SameLine(0, st.ItemSpacing.x * 3);
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (g_host.OpenUrl) {
            if (ImGui::InvisibleButton("##l", ts, ImGuiButtonFlags_EnableNav)) OpenLink(links[i].addr);
            ImRect bb(p, ImVec2(p.x + ts.x, p.y + ts.y));
            ImGui::RenderNavCursor(bb, ImGui::GetItemID());
            bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddText(p, col, links[i].text);
            if (hot) dl->AddLine(ImVec2(p.x, p.y + ts.y), ImVec2(p.x + ts.x, p.y + ts.y), col, ImMax(1.f, ImGui::GetFontSize() / 14.f));
        } else ImGui::TextColored(COL_LINK, "%s", links[i].text);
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
        ImDrawList* dl = ImGui::GetWindowDrawList();
        GearGlyph(dl, ImVec2(p.x + st.FramePadding.x + fh * 0.4f, p.y + fh * 0.5f), fh * 0.3f, ImGui::GetColorU32(ImGuiCol_Text));
        dl->AddText(ImVec2(p.x + st.FramePadding.x + fh, p.y + st.FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), "Settings");
        row = true;
    } else if (m.badPage) {
        ImGui::TextWrapped("This mod's settings page was built for another version of the menu. The mod runs and its settings file still works.");
    } else if (m.state == MOD_RUNNING) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("No settings page");
        row = true;
    }
    if (g_host.OnOff && m.dir[0]) {   // On / Off: its folder is renamed at the next game start (a loaded mod can't be taken out)
        float boxW = ImGui::GetFrameHeight() + st.ItemInnerSpacing.x + ImGui::CalcTextSize("Enabled").x;
        if (row && ImGui::GetContentRegionAvail().x - ImGui::GetItemRectSize().x - st.ItemSpacing.x * 3 >= boxW) ImGui::SameLine(0, st.ItemSpacing.x * 3);
        bool now = m.state != MOD_OFF, want = m.wish ? m.wish == 1 : now;
        if (g_focusPage) { FocusNext(); g_focusPage = false; }
        if (ImGui::Checkbox("Enabled", &want)) { m.wish = want == now ? 0 : want ? 1 : 2; WriteOnOff(); }
        Tip("Takes effect at the next game start.");
        g_enabledAt = ImVec2(ImGui::GetItemRectMin().x + ImGui::GetFrameHeight() * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        g_enabledShown = true;
        if (m.wish) {
            const char* t = m.wish == 1 ? "on at the next game start" : "off at the next game start";
            float right = ImGui::GetWindowContentRegionMax().x + ImGui::GetWindowPos().x - ImGui::GetItemRectMax().x - st.ItemSpacing.x;
            if (right >= ImGui::CalcTextSize(t).x) ImGui::SameLine();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_WARN), "%s", t);
        }
    }
    g_focusPage = false;   // (nothing here to take it)
    if (!m.nlinks && !m.license[0] && !m.dir[0]) return;
    ImGui::Spacing();
    ImGui::SeparatorText("Details");
    if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        LinkRow("Source", m.links, m.nlinks);   // (its pages, its code: the author's choice)
        InfoRow("License", m.license);
        if (m.dir[0]) InfoRow("Folder", m.folder);   // (a host without mod folders: Switch)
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
    const char* sub = m.version;
    float room = ImGui::GetContentRegionAvail().x - bw - st.ItemSpacing.x, nameW = ImGui::CalcTextSize(m.name).x;
    ImGui::AlignTextToFramePadding();
    ImGui::PushClipRect(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + ImMax(room, 0.f), ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight()), true);
    ImGui::TextUnformatted(m.name);
    if (sub[0] && nameW + st.ItemSpacing.x + ImGui::CalcTextSize(sub).x <= room) { ImGui::SameLine(); ImGui::TextDisabled("%s", sub); }
    ImGui::PopClipRect();
    ImGui::SameLine(ImMax(ImGui::GetWindowWidth() - bw - st.WindowPadding.x, st.WindowPadding.x));
    if (m.page.Save) {
        if (dirty) ImGui::PushStyleColor(ImGuiCol_Text, COL_WARN);
        bool press = ImGui::Button(save);
        if (dirty) ImGui::PopStyleColor();
        Tip("Writes this mod's settings file.");
        if (press) m.page.Save(m.page.user);
        ImGui::SameLine();
    }
    if (IconButton("##info", side, InfoGlyph, ImGui::GetColorU32(ImGuiCol_Text), true)) g_view = 0;   // (the focus stays on it)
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

// a circular arrow: back to the default
void ResetGlyph(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    float th = ImMax(1.f, r * 0.22f);
    dl->PathArcTo(c, r * 0.8f, IM_PI * 0.75f, IM_PI * 2.25f, 16);
    dl->PathStroke(col, 0, th);
    ImVec2 e(c.x + ImCos(IM_PI * 0.75f) * r * 0.8f, c.y + ImSin(IM_PI * 0.75f) * r * 0.8f);   // the arrow head at the arc's start
    dl->AddTriangleFilled(ImVec2(e.x - r * 0.45f, e.y - r * 0.1f), ImVec2(e.x + r * 0.35f, e.y - r * 0.25f), ImVec2(e.x - r * 0.05f, e.y + r * 0.5f), col);
}
bool ResetButton(const char* id) {
    // (as wide as the X button beside it)
    const ImGuiStyle& st = ImGui::GetStyle();
    bool press = IconButton(id, ImGui::GetFrameHeight(), ResetGlyph, ImGui::GetColorU32(ImGuiCol_Text), true, ImGui::CalcTextSize("X").x + st.FramePadding.x * 2);
    Tip("Back to the default");
    return press;
}
void SaveSet() { if (g_host.Save) g_host.Save(); }
const char* ButtonsText(int mask, char* out, int cap) {
    int n = 0; out[0] = 0;
    for (int k = 0; k < 16; k++) if ((mask >> k) & 1) n += snprintf(out + n, cap - n, "%s%s", n ? " + " : "", PadButtonName(k));
    if (!n) snprintf(out, cap, "none");
    return out;
}

// The menu's own page: Menu (size, side list, controller, remember), Controls (what opens the menu, the keys inside
// it) and About (laid out as a mod's info)
void HsmlPage() {
    const ImGuiStyle& st = ImGui::GetStyle();
    if (g_focusPage) { FocusNext(); g_focusPage = false; }   // onto the first row
    ImGui::SeparatorText("Menu");
    if (g_sizeEdit < 0) g_sizeEdit = g_set.menuSize;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Menu size");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderInt("##size", &g_sizeEdit, 75, 300, "%d %%");   // set when the slider is let go: the window would move under it
    Tip("Scales the whole menu.");
    if (ImGui::IsItemDeactivatedAfterEdit()) { g_set.menuSize = g_sizeEdit; SaveSet(); }
    else if (!ImGui::IsItemActive()) g_sizeEdit = g_set.menuSize;
    bool side = !g_set.railIn;
    if (ImGui::Checkbox("Enable sidebar", &side)) ToggleRail();
    Tip("Off: the mods are listed in the top line instead.");
    // (only where a mouse or a finger can work the menu instead)
    if (g_host.pc || g_host.touch) {
        bool takes = !g_set.passInput;
        if (ImGui::Checkbox("Controller input in menu", &takes)) { g_set.passInput = !takes; SaveSet(); }
        Tip(g_host.pc ? "Off: the game keeps the controller while the menu is open; the mouse works the menu."
                      : "Off: the game keeps the controller while the menu is open; touch works the menu.");
    }
    bool rem = g_set.remember != 0;
    if (ImGui::Checkbox("Remember menu state", &rem)) { g_set.remember = rem; SaveSet(); }
    char tip[96]; snprintf(tip, sizeof tip, "Reopens where you left off. Off: opens at %s Settings.", BrandShort());
    Tip(tip);

    ImGui::SeparatorText("Controls");
    if (g_capResult >= 0) { g_set.openButtons = g_capResult; g_capResult = -1; SaveSet(); }
    bool keyCol = g_host.pc && g_host.KeyName;
    // As Immersive Camera's controls: a row of columns (heads Buttons / Trigger / Time / PC key); too narrow for them
    // (under 48 letters), a block: the action's name, then each part on its own line, its head in grey before it
    bool narrow = ImGui::GetContentRegionAvail().x < ImGui::GetFontSize() * 48;
    const char* const HDR[5] = {"", "Buttons", "Trigger", "Time", "PC key"};
    const int cols = keyCol ? 5 : 4;
    float resetW = ImGui::CalcTextSize("X").x + st.FramePadding.x * 2, resetSpace = resetW + st.ItemSpacing.x;
    auto cell = [&](int c) {
        if (!narrow) { if (!c) ImGui::TableNextRow(); ImGui::TableNextColumn(); return; }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (!c) return;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("  %s", HDR[c]);
        ImGui::TableSetColumnIndex(1);
    };
    // a name, then its buttons at the same place in every row (as wide as the widest name it can show)
    auto nameCell = [&](const char* name, float w) {
        float x0 = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine();
        ImGui::SetCursorPosX(x0 + w + st.ItemSpacing.x);
    };
    if (ImGui::BeginTable("open", narrow ? 2 : cols, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        if (narrow) ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        else {
            ImGui::TableSetupColumn(HDR[1], ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn(HDR[2], ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(HDR[3], ImGuiTableColumnFlags_WidthStretch);
            if (keyCol) ImGui::TableSetupColumn(HDR[4], ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableHeadersRow();
        }
        cell(0); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Open menu");
        cell(1);
        {   // the pad's button(s): Set records one, or two pressed together; X: none
            char bt[64];
            bool cap = g_padCap != 0;
            float nameW = ImMax(ImGui::CalcTextSize("ZL + R3").x, ImGui::CalcTextSize("press...").x);
            nameW = ImMax(nameW, ImGui::CalcTextSize(ButtonsText(g_set.openButtons, bt, sizeof bt)).x);
            if (cap) {
                float x0 = ImGui::GetCursorPosX();
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_WARN), "press...");
                ImGui::SameLine(); ImGui::SetCursorPosX(x0 + nameW + st.ItemSpacing.x);
            } else nameCell(bt, nameW);
            if (ImGui::Button(cap ? "Stop##pad" : "Set##pad")) { if (cap) g_padCap = 0; else StartPadCapture(); }
            Tip(cap ? "Stops recording; the buttons stay as they were." : "Press one button, or two together, then let go.");
            ImGui::SameLine();
            if (ImGui::Button("X##pad")) { g_padCap = 0; g_set.openButtons = 0; SaveSet(); }
            Tip("No buttons");
            ImGui::SameLine();
            if (ResetButton("##rpad")) { g_padCap = 0; g_set.openButtons = Settings().openButtons; SaveSet(); }
        }
        cell(2);
        ImGui::SetNextItemWidth(ImMax(ImGui::GetContentRegionAvail().x - resetSpace, ImGui::CalcTextSize("Double tap").x + ImGui::GetFrameHeight() + st.FramePadding.x * 2));
        if (ImGui::Combo("##trig", &g_set.openTrigger, TRIG_NAMES, 3)) SaveSet();
        Tip("Tap: one press. Double tap: two presses within the time. Hold: held for the time.");
        ImGui::SameLine();
        if (ResetButton("##rtrig")) { g_set.openTrigger = Settings().openTrigger; SaveSet(); }
        cell(3);
        {
            float sec = static_cast<float>(g_set.openTime) / 1000.f;
            ImGui::BeginDisabled(g_set.openTrigger == TRIG_TAP);
            ImGui::SetNextItemWidth(ImMax(ImGui::GetContentRegionAvail().x - resetSpace, ImGui::CalcTextSize("0.00 s").x * 2));
            if (ImGui::SliderFloat("##time", &sec, 0.2f, 2.f, "%.2f s")) g_set.openTime = static_cast<int>(sec * 1000.f + 0.5f);
            if (ImGui::IsItemDeactivatedAfterEdit()) SaveSet();
            Tip("Double tap: the most time between the two presses. Hold: how long to hold.");
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ResetButton("##rtime")) { g_set.openTime = Settings().openTime; SaveSet(); }
        }
        if (keyCol) {
            cell(4);
            char kn[64]; g_host.KeyName(g_set.openKey, kn, sizeof kn);
            bool cap = g_host.Capturing && g_host.Capturing();
            const char* shown = cap ? "press a key" : g_set.openKey ? kn : "none";
            float keyW = ImMax(ImGui::CalcTextSize("none").x, ImGui::CalcTextSize(shown).x);
            if (cap) {
                float x0 = ImGui::GetCursorPosX();
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_WARN), "%s", shown);
                ImGui::SameLine(); ImGui::SetCursorPosX(x0 + keyW + st.ItemSpacing.x);
            } else nameCell(shown, keyW);
            if (ImGui::Button("Set##key") && g_host.CaptureKey) g_host.CaptureKey();
            Tip("Press the keyboard key to use (Esc: none).");
            ImGui::SameLine();
            if (ImGui::Button("X##key")) { g_set.openKey = 0; SaveSet(); }
            Tip("No key");
            ImGui::SameLine();
            if (ResetButton("##rkey")) { g_set.openKey = Settings().openKey; SaveSet(); }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("A: Select");
    ImGui::TextDisabled("R / L: Select mod");
    ImGui::TextDisabled(g_host.pc ? "Minus or F2: Toggle side panel" : "Minus: Toggle side panel");

    ImGui::SeparatorText("About");   // laid out as a mod's info
    ImGui::PushTextWrapPos(0.f);
    ImGui::SetWindowFontScale(1.5f);
    if (g_host.brand) ImGui::TextUnformatted(Brand()); else ImGui::TextUnformatted("HSML Mod Menu");
    ImGui::SetWindowFontScale(1.f);
    ImGui::TextDisabled("%s  -  by %s", g_release, HSML_AUTHOR);
    ImGui::Spacing();
    // (one text on every host: it describes HSML, whose menu this is on both)
    ImGui::TextUnformatted("Mod loader for Hookshot based PC ports of Ocarina of Time (Switch 2), with a shared mod menu (PC / Switch emulator).");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    int run = 0, pages = 0;
    for (int i = 0; i < g_nmods; i++) { run += g_mods[i].state == MOD_RUNNING; pages += g_mods[i].hasPage; }
    if (ImGui::BeginTable("about", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        char t[160];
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
        // what the list's dots mean
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextDisabled("Status");
        ImGui::TableNextColumn();
        static const struct { ImU32 col; bool hollow; const char* text; } dots[] = {
            {COL_GOOD, false, "loaded"}, {COL_WARN, false, "unsaved changes"}, {COL_BAD, false, "not loaded"}, {0, true, "off"}};
        for (int i = 0; i < 4; i++) {
            float lh = ImGui::GetTextLineHeight(), r = lh * 0.26f;
            float w = r * 2 + st.ItemInnerSpacing.x + ImGui::CalcTextSize(dots[i].text).x;
            if (i && ImGui::GetContentRegionAvail().x - ImGui::GetItemRectSize().x - st.ItemSpacing.x * 3 >= w) ImGui::SameLine(0, st.ItemSpacing.x * 3);
            ImVec2 p = ImGui::GetCursorScreenPos();
            Dot(ImGui::GetWindowDrawList(), ImVec2(p.x + r, p.y + lh * 0.5f), r, dots[i].col ? dots[i].col : ImGui::GetColorU32(ImGuiCol_TextDisabled), dots[i].hollow);
            ImGui::Dummy(ImVec2(r * 2, lh));
            ImGui::SameLine(0, st.ItemInnerSpacing.x);
            ImGui::TextUnformatted(dots[i].text);
        }
        ImGui::EndTable();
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
    int oldPad = -1; bool newPad = false;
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
            else if (!strcmp(k, "pad_log")) g_set.padLog = v != 0;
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
    return snprintf(out, cap,
        "# %s settings (written by the menu's own page)\n"
        "menu_size = %d\n"
        "# open_key: Windows virtual key code, 0 = none (36 = Home / Pos1)\n"
        "open_key = %d\n"
        "# open_buttons: the pad's buttons that open the menu, a sum of 1 A, 2 B, 4 X, 8 Y, 16 L3, 32 R3, 64 L, 128 R,\n"
        "# 256 ZL, 512 ZR, 1024 Plus, 2048 Minus, 4096 Left, 8192 Up, 16384 Right, 32768 Down (two at most); 0 = none\n"
        "open_buttons = %d\n"
        "# open_trigger: 0 tap, 1 double tap, 2 hold; open_time: ms, a double tap's most time between the presses or a hold's time\n"
        "open_trigger = %d\n"
        "open_time = %d\n"
        "rail_in = %d\n"
        "# pad_log: 1 = hsml.log gets a line for every change of the pad's buttons (to find out why a gesture does nothing)\n"
        "pad_log = %d\n"
        "# pass_input: 1 = the game keeps the controller while the menu is open (the mouse works the menu, and a click on it\n"
        "# doesn't reach the game); 0 = the controller works the menu and the game gets no buttons\n"
        "pass_input = %d\n"
        "# remember: 1 = the menu opens where it was left; 0 = at its own settings page\n"
        "remember = %d\n"
        "# win_w / win_h: the window as dragged with the mouse, at Menu size 100 %%: the page's width (without the side list)\n"
        "# and the window's height. 0 = the default (768 x 667)\n"
        "win_w = %d\n"
        "win_h = %d\n"
        "# rail_w: the side list's width as dragged, at Menu size 100 %%; 0 = the default (210)\n"
        "rail_w = %d\n", g_host.brand ? g_host.brand : "HSML menu", g_set.menuSize, g_set.openKey, g_set.openButtons, g_set.openTrigger, g_set.openTime,
        g_set.railIn, g_set.padLog, g_set.passInput, g_set.remember, g_set.winW, g_set.winH, g_set.railW);
}

void ModSeen(const char* folder, const char* dir, const char* meta, int state) {
    Mod* m = ByFolder(folder);
    if (!m) m = Add(folder);
    if (!m) return;
    if (dir) Cp(m->dir, sizeof m->dir, dir);
    if (meta) Meta(*m, meta);
    // a folder with two DLLs reports twice: running wins over the other's failure
    if (!(m->state == MOD_RUNNING && state == MOD_FAILED)) m->state = state;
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
        Logf("menu: %s: page not used, its Dear ImGui (%s) differs from the menu's (" IMGUI_VERSION ", or other build settings)", mod, page->imguiVersion ? page->imguiVersion : "?");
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
void Opened() {
    if (!g_set.remember) { g_sel = -1; g_view = 0; }   // (a mod's shortcut still opens at its page: OpenPage comes after)
    g_focusRail = true; g_focusPage = false; g_hold = 3;
}
void ScreenScale(float k) { g_screenK = k > 0.f ? k : 1.f; }

// as Immersive First Person's menu: the dark style, sizes times scale; painted = opaque, no textured lines (CPU painter)
void Style(float scale, bool painted) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark();
    st.ScaleAllSizes(scale);
    ImGui::GetIO().FontGlobalScale = scale;
    if (painted) {
        st.Colors[ImGuiCol_WindowBg].w = 1.f;
        st.Colors[ImGuiCol_PopupBg].w = 1.f;
        st.AntiAliasedLinesUseTex = false;
        st.WindowRounding = 0;
    }
}

// Switch layout: A (bit 0) activates, B (bit 1) cancels
void FeedPad(unsigned long long b, float lx, float ly) {
    static unsigned long long last;
    static const struct { int bit; ImGuiKey k; } map[] = {
        {0, ImGuiKey_GamepadFaceDown}, {1, ImGuiKey_GamepadFaceRight}, {2, ImGuiKey_GamepadFaceUp}, {3, ImGuiKey_GamepadFaceLeft},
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
    // which device spoke last: any mouse button or the wheel, or any pad button / stick / navigation key
    if (ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2) || io.MouseWheel != 0.f) g_mouseLast = true;
    else {
        bool nav = false;
        for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadRStickDown; k++) nav |= ImGui::IsKeyDown(static_cast<ImGuiKey>(k));
        for (ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_Space, ImGuiKey_Tab,
                           ImGuiKey_Escape, ImGuiKey_F2}) nav |= ImGui::IsKeyDown(k);
        if (nav) g_mouseLast = false;
    }
    if (g_hold > 0) g_hold--;
    g_arrowShown = false; g_enabledShown = false; g_splitShown = false; g_linksShown = 0;
    // (a frame in which ImGui holds no focused item, as during its clamp for a gamepad move, says nothing about where the focus is)
    static bool hadNav = true;
    if (hadNav) { g_wasInList = g_inList; g_focEntryWas = g_focEntry; g_wasOnIcon = g_onIcon; g_wasOnToggle = g_onToggle; }
    g_inList = false; g_focEntry = -2; g_onIcon = false; g_onToggle = false;
    if (int w = g_wantSel; w != -2) { g_wantSel = -2; g_sel = w; g_view = DefView(w); g_focusPage = true; g_focusRail = false; g_hold = 3; }
    if (g_focusRailNext) { g_focusRailNext = false; g_focusRail = true; }
    if (g_sel >= g_nmods) g_sel = -1;

    // shortcuts, unless a field or a popup has the input
    bool capturing = g_host.Capturing && g_host.Capturing();
    if (!capturing && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) || ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
            ToggleRail();
            if (g_wasInList) { g_focusRail = true; g_hold = 3; }   // the focus stays on the shown entry, now in the other layout
        }
        int step = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false);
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
    static int seek;            // the search for the nearest item: 1 below, 2 above (asked this frame), 0 none
    static float seekY;         // ... from this height
    static ImGuiID seekFrom;
    {
        static ImGuiID fromId, lastNav; static int dir, wait; static bool fromList;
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
        if (wait > 0 && --wait == 0 && fromId && (g.NavId == fromId || g.NavId == 0) && !g.ActiveId) {
            if (dir > 0 && fromList) {
                ImGuiWindow* nw = g.NavWindow;
                if (rail && nw && !nw->NavRectRel[0].IsInverted() && g_pageRect.GetWidth() > 0) {
                    ImRect r = ImGui::WindowRectRelToAbs(nw, nw->NavRectRel[0]);
                    seekY = (r.Min.y + r.Max.y) * 0.5f; seekFrom = g.NavId ? g.NavId : fromId; seek = 1;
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
        }
    }

    float railW = 0.f;
    if (!g_set.railIn) railW = static_cast<float>(g_set.railW > 0 ? g_set.railW : RAIL_DEFAULT) * s;
    // The window can be dragged to any size (its corners and edges): the page, the info and the mods' own pages lay
    // themselves out for the width they get. The size is kept as the page's width and the window's height at Menu size
    // 100 %, so it scales with Menu size and toggling the side list keeps the page as wide as it was
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;
    float chrome = st.WindowPadding.x * 2 + (g_set.railIn ? 0.f : st.ItemSpacing.x);
    static float setS; static int setRail = -1; static ImVec2 setSize;
    if (g_host.panel) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        wf |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize;
    } else {
        ImVec2 least(railW + 300.f * s + chrome, 240.f * s);
        if (least.x > io.DisplaySize.x) least.x = io.DisplaySize.x;
        if (least.y > io.DisplaySize.y) least.y = io.DisplaySize.y;
        ImGui::SetNextWindowSizeConstraints(least, io.DisplaySize);
        if (g_winApply || s != setS || g_set.railIn != setRail) {   // from the settings: at the start, on another Menu size, on the list toggled
            ImVec2 size(railW + static_cast<float>(g_set.winW > 0 ? g_set.winW : 768) * s + chrome, static_cast<float>(g_set.winH > 0 ? g_set.winH : 667) * s);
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
    if (!ImGui::Begin(title, nullptr, wf)) { ImGui::End(); return; }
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
        const char* hint = g_host.pc ? "A: Select    R / L: Select mod    Minus or F2: Toggle side panel" : "A: Select    R / L: Select mod    Minus: Toggle side panel";
        float hw = ImGui::CalcTextSize(hint).x;
        if (ImGui::GetWindowWidth() > hw + 220.f * s) {
            ImGui::SameLine(ImGui::GetWindowWidth() - hw - st.WindowPadding.x);
            ImGui::TextDisabled("%s", hint);
        }
    }
    ImGui::Separator();

    if (!g_set.railIn) {
        ImGui::BeginChild("rail", ImVec2(railW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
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
    g_pageRect = ImRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
    if (g_sel < 0) HsmlPage();
    else if (g_view == 1 && g_mods[g_sel].hasPage) ModPage(g_mods[g_sel], s);
    else ModInfo(g_mods[g_sel], s);
    ImGui::EndChild();
    hadNav = GImGui->NavId != 0;
    ImGui::End();
}

}  // namespace hsui

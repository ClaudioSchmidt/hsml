// HSML menu kit: the layout patterns of the HSML menu's pages, for a mod's page and for the menu itself (one style).
// Header only, namespace hsk. Every function draws with plain Dear ImGui (1.91.9, sdk/hsml_imconfig.h) into the window
// that is current: in a mod's Draw that is the menu's page window, so nothing here changes the shared style, fonts or
// window. Everything it measures comes from ImGui's current state (font size, style, the room left), so a page drawn
// with it fits every Menu size and window size, with Classic and Sharp text alike.
//
// Use: #include "hsml_kit.hpp" in the file that draws the page (PC builds: -Isdk; Switch builds copy this file flat
// beside menu.cpp / the mod's sources). It includes only imgui.h and the C headers, holds no state of its own but two
// per-binary variables (helpTo, tipText: constant-initialised), no function-local statics, no exceptions, RTTI, std
// containers or file calls: it compiles unchanged for the PC DLLs, the preview and the Switch modules (devkitA64,
// -fno-exceptions -fno-rtti -fno-threadsafe-statics).
//
// The rules, decided once here (HSML 2.1, Phase 5b):
//   - Measures are in font-size units (Em()), never in pixels: Sharp text builds the font at the menu's size.
//   - Narrow: a page (or a table) with less than NARROW_EM letters of room. Tables of columns become blocks (BeginBinds,
//     the Log page's columns); a binding table also whenever its columns don't get their least widths (Phase 5c).
//     Everything else flows: a piece goes beside the one before it when it fits there (SameLineIfFits), else onto the
//     next line; a row's control goes below its label when the rest of the row is under its least width (Row); a
//     choice keeps to the room it is given (Choice).
//   - Tools on a line (Rename, Remove, a reset on a tree line as wide as the row): LineTools, at the line's right end,
//     never on its text (under the line when they would be).
//   - A block of rows has one label column: its widest label + 1 em, at most 45 % of the room (a longer label wraps).
//   - Pieces of a flowing row (links, buttons, a mark and its word) keep WideGap() between them.
//   - Colours: GOOD / WARN / BAD for states (WARN also marks unsaved values), LINK for links, the style's TextDisabled
//     for hints and the grey heads of a block, the style's Text for section heads.
//   - Help: Tip() after an item shows its text as a tooltip (wrapped at TIP_EM letters, also on a greyed item); a page
//     with a help box sets helpTo and gets the text of the item under the mouse or the pad's focus there too.
//   - Reset: a small square with an undo arrow right after its control, as wide as an X button, greyed at the default.
//   - IDs: a kit control takes the ID you pass (id) and pushes nothing, except where its comment says so (Reset pushes
//     the ID of the control before it; BindSet pushes the cell number; Confirm pushes its label; a line's tools use
//     their labels and "##rst": PushID per line).
//
// Layout probe (sh build.sh ui-check): while HSML's preview checks a page it points ImGui's io.UserData at a ProbeHook;
// every kit item then reports itself (where it is, its clip edges), so a mod's page built from the kit is checked for
// text cut off at an edge, items on top of each other and controls the pad can't reach, like HSML's own pages. In a
// game io.UserData is null and the kit only reads it. A plain ImGui item of your own can report itself with Probed(),
// a tree line of your own with ProbedTree() (the check's pad search then also presses A on it).
//
// Checking a mod's page offline (sh build.sh ui-check-mod <mod dll> <mod folder>, spec test T21): the preview loads the
// mod's DLL and calls its HsmlInit with api->port "offline" (PortName(), sdk/hsml_mod.hpp) and no game: HostOf and
// HostSym answer 0, Hook does nothing. There a mod registers its page and hooks nothing, before it looks for any game
// function:   if (!strcmp(PortName(), "offline")) return menu ? 1 : 0;   (menu: what HsmlMenuRegister returned)
// The check opens the page in both list layouts, wide and 360 px wide, at the 8 Menu sizes, and steps its tab strip
// with ZR (BeginTabs / Tab / TabStep: the next tab in the strip, the first after the last); on each tab the pad's way in
// must land on a control or the tab that shows (not on a strip's arrow), and every probed control must be reachable by
// some sequence of d-pad presses and A on tree lines (a search, as a player could press them).
#pragma once
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "imgui.h"

namespace hsk {

// ---- measures ----
constexpr float NARROW_EM = 48.f;       // under this many letters of room a page is narrow (tables become blocks)
constexpr float CONTROL_MIN_EM = 10.f;  // a row's control gets at least this much beside its label, else it goes below
constexpr float LABEL_MAX = 0.45f;      // a label column takes at most this share of the room
constexpr float TEXT_MIN_EM = 18.f;     // text beside a picture or a block needs at least this much room, else it goes below
constexpr float TIP_EM = 40.f;          // tooltips wrap at this many letters
inline float Em() { return ImGui::GetFontSize(); }
inline float Mx(float a, float b) { return a > b ? a : b; }
inline float Mn(float a, float b) { return a < b ? a : b; }
inline float Room() { return ImGui::GetContentRegionAvail().x; }                  // from the cursor to the row's end
inline bool Narrow(float room = -1.f) { return (room < 0.f ? Room() : room) < NARROW_EM * Em(); }
inline float WideGap() { return ImGui::GetStyle().ItemSpacing.x * 3.f; }          // between the pieces of a flowing row
inline float ButtonW(const char* label) { return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.f; }
inline float TickW(const char* label) { return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x; }
inline float ResetW() { return ButtonW("X"); }                                    // a reset button: as wide as an X button
inline float ResetSpace() { return ResetW() + ImGui::GetStyle().ItemInnerSpacing.x; }   // its room after a control
inline float MarkR() { return ImGui::GetTextLineHeight() * 0.28f; }               // a status mark's radius
inline float HelpBoxH() { return ImGui::GetTextLineHeight() * 3.f + ImGui::GetStyle().WindowPadding.y * 2.f; }
// a choice box's least width: its longest choice and the arrow
inline float ChoiceW(const char* const* names, int n) {
    float w = 0.f;
    for (int i = 0; i < n; i++) w = Mx(w, ImGui::CalcTextSize(names[i]).x);
    return w + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.f;
}

// ---- colours ----
constexpr ImU32 GOOD = IM_COL32(60, 190, 90, 255);     // loaded, on, fine
constexpr ImU32 WARN = IM_COL32(255, 180, 40, 255);    // unsaved, recording, "at the next start"
constexpr ImU32 BAD = IM_COL32(230, 80, 70, 255);      // failed, not loaded
constexpr ImVec4 LINK(0.45f, 0.66f, 0.95f, 1.f);       // a text that opens something
inline ImVec4 Col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }
inline ImU32 HintCol() { return ImGui::GetColorU32(ImGuiCol_TextDisabled); }

// ---- the layout probe (see the top) ----
enum { PROBE_ITEM = 0, PROBE_NAV = 1, PROBE_TEXT = 2, PROBE_MARK = 3 };
constexpr unsigned PROBE_MAGIC = 0x4b505348u;    // "HSPK": item and rect
constexpr unsigned PROBE_MAGIC2 = 0x32505348u;   // "HSP2": also lineText and tool (Phase 5c: tools on a line, LineTools)
struct ProbeHook {
    unsigned magic;                                                   // PROBE_MAGIC or PROBE_MAGIC2
    void* user;
    void (*item)(void* user, const char* src, int line);              // the item just drawn (ImGui's last item)
    void (*rect)(void* user, float x0, float y0, float x1, float y1, int kind, int shape, unsigned col, float clip0, float clip1, const char* src, int line);
    // PROBE_MAGIC2 only: the text of a line that has tools on it (the line's item ID), the item just drawn as one of
    // that line's tools (it may lie on the line's item, never on its text), the item just drawn as a tree line (A and
    // Right open it: the check's pad search presses A there too)
    void (*lineText)(void* user, unsigned lineId, float x0, float y0, float x1, float y1, const char* src, int line);
    void (*tool)(void* user, unsigned lineId, const char* src, int line);
    void (*tree)(void* user, const char* src, int line);
};
inline const ProbeHook* ProbeOn() {
    const ProbeHook* p = static_cast<const ProbeHook*>(ImGui::GetIO().UserData);
    return p && (p->magic == PROBE_MAGIC || p->magic == PROBE_MAGIC2) ? p : nullptr;
}
// the item just drawn, for the probe (kit items do it themselves)
inline void Probed(int line = 0, const char* src = "hsml_kit.hpp") { if (const ProbeHook* p = ProbeOn()) p->item(p->user, src, line); }
// the same for a tree line of your own (ImGui::TreeNodeEx): the check's pad search also tries A on it
inline void ProbedTree(int line = 0, const char* src = "hsml_kit.hpp") {
    const ProbeHook* p = ProbeOn();
    if (p && p->magic == PROBE_MAGIC2 && p->tree) p->tree(p->user, src, line);
    else if (p) p->item(p->user, src, line);
}
// a rectangle drawn without an item (text on the draw list, a mark); clip0 / clip1: the edges it must stay inside (0, 0: its window's)
inline void ProbedRect(ImVec2 a, ImVec2 b, int kind, int line, int shape = 0, ImU32 col = 0, float clip0 = 0.f, float clip1 = 0.f) {
    if (const ProbeHook* p = ProbeOn()) p->rect(p->user, a.x, a.y, b.x, b.y, kind, shape, col, clip0, clip1, "hsml_kit.hpp", line);
}

// ---- help ----
inline const char** helpTo = nullptr;   // a page's help box: Tip() writes the text of the item under the mouse / focus here
inline char tipText[200];               // (Reset's tooltip text, kept for helpTo)
// The tooltip of the item just drawn: after a short pause under the mouse or the pad's focus (mouseOnly: the mouse
// only), wrapped at TIP_EM letters; also for a greyed item. With helpTo set, the text goes there while the item is
// hovered or focused. Returns true while the item is hovered or focused
inline bool Tip(const char* text, bool mouseOnly = false) {
    if (!text || !text[0]) return false;
    bool on = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (!mouseOnly && ImGui::IsItemFocused());
    if (on && helpTo) *helpTo = text;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled | (mouseOnly ? ImGuiHoveredFlags_NoNavOverride : 0)) && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(Em() * TIP_EM);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    return on;
}

// ---- flowing rows ----
// Room on the current row for a piece w wide after the item just drawn, with gap before it (-1: the style's spacing)
inline bool Fits(float w, float gap = -1.f) {
    if (gap < 0.f) gap = ImGui::GetStyle().ItemSpacing.x;
    float end = ImGui::GetCursorScreenPos().x + Room();   // (the cursor is at the start of the next line: Room() reaches the row's end)
    return ImGui::GetItemRectMax().x + gap + w <= end + 0.5f;
}
// The next piece (w wide) beside the item just drawn when it fits there, else on the next line: a row of buttons, links
// or marks that wraps. Call it before every piece but the first. Returns true = same line
inline bool SameLineIfFits(float w, float gap = -1.f) {
    if (gap < 0.f) gap = ImGui::GetStyle().ItemSpacing.x;
    if (!Fits(w, gap)) return false;
    ImGui::SameLine(0.f, gap);
    return true;
}
// The next piece (w wide) at the right end of the row: beside the item just drawn when it fits with WideGap(), else at
// the right end of the next line. Returns true = same line
inline bool SameLineRight(float w) {
    float end = ImGui::GetCursorScreenPos().x + Room();
    bool same = Fits(w, WideGap());
    if (same) ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(Mx(end - w, ImGui::GetCursorScreenPos().x), ImGui::GetCursorScreenPos().y));
    return same;
}

// ---- heads and text ----
// A section's head: its title with a line to the row's end (SeparatorText). A title too long for the row (a narrow
// page) wraps in the text colour above a plain line instead of running past the page's edge (Phase 5c)
inline void Section(const char* title) {
    if (ImGui::CalcTextSize(title, nullptr, true).x + ImGui::GetStyle().SeparatorTextPadding.x * 2.f <= Room()) { ImGui::SeparatorText(title); Probed(__LINE__); return; }
    ImGui::PushTextWrapPos(0.f); ImGui::TextUnformatted(title); ImGui::PopTextWrapPos();
    Probed(__LINE__);
    ImGui::Separator();
}
// A paragraph in the text colour, wrapped at the row's end
inline void Para(const char* text) { ImGui::PushTextWrapPos(0.f); ImGui::TextUnformatted(text); ImGui::PopTextWrapPos(); Probed(__LINE__); }
// A hint or help paragraph in the hint colour (grey), wrapped at the row's end. help: its tooltip
inline void Hint(const char* text, const char* help = nullptr) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushTextWrapPos(0.f); ImGui::TextUnformatted(text); ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    Probed(__LINE__);
    Tip(help);
}
// One line of text at a frame's height (beside buttons), in col (0: the text colour); not wrapped
inline void Label(const char* text, ImU32 col = 0) {
    ImGui::AlignTextToFramePadding();
    if (col) ImGui::PushStyleColor(ImGuiCol_Text, Col4(col));
    ImGui::TextUnformatted(text);
    if (col) ImGui::PopStyleColor();
    Probed(__LINE__);
}

// ---- status marks: a shape as well as a colour, so a state reads without the colour ----
enum { MARK_DOT = 0, MARK_RING = 1, MARK_CROSS = 2 };   // loaded / unsaved: a filled dot; off: a ring; failed: a cross
// The mark at c with radius r on dl (no item)
inline void Mark(ImDrawList* dl, ImVec2 c, float r, ImU32 col, int shape) {
    if (shape == MARK_RING) dl->AddCircle(c, r, col, 0, 1.5f);
    else if (shape == MARK_CROSS) {
        float k = r * 0.9f, t = Mx(1.5f, r * 0.55f);   // (inside the dot's room: the text beside it does not move)
        dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), col, t);
        dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), col, t);
    } else dl->AddCircleFilled(c, r, col);
    ProbedRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), PROBE_MARK, __LINE__, shape, col);
}
inline float MarkTextW(const char* text) { return MarkR() * 2.f + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(text).x; }
// A mark and its word as one piece (a legend, a summary): one line, at a frame's height when framed (beside a button).
// In a flowing row: SameLineIfFits(MarkTextW(text), WideGap()) first
inline void MarkText(int shape, ImU32 col, const char* text, bool framed = false) {
    float r = MarkR(), h = framed ? ImGui::GetFrameHeight() : ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    Mark(ImGui::GetWindowDrawList(), ImVec2(p.x + r, p.y + h * 0.5f), r, col ? col : HintCol(), shape);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(r * 2.f, h));
    ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
    if (framed) ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::EndGroup();
    Probed(__LINE__);
}

// ---- wrapped coloured text ----
// A paragraph of coloured pieces word-wrapped at width w: a log line, a state and its reason. The first row starts at p,
// the rows after it at p.x + hang. A piece with minW is a column: the next one starts at least that far on (its gap
// included); between other pieces a space. A word that doesn't fit the rest of a row but would fit a whole one goes to
// the next row; longer words are cut. dl null: measured only. Returns the height; *maxX the rightmost pixel drawn
struct Span { const char* text; ImU32 col; float minW; };
inline float Spans(ImDrawList* dl, ImVec2 p, float w, float hang, const Span* sp, int n, float* maxX = nullptr) {
    ImFont* f = ImGui::GetFont();
    float fs = ImGui::GetFontSize(), scale = fs / f->FontSize, space = f->GetCharAdvance(' ') * scale;
    float x = p.x, y = p.y, right = p.x + w, rowX = p.x, used = p.x;
    for (int i = 0; i < n; i++) {
        const char* s = sp[i].text; const char* e = s + strlen(s);
        if (i && x > rowX + 0.5f && !(sp[i - 1].minW > 0.f)) x += space;
        float start = x;
        while (s < e) {
            if (x <= rowX + 0.5f) while (s < e && *s == ' ') s++;   // (a row starts without blanks)
            if (s >= e) break;
            float avail = right - x;
            const char* eol = f->CalcWordWrapPositionA(scale, s, e, Mx(avail, 0.f));
            if (x > rowX + 0.5f) {
                bool mid = avail <= 0.f || (eol < e && *eol != ' ' && eol[-1] != ' ' && !strchr(".,;!?\"", eol[-1]));
                if (mid) {
                    const char* we = s; while (we < e && *we != ' ') we++;
                    if (avail <= 0.f || f->CalcTextSizeA(fs, FLT_MAX, 0.f, s, we).x <= right - (p.x + hang)) { y += fs; x = rowX = p.x + hang; continue; }
                }
            }
            if (eol == s) eol = s + 1;   // (not one letter fits: one anyway, so it goes on)
            float tw = f->CalcTextSizeA(fs, FLT_MAX, 0.f, s, eol).x;
            if (dl) dl->AddText(f, fs, ImVec2(x, y), sp[i].col, s, eol);
            x += tw; used = Mx(used, x);
            s = eol;
            if (s < e) { y += fs; x = rowX = p.x + hang; }
        }
        if (sp[i].minW > 0.f) x = Mx(x, start + sp[i].minW);
    }
    if (maxX) *maxX = used;
    return y + fs - p.y;
}
// A state with its reason: a mark, the state's word in its colour, the text after it, wrapped at the row's end; the
// rows after the first start under the word (a failed mod's "Not loaded: <reason>"). An item as high as the text
inline void StateLine(int shape, ImU32 col, const char* word, const char* text) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = Room(), lh = ImGui::GetTextLineHeight(), r = MarkR(), lead = r * 2.f + ImGui::GetStyle().ItemInnerSpacing.x;
    Span sp[2] = {{word, col, 0.f}, {text, ImGui::GetColorU32(ImGuiCol_Text), 0.f}};
    float maxX, h = Spans(nullptr, ImVec2(p.x + lead, p.y), w - lead, 0.f, sp, 2, &maxX);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Mark(dl, ImVec2(p.x + r, p.y + lh * 0.5f), r, col, shape);
    Spans(dl, ImVec2(p.x + lead, p.y), w - lead, 0.f, sp, 2);
    ImGui::Dummy(ImVec2(maxX - p.x, h));
    Probed(__LINE__);
}

// ---- rows: label | control ----
struct Rows { float labelW; };
// The label column of a block of rows (call it where the rows start: it measures the room there): the widest of the
// labels + 1 em, at most LABEL_MAX of the room
inline Rows LabelColumn(const char* const* labels, int n) {
    float w = 0.f;
    for (int i = 0; i < n; i++) w = Mx(w, ImGui::CalcTextSize(labels[i], nullptr, true).x);
    return Rows{Mn(w + Em(), Room() * LABEL_MAX)};
}
// A row's label in the label column (in WARN while its value is not saved; wrapped inside the column when longer; help:
// its tooltip), then the cursor for the control: on the same line at the column's end when at least minW (0:
// CONTROL_MIN_EM) is left there, else below the label at the row's full width (narrow). The control takes the rest of
// the row (a kit control leaves its reset button's room). Returns true when the control went below
inline bool Row(const Rows& r, const char* label, const char* help = nullptr, float minW = 0.f, bool unsaved = false) {
    if (minW <= 0.f) minW = CONTROL_MIN_EM * Em();
    float x0 = ImGui::GetCursorPosX(), room = Room();
    bool below = room - r.labelW < minW;
    ImGui::AlignTextToFramePadding();
    if (unsaved) ImGui::PushStyleColor(ImGuiCol_Text, Col4(WARN));
    ImGui::PushTextWrapPos(below ? 0.f : x0 + r.labelW - ImGui::GetStyle().ItemSpacing.x);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    if (unsaved) ImGui::PopStyleColor();
    Probed(__LINE__);
    Tip(help);
    if (!below) ImGui::SameLine(x0 + r.labelW);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return below;
}

// ---- controls (each: the control, its tooltip, its reset when def is given; the width: w, or the rest of the row
// without the reset's room). They return true when the value changed, by the control or by its reset ----
inline void ResetGlyph(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col) {   // a three-quarter circle with an arrow head at its start
    const float PI = 3.14159265f;
    ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    float r = Mn(b.x - a.x, b.y - a.y) * 0.3f, th = Mx(1.f, r * 0.22f);
    dl->PathArcTo(c, r * 0.8f, PI * 0.75f, PI * 2.25f, 16);
    dl->PathStroke(col, 0, th);
    ImVec2 e(c.x + cosf(PI * 0.75f) * r * 0.8f, c.y + sinf(PI * 0.75f) * r * 0.8f);
    dl->AddTriangleFilled(ImVec2(e.x - r * 0.45f, e.y - r * 0.1f), ImVec2(e.x + r * 0.35f, e.y - r * 0.25f), ImVec2(e.x - r * 0.05f, e.y + r * 0.5f), col);
}
// The reset button of the control just drawn, right after it: greyed while the value is the default; tooltip "Back to
// default (<what>)", or "<lead> (<what>)" when it goes back to something else than a default (lead: "Back to the
// action group's value"). Its ID: "##rst" under the control's ID (pushed and popped here). Returns true when pressed
// (the caller sets the default)
inline bool Reset(bool atDefault, const char* what = nullptr, const char* lead = nullptr) {
    if (!lead || !lead[0]) lead = "Back to default";
    ImGuiID id = ImGui::GetItemID();
    ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::PushID(static_cast<int>(id));
    if (atDefault) ImGui::BeginDisabled();
    bool hit = ImGui::Button("##rst", ImVec2(ResetW(), ImGui::GetFrameHeight()));
    ResetGlyph(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(ImGuiCol_Text));
    Probed(__LINE__);
    if (atDefault) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || ImGui::IsItemFocused()) {   // (one text kept: the item's under the pointer)
        if (what && what[0]) snprintf(tipText, sizeof tipText, "%s (%s)", lead, what); else snprintf(tipText, sizeof tipText, "%s", lead);
        Tip(tipText);
    }
    ImGui::PopID();
    return hit && !atDefault;
}
inline void ControlW(float w, bool reset) { ImGui::SetNextItemWidth(w > 0.f ? w - (reset ? ResetSpace() : 0.f) : -(reset ? ResetSpace() : FLT_MIN)); }
// A tick box (no text; its label is the row's)
inline bool Tick(const char* id, bool* v, const char* help = nullptr, const bool* def = nullptr) {
    bool ch = ImGui::Checkbox(id, v);
    Probed(__LINE__);
    Tip(help);
    if (def && Reset(*v == *def, *def ? "on" : "off")) { *v = *def; ch = true; }
    return ch;
}
// A choice of names: a closed box with the chosen one, as wide as the room (w, or the rest of the row) without its
// reset. Give it at least ChoiceW (+ ResetSpace with a reset): in less room (a narrow table cell) it keeps to that room
// and the chosen name is cut inside the box (the list that opens shows them whole), so neither the box nor its reset
// runs past the cell (Phase 5c; it reached past before)
inline bool Choice(const char* id, int* v, const char* const* names, int n, const char* help = nullptr, const int* def = nullptr, float w = 0.f) {
    float room = (w > 0.f ? w : Room()) - (def ? ResetSpace() : 0.f);
    ImGui::SetNextItemWidth(Mx(room, ImGui::GetFrameHeight() * 2.f));
    bool ch = ImGui::Combo(id, v, names, n);
    Probed(__LINE__);
    Tip(help);
    if (def && Reset(*v == *def, *def >= 0 && *def < n ? names[*def] : nullptr)) { *v = *def; ch = true; }
    return ch;
}
// The same from ImGui's zero-separated list ("Off\0On\0", at most 16 names)
inline bool ChoiceZ(const char* id, int* v, const char* zeroList, const char* help = nullptr, const int* def = nullptr, float w = 0.f) {
    const char* names[16]; int n = 0;
    for (const char* c = zeroList; *c && n < 16; c += strlen(c) + 1) names[n++] = c;
    return Choice(id, v, names, n, help, def, w);
}
inline float ChoiceZW(const char* zeroList) {
    const char* names[16]; int n = 0;
    for (const char* c = zeroList; *c && n < 16; c += strlen(c) + 1) names[n++] = c;
    return ChoiceW(names, n);
}
// A slider with its value in it (fmt: "%.2f s", "%.0f %%"); Ctrl + click types a value
inline bool SliderF(const char* id, float* v, float lo, float hi, const char* fmt, const char* help = nullptr, const float* def = nullptr,
                    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp, float w = 0.f) {
    ControlW(w, def != nullptr);
    bool ch = ImGui::SliderFloat(id, v, lo, hi, fmt, flags);
    Probed(__LINE__);
    Tip(help);
    if (def) {
        char t[48]; snprintf(t, sizeof t, fmt, static_cast<double>(*def));
        if (Reset(fabsf(*v - *def) <= 1e-5f * (1.f + fabsf(*def)), t)) { *v = *def; ch = true; }
    }
    return ch;
}
inline bool SliderI(const char* id, int* v, int lo, int hi, const char* fmt, const char* help = nullptr, const int* def = nullptr,
                    ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp, float w = 0.f) {
    ControlW(w, def != nullptr);
    bool ch = ImGui::SliderInt(id, v, lo, hi, fmt, flags);
    Probed(__LINE__);
    Tip(help);
    if (def) {
        char t[48]; snprintf(t, sizeof t, fmt, *def);
        if (Reset(*v == *def, t)) { *v = *def; ch = true; }
    }
    return ch;
}
// A button with its tooltip (w 0: as wide as its text). Returns true when pressed
inline bool Button(const char* label, const char* help = nullptr, float w = 0.f) {
    bool hit = ImGui::Button(label, ImVec2(w, 0.f));
    Probed(__LINE__);
    Tip(help);
    return hit;
}
// A button that asks first: label; pressed, the question in WARN (wrapped) with `yes` and Cancel under it, and the
// pad's focus on Cancel (when the pad or the keys are in use). state: the caller's int, 0 at the start (set it to 0 to
// take the question back, e.g. when the menu opens). Its question's buttons are under the ID `label` (pushed here).
// Returns true when `yes` was pressed
inline bool Confirm(const char* label, const char* question, int* state, const char* yes = "Yes", const char* help = nullptr) {
    if (!*state) {
        if (Button(label, help)) *state = 1;
        return false;
    }
    bool done = false;
    ImGui::PushID(label);
    ImGui::PushStyleColor(ImGuiCol_Text, Col4(WARN));
    ImGui::PushTextWrapPos(0.f); ImGui::TextUnformatted(question); ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    Probed(__LINE__);
    if (Button(yes)) { done = true; *state = 0; }
    SameLineIfFits(ButtonW("Cancel"));
    if (*state == 1) { if (ImGui::GetIO().NavVisible) ImGui::SetKeyboardFocusHere(); *state = 2; }
    if (Button("Cancel")) *state = 0;
    ImGui::PopID();
    return done;
}

// ---- tools on a line (Phase 5c): small buttons (Rename, Remove, a reset) at the right end of a line as wide as the
// row (a tree line drawn with ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_AllowOverlap: the whole line opens
// it), on top of that line. Where they would cover the line's text (a narrow page) they go under the line, at the
// right end of the row. The probe reports them as the line's tools: they may lie on the line, never on its text nor on
// each other, and stay inside the page. The pad reaches them with Right from the line (on a closed tree line the first
// Right opens it, as ImGui does). Use, right after the line:
//   hsk::LineTools lt; hsk::BeginLineTools(lt, label, hsk::ToolW("Rename") + hsk::ToolGap() + hsk::ToolResetW());
//   if (hsk::LineTool(lt, "Rename", help)) ...;   if (hsk::LineToolReset(lt, atDefault, help)) ...;
// (each tool after the first goes beside the one before it). The kit pushes no ID: give each line's tools their own
// scope (PushID) when several lines draw the same tools ----
struct LineTools { unsigned line; ImVec2 a, b; bool below, first; };
inline float ToolW(const char* label) { return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.f; }   // a small button
inline float ToolResetW() { return Em(); }                                       // the small reset square
inline float ToolGap() { return ImGui::GetStyle().ItemSpacing.x; }               // between two tools
// After the line (ImGui's last item): its text (textX: where the text starts after the line's left edge; < 0: a tree
// line's arrow and gap) and the tools' total width (their widths and the gaps between them). Places the cursor for the
// first tool
inline void BeginLineTools(LineTools& t, const char* text, float toolsW, float textX = -1.f) {
    const ImGuiStyle& st = ImGui::GetStyle();
    t.line = ImGui::GetItemID(); t.a = ImGui::GetItemRectMin(); t.b = ImGui::GetItemRectMax(); t.first = true;
    if (textX < 0.f) textX = ImGui::GetTreeNodeToLabelSpacing();
    float tx0 = t.a.x + textX, tx1 = tx0 + ImGui::CalcTextSize(text, nullptr, true).x;
    float x = t.b.x - st.FramePadding.x - toolsW;
    t.below = tx1 + st.ItemSpacing.x > x;
    if (const ProbeHook* p = ProbeOn())
        if (p->magic == PROBE_MAGIC2 && p->lineText) p->lineText(p->user, t.line, tx0, t.a.y, tx1, t.b.y, "hsml_kit.hpp", __LINE__);
    if (!t.below) ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(Mx(x, t.a.x), t.below ? t.b.y : t.a.y + (t.b.y - t.a.y - Em()) * 0.5f));
}
inline void ToolProbed(const LineTools& t, int line) {
    const ProbeHook* p = ProbeOn();
    if (p && p->magic == PROBE_MAGIC2 && p->tool) p->tool(p->user, t.line, "hsml_kit.hpp", line);
    else Probed(line);
}
// One tool: a small button (label), its tooltip. Returns true when pressed
inline bool LineTool(LineTools& t, const char* label, const char* help = nullptr) {
    if (!t.first) ImGui::SameLine(0.f, ToolGap());
    t.first = false;
    bool hit = ImGui::SmallButton(label);
    ToolProbed(t, __LINE__);
    Tip(help);
    return hit;
}
// The line's reset: the reset arrow in a small square, greyed while there is nothing to reset. Returns true when pressed
inline bool LineToolReset(LineTools& t, bool atDefault, const char* help = nullptr) {
    if (!t.first) ImGui::SameLine(0.f, ToolGap());
    t.first = false;
    if (atDefault) ImGui::BeginDisabled();
    bool hit = ImGui::Button("##rst", ImVec2(ToolResetW(), ToolResetW()));
    ResetGlyph(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(ImGuiCol_Text));
    ToolProbed(t, __LINE__);
    if (atDefault) ImGui::EndDisabled();
    Tip(help);
    return hit && !atDefault;
}

// ---- tabs: a strip that scrolls (arrows at its ends) when the tabs don't fit; the pad steps them with ZL / ZR ----
inline bool BeginTabs(const char* id) { return ImGui::BeginTabBar(id, ImGuiTabBarFlags_FittingPolicyScroll); }
// one tab: true while it is the one shown (then EndTab after its content). select: show it from this frame on
inline bool Tab(const char* label, bool select = false) {
    bool open = ImGui::BeginTabItem(label, nullptr, select ? ImGuiTabItemFlags_SetSelected : 0);
    Probed(__LINE__);
    return open;
}
inline void EndTab() { ImGui::EndTabItem(); }
inline void EndTabs() { ImGui::EndTabBar(); }
// ZL / ZR pressed this frame: -1 / +1 (the page then selects the tab before / after the one shown), else 0
inline int TabStep() { return ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false); }

// ---- the help box: the help text of the item under the mouse or the pad's focus, under a page (with helpTo) ----
// A child "help" HelpBoxH() high, no pad stop: text, or `none` (grey) when there is none
inline void HelpBox(const char* text, const char* none = "Point at a setting to see what it does.") {
    ImGui::BeginChild("help", ImVec2(0.f, HelpBoxH()), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
    if (text && text[0]) Para(text); else Hint(none);
    ImGui::EndChild();
}

// ---- bindings: what starts an action. Wide: a table, one line per action, columns Buttons | Trigger | Time (| PC key)
// under their heads. Narrow: a block per action, its name on a line of its own, then each part on its own line after
// its head in grey (the heads in one column, as wide as the widest head). Narrow means: under NARROW_EM letters of
// room, or whenever the columns don't get their least widths (Phase 5c: one rule for every binding table; long trigger
// names or a long recording text make a table narrow sooner). Per action: BindCell(b, 0) + BindAction, BindCell(b, 1)
// + BindSet, BindCell(b, 2) + Choice(trigger), BindCell(b, 3) + SliderF(time), and with a PC key BindCell(b, 4) +
// BindSet ----
constexpr const char* TRIGGER_NAMES[3] = {"Tap", "Double tap", "Hold"};   // one press; two within the time; held for the time
constexpr const char* BIND_HEADS[5] = {"", "Buttons", "Trigger", "Time", "PC key"};
constexpr float BIND_TIME_EM = 6.f;      // the Time slider's least width (its reset beside it)
struct Binds { bool narrow, key; float nameW, keyW, headW; const char* const* helps; };
// What a buttons / key cell needs: the slot (slot wide) with Set, X and the reset after it; recording, recW of text
// with Cancel after it
inline float BindCellW(float slot, float recW = 0.f) {
    float sp = ImGui::GetStyle().ItemSpacing.x;
    return Mx(slot + sp + ButtonW("Set") + sp + ButtonW("X") + ResetSpace(), recW + sp + ButtonW("Cancel"));
}
// The table (ID id). key: a PC key column. nameW / keyW: the widest text the buttons and the key cells show (Set and X
// then line up; narrow: one width for both). helps: 5 tooltips for the heads (or null). actions / nActions: the actions'
// names (the first column's width). recW: the widest text the buttons cell shows while recording (BindSet's recText;
// the key cell's: count it in keyW). trig / nTrig: the widest list of trigger names a row's choice shows
inline bool BeginBinds(Binds& b, const char* id, bool key, float nameW, float keyW, const char* const* helps = nullptr,
                       const char* const* actions = nullptr, int nActions = 0, float recW = 0.f,
                       const char* const* trig = TRIGGER_NAMES, int nTrig = 3) {
    const ImGuiStyle& st = ImGui::GetStyle();
    b.key = key; b.helps = helps;
    b.nameW = Mx(nameW, ImGui::CalcTextSize("ZL + R3").x); b.keyW = Mx(keyW, ImGui::CalcTextSize("none").x);
    float actW = 0.f;
    for (int i = 0; i < nActions; i++) actW = Mx(actW, ImGui::CalcTextSize(actions[i], nullptr, true).x);
    // the wide table's columns: fixed widths for the action, the buttons and the key; the trigger and the time share
    // the rest by their least widths (a choice box as wide as its longest name; BIND_TIME_EM letters), each + its reset
    float setW = BindCellW(b.nameW, recW), keyCellW = BindCellW(b.keyW);
    float trigW = ChoiceW(trig, nTrig) + ResetSpace(), timeW = BIND_TIME_EM * Em() + ResetSpace();
    int cols = key ? 5 : 4;
    float least = actW + setW + trigW + timeW + (key ? keyCellW : 0.f) + st.CellPadding.x * 2.f * static_cast<float>(cols - 1);
    b.narrow = Narrow() || Room() < least;
    b.headW = 0.f;
    if (b.narrow) {   // (one column: the name line, then head | part lines; one slot width for both cells)
        b.nameW = b.keyW = Mx(Mx(b.nameW, b.keyW), recW);
        for (int c = 1; c < (key ? 5 : 4); c++) b.headW = Mx(b.headW, ImGui::CalcTextSize(BIND_HEADS[c]).x);
        b.headW += Em() + st.ItemSpacing.x;
        if (!ImGui::BeginTable(id, 1, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings, ImVec2(Room(), 0.f))) return false;
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }
    if (!ImGui::BeginTable(id, cols, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings, ImVec2(Room(), 0.f))) return false;
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, actW);   // (0: as wide as the names drawn)
    ImGui::TableSetupColumn(BIND_HEADS[1], ImGuiTableColumnFlags_WidthFixed, setW);
    ImGui::TableSetupColumn(BIND_HEADS[2], ImGuiTableColumnFlags_WidthStretch, trigW);
    ImGui::TableSetupColumn(BIND_HEADS[3], ImGuiTableColumnFlags_WidthStretch, timeW);
    if (key) ImGui::TableSetupColumn(BIND_HEADS[4], ImGuiTableColumnFlags_WidthFixed, keyCellW);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // (the heads are no stop for the pad: Down goes straight into the rows)
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int c = 0; c < cols; c++) { ImGui::TableNextColumn(); ImGui::TableHeader(BIND_HEADS[c]); if (c && helps) Tip(helps[c]); }
    ImGui::PopItemFlag();
    return true;
}
inline void EndBinds() { ImGui::EndTable(); }
// Into part c (0 the action's name, 1 buttons, 2 trigger, 3 time, 4 PC key) of the action being drawn
inline void BindCell(const Binds& b, int c) {
    if (!b.narrow) { if (!c) ImGui::TableNextRow(); ImGui::TableNextColumn(); return; }
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    if (!c) return;
    float x0 = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::SetCursorPosX(x0 + Em());
    ImGui::TextDisabled("%s", BIND_HEADS[c]);
    Probed(__LINE__);
    if (b.helps) Tip(b.helps[c]);
    ImGui::SameLine(x0 + b.headW);
}
// The action's name (cell 0; WARN while not saved)
inline void BindAction(const char* name, const char* help = nullptr, bool unsaved = false) { Label(name, unsaved ? WARN : 0); Tip(help); }
enum { BIND_NONE = 0, BIND_SET = 1, BIND_CANCEL = 2, BIND_CLEAR = 3, BIND_RESET = 4 };
// The buttons cell (c 1) or the PC key cell (c 4): what it is set to (recording: recText in WARN) in a slot as wide as
// the widest, then Set (Cancel while recording), X (none; greyed when there is nothing to clear) and the reset (greyed
// at the default, defText in its tooltip); X and the reset hide while recording, and so does Cancel when the host
// can't stop a recording (canCancel false: the next press ends it). A recording text longer than the slot ("Press, let
// go (6 s)") gets Cancel right after it (BeginBinds' recW keeps the room for it; a narrower cell wraps the text and puts
// Cancel under it). IDs under the cell's number (pushed here): "Set", "Cancel", "X". Returns what was pressed (BIND_*)
inline int BindSet(const Binds& b, int c, const char* shown, bool recording, const char* recText, bool canClear, bool atDefault,
                   const char* defText = nullptr, const char* setHelp = nullptr, bool canCancel = true) {
    int r = BIND_NONE;
    ImGui::PushID(c);
    float x0 = ImGui::GetCursorPosX(), slot = c == 4 ? b.keyW : b.nameW;
    if (recording) {
        bool inSlot = ImGui::CalcTextSize(recText).x <= slot;
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, Col4(WARN));
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextUnformatted(recText);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        Probed(__LINE__);
        if (canCancel) {
            if (inSlot) { ImGui::SameLine(); ImGui::SetCursorPosX(x0 + slot + ImGui::GetStyle().ItemSpacing.x); }
            else SameLineIfFits(ButtonW("Cancel"));
            if (Button("Cancel", "Stops recording; it stays as it was.")) r = BIND_CANCEL;
        }
    } else {
        Label(shown);
        ImGui::SameLine();
        ImGui::SetCursorPosX(x0 + slot + ImGui::GetStyle().ItemSpacing.x);
        if (Button("Set", setHelp)) r = BIND_SET;
        ImGui::SameLine();
        if (!canClear) ImGui::BeginDisabled();
        if (Button("X", "None for this action.") && canClear) r = BIND_CLEAR;
        if (!canClear) ImGui::EndDisabled();
        if (Reset(atDefault, defText)) r = BIND_RESET;
    }
    ImGui::PopID();
    return r;
}

}  // namespace hsk

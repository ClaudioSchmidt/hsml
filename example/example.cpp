// HSML example mod: the smallest useful one. Detours Link's update (Switch main+0x2c215e0 = Hookshot's f_82c415e0,
// x0 = his actor) and logs his actor address and position every few seconds to <Hookshot>\hsml-example.log.
// It also registers a page in the shared menu (sdk/hsml_menu.hpp), drawn with the menu kit (sdk/hsml_kit.hpp): every
// pattern of the kit once, so an author can copy a page that fits every Menu size and window size.
// Build: sh build.sh -> out/hsml-example.dll; install as <Hookshot>\mods\HSML Example\hsml\hsml-example.dll
// (with example/mod.txt beside the hsml\ folder: the name and version the menu's list shows).
// Linux (sh build.sh linux -> out/linux/hsml-example.so, into ...\hsml\ the same way): the same source; the only
// Windows name it uses is VK_ESCAPE (the menu's keys are Windows virtual keys on every system)
#ifdef _WIN32
#include <windows.h>
#else
#define VK_ESCAPE 0x1B
#endif
#include <cstdio>
#include "imgui.h"
#include "hsml_mod.hpp"
#include "hsml_menu.hpp"
#include "hsml_kit.hpp"

namespace {

const u64 F_LINK = HS_MAIN + 0x2c215e0;
GuestFn o_link;   // what to go on with: the original, or another mod's detour on the same function

// The settings. g_set works now; Save copies it to g_saved (a real mod writes its settings file there)
struct Settings {
    bool log = true;           // log his position
    float every = 5.f;         // seconds between two lines
    int decimals = 1;          // of the position
    int shows = 0;             // 0 position, 1 position and actor
    u64 buttons = 0;           // "Log now" on the pad: npad bits, one or two buttons; 0 = none
    int trigger = 1;           // 0 tap, 1 double tap, 2 hold (hsk::TRIGGER_NAMES)
    float time = 0.5f;         // s: a double tap's most time between the presses, a hold's time
    int key = 0;               // "Log now" on the keyboard: a virtual key, 0 = none
};
const Settings DEF;
Settings g_set, g_saved;
const char* const SHOWS[2] = {"Position", "Position and actor"};
volatile float g_pos[3];
volatile u64 g_actor;
u64 g_last;
volatile bool g_logNow;        // the binding fired: one line at Link's next update

void LogLine(uintptr_t actor, const float* pos) {
    char p[96]; int d = g_set.decimals;
    snprintf(p, sizeof p, "%.*f %.*f %.*f", d, static_cast<double>(pos[0]), d, static_cast<double>(pos[1]), d, static_cast<double>(pos[2]));
    if (g_set.shows == 1) HsLog("Link's update: actor %lx, position %s", actor, p);
    else HsLog("Link's position %s", p);
}

// ---- the binding "Log now": one or two pad buttons (tap, double tap or hold) or a PC key. Pads and keys come from the
// menu's input call (HsmlMenuExtra::input; pads on the game thread, keys on the window thread) ----
volatile int g_rec;            // recording: 1 the buttons (first until the pad is let go), 2 armed, 3 the key
u64 g_recMask, g_held;
u64 g_event, g_holdAt;         // ticks: the last press of the buttons (double tap), the hold's start (0 none)
const char* PadName(int bit) {
    static const char* const n[16] = {"A", "B", "X", "Y", "L3", "R3", "L", "R", "ZL", "ZR", "Plus", "Minus", "D-pad Left", "D-pad Up", "D-pad Right", "D-pad Down"};
    return bit >= 0 && bit < 16 ? n[bit] : "?";
}
void MaskText(u64 m, char* out, int cap) {
    int n = 0; out[0] = 0;
    for (int k = 0; k < 16; k++) if ((m >> k) & 1) n += snprintf(out + n, static_cast<size_t>(cap - n), "%s%s", n ? " + " : "", PadName(k));
    if (!n) snprintf(out, static_cast<size_t>(cap), "none");
}
int Input(void*, int kind, int a, int b) {
    if (kind == HSML_IN_PAD) {
        u64 held = (static_cast<u64>(static_cast<u32>(b)) << 32 | static_cast<u32>(a)) & 0xffff;
        if (g_rec == 1) { if (!held) { g_rec = 2; g_recMask = 0; } return 1; }
        if (g_rec == 2) {
            for (int k = 0; k < 16; k++) if ((held >> k) & 1 && __builtin_popcountll(g_recMask) < 2) g_recMask |= 1ull << k;
            if (!held && g_recMask) { g_set.buttons = g_recMask; g_rec = 0; }
            return 1;   // (the menu does not act on these presses)
        }
        u64 m = g_set.buttons, now = Ticks();
        bool on = m && (held & m) == m, was = m && (g_held & m) == m;
        g_held = held;
        if (!on) { g_holdAt = 0; return 0; }
        if (was) return 0;
        u64 room = static_cast<u64>(g_set.time * static_cast<float>(TickFreq()));
        if (g_set.trigger == 0) g_logNow = true;
        else if (g_set.trigger == 1) { if (g_event && now - g_event <= room) { g_logNow = true; g_event = 0; } else g_event = now; }
        else g_holdAt = now;   // (Link's update sees how long)
        return 0;
    }
    if (kind == HSML_IN_KEY_DOWN && g_rec == 3) { g_set.key = a == VK_ESCAPE ? 0 : a; g_rec = 0; return 1; }
    if (kind == HSML_IN_KEY_DOWN && a && a == g_set.key && !HsmlMenuIsOpen()) { g_logNow = true; return 1; }
    return 0;
}

u64 D_link(Ctx* c, u64 a, u64 b, u64 d) {
    uintptr_t actor = c->x[0];                   // guest registers at entry: the arguments
    const float* pos = P<float>(actor + 0x31c);  // guest memory (P / Rd): his physics position
    if (pos) { g_actor = actor; g_pos[0] = pos[0]; g_pos[1] = pos[1]; g_pos[2] = pos[2]; }
    if (g_holdAt && Ticks() - g_holdAt >= static_cast<u64>(g_set.time * static_cast<float>(TickFreq()))) { g_holdAt = 0; g_logNow = true; }
    if (pos && (g_logNow || (g_set.log && Ticks() - g_last > static_cast<u64>(g_set.every * static_cast<float>(TickFreq()))))) {
        g_last = Ticks(); g_logNow = false;
        LogLine(actor, pos);
    }
    return o_link(c, a, b, d);
}

// ---- the page: plain Dear ImGui calls and the kit's patterns; the menu's window, its head (the mod's name, Save,
// Info) and Save's unsaved mark are already there ----
const char* g_help;            // the help box's text (the kit's Tip writes it while an item is hovered or focused)
int g_tab, g_goTab = -1;       // the tab shown; a tab to show (ZL / ZR)
int g_resetAsk;                // "All back to default" asks first (hsk::Confirm)

void TabLog() {
    // one label column for the tab's rows (call it where the rows start)
    static const char* const LABELS[] = {"Log position", "Every", "Decimals", "Shows"};
    const hsk::Rows rows = hsk::LabelColumn(LABELS, 4);
    hsk::Section("Log");
    // a tick row: label (yellow while not saved), tick box, reset (greyed at the default)
    const char* hL = "Writes Link's position to hsml-example.log every few seconds.";
    hsk::Row(rows, "Log position", hL, 0.f, g_set.log != g_saved.log);
    hsk::Tick("##log", &g_set.log, hL, &DEF.log);
    // a time row: a slider with its value
    const char* hE = "Seconds between two lines.";
    hsk::Row(rows, "Every", hE, 0.f, g_set.every != g_saved.every);
    hsk::SliderF("##every", &g_set.every, 0.5f, 30.f, "%.1f s", hE, &DEF.every);
    // a number row
    const char* hD = "Digits after the point.";
    hsk::Row(rows, "Decimals", hD, 0.f, g_set.decimals != g_saved.decimals);
    hsk::SliderI("##decimals", &g_set.decimals, 0, 3, "%d", hD, &DEF.decimals);
    // a choice row (its control never narrower than its longest choice: the row stacks before that)
    const char* hS = "What a line holds.";
    hsk::Row(rows, "Shows", hS, hsk::ChoiceW(SHOWS, 2), g_set.shows != g_saved.shows);
    hsk::Choice("##shows", &g_set.shows, SHOWS, 2, hS, &DEF.shows);

    hsk::Section("Now");
    // a state with its mark (shape and colour) and a text that wraps under its word
    char t[96];
    if (g_actor) {
        snprintf(t, sizeof t, "at %.1f  %.1f  %.1f", static_cast<double>(g_pos[0]), static_cast<double>(g_pos[1]), static_cast<double>(g_pos[2]));
        hsk::StateLine(hsk::MARK_DOT, hsk::GOOD, "Link:", t);
    } else hsk::StateLine(hsk::MARK_RING, hsk::HintCol(), "Link:", "his update has not run yet (no save loaded).");
    // a hint paragraph
    hsk::Hint("A change works at once. Save (at the top) keeps it; a yellow label is not saved yet.");
    // a row of buttons that wraps when the page is narrow; a button that asks first
    if (hsk::Button("Log now", "One line now, whatever the settings say.")) g_logNow = true;
    hsk::SameLineIfFits(hsk::ButtonW("All back to default"));
    if (hsk::Confirm("All back to default", "Every setting of this page back to its default?", &g_resetAsk, "Yes", "Every setting back to default (asks first). Save afterwards to keep it."))
        g_set = DEF;
}

void TabControls() {
    // a binding table: wide one line per action under the heads Buttons | Trigger | Time | PC key; narrow a block
    static const char* const HELP[5] = {"", "Press Set, then one button or two together, then let go. X: none.",
                                        "Tap: one press. Double tap: two presses within the time. Hold: held for the time.",
                                        "Double tap: the most time between the presses. Hold: how long to hold.",
                                        "Press Set, then the key (Esc: none). X: none."};
    char bt[64], dbt[64], kt[32], dkt[32];
    MaskText(g_set.buttons, bt, sizeof bt); MaskText(DEF.buttons, dbt, sizeof dbt);
    if (g_set.key) snprintf(kt, sizeof kt, "key %d", g_set.key); else snprintf(kt, sizeof kt, "none");
    snprintf(dkt, sizeof dkt, "none");
    // (the actions' names and the longest recording text: the table goes to blocks when its columns don't fit)
    static const char* const ACTIONS[1] = {"Log now"};
    hsk::Binds b;
    if (!hsk::BeginBinds(b, "binds", true, ImGui::CalcTextSize(bt).x, ImGui::CalcTextSize("press a key").x, HELP, ACTIONS, 1, ImGui::CalcTextSize("press, let go").x)) return;
    bool unsaved = g_set.buttons != g_saved.buttons || g_set.trigger != g_saved.trigger || g_set.time != g_saved.time || g_set.key != g_saved.key;
    hsk::BindCell(b, 0); hsk::BindAction(ACTIONS[0], "One line now, in play.", unsaved);
    hsk::BindCell(b, 1);
    switch (hsk::BindSet(b, 1, bt, g_rec == 1 || g_rec == 2, "press, let go", g_set.buttons != 0, g_set.buttons == DEF.buttons, dbt, HELP[1])) {
        case hsk::BIND_SET: g_recMask = 0; g_rec = 1; break;
        case hsk::BIND_CANCEL: g_rec = 0; break;
        case hsk::BIND_CLEAR: g_set.buttons = 0; break;
        case hsk::BIND_RESET: g_set.buttons = DEF.buttons; break;
    }
    hsk::BindCell(b, 2);
    hsk::Choice("##trigger", &g_set.trigger, hsk::TRIGGER_NAMES, 3, HELP[2], &DEF.trigger);
    hsk::BindCell(b, 3);
    ImGui::BeginDisabled(g_set.trigger == 0);   // (a tap has no time)
    hsk::SliderF("##time", &g_set.time, 0.2f, 2.f, "%.2f s", HELP[3], &DEF.time);
    ImGui::EndDisabled();
    hsk::BindCell(b, 4);
    switch (hsk::BindSet(b, 4, kt, g_rec == 3, "press a key", g_set.key != 0, g_set.key == DEF.key, dkt, HELP[4])) {
        case hsk::BIND_SET: g_rec = 3; break;
        case hsk::BIND_CANCEL: g_rec = 0; break;
        case hsk::BIND_CLEAR: g_set.key = 0; break;
        case hsk::BIND_RESET: g_set.key = DEF.key; break;
    }
    hsk::EndBinds();
    ImGui::Spacing();
    hsk::Hint("The menu itself opens with its own binding (HSML Settings, Controls).");
}

void Page(void*) {
    // tabs (ZL / ZR step them), a body that scrolls, and a help box under it with the text of the row under the
    // pointer or the pad's focus (each Tip writes it there)
    hsk::helpTo = &g_help;
    const char* help = g_help; g_help = nullptr;   // (last frame's)
    if (int step = hsk::TabStep()) g_goTab = (g_tab + step + 2) % 2;
    float foot = hsk::HelpBoxH() + ImGui::GetStyle().ItemSpacing.y * 2.f;
    if (hsk::BeginTabs("tabs")) {
        static const char* const TABS[2] = {"Log", "Controls"};
        for (int i = 0; i < 2; i++) {
            if (!hsk::Tab(TABS[i], g_goTab == i)) continue;
            g_tab = i;
            ImGui::BeginChild("body", ImVec2(0.f, -foot), ImGuiChildFlags_NavFlattened);
            if (i == 0) TabLog(); else TabControls();
            ImGui::EndChild();
            hsk::EndTab();
        }
        hsk::EndTabs();
    }
    g_goTab = -1;
    ImGui::Separator();
    hsk::HelpBox(help);
}
bool Same(const Settings& a, const Settings& b) {
    return a.log == b.log && a.every == b.every && a.decimals == b.decimals && a.shows == b.shows && a.buttons == b.buttons && a.trigger == b.trigger
        && a.time == b.time && a.key == b.key;
}
int Dirty(void*) { return !Same(g_set, g_saved); }
void Save(void*) {
    g_saved = g_set;
    HsLog("settings saved: log %d, every %.1f s, decimals %d, shows %d, buttons %lx, trigger %d, time %.2f s, key %d", g_set.log, static_cast<double>(g_set.every),
          g_set.decimals, g_set.shows, g_set.buttons, g_set.trigger, static_cast<double>(g_set.time), g_set.key);
}

}  // namespace

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "hsml-example", "hsml-example.log")) return 0;
    HsLog("hsml-example from %s", modDir);
    g_saved = g_set;
    static const HsmlMenuExtra extra = {nullptr, nullptr, Input};
    HsLog("menu page: %s", HsmlMenuRegister(api, "hsml-example", Page, Dirty, Save, nullptr, &extra) ? "registered" : "no shared menu here");
    o_link = HookGuest("link", F_LINK, reinterpret_cast<void*>(D_link));
    return o_link ? 1 : 0;   // 0: hsml.log lists the mod as not installed
}

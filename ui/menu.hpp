// hsml-ui: the shared menu itself. Dear ImGui calls only, no platform code, so every host shows the same window:
// ui.cpp (PC: a Vulkan layer in hsml-ui.dll), preview.cpp (offline PNGs through the CPU painter) and later the
// Switch host. A mod rail on the left (in or out), the selected mod's info or its registered page on the right,
// HSML's own page (size and controls) as the first entry. The rail toggles: in = no side bar, the mods as a strip of
// names in the top line.
#pragma once
#include <cstdint>
#include "../hsml.h"

namespace hsui {

enum { MOD_OFF = 0, MOD_RUNNING = 1, MOD_FAILED = 2, MOD_LOADING = 3 };
// What opens the menu on the pad (user, 2026-11-24): one button or two together (a mask of npad bits, at most two), and
// how: a tap, a double tap (the second within openTime) or a hold (for openTime). Two buttons count as together when
// the second goes down within CHORD_ROOM of the first. hsml.txt of before (open_pad: 2 R3 twice, 3 L3 twice, 4 L3 + R3,
// 0 none; 1, 5 and 6 were Plus / Minus gestures) is read into these
enum { TRIG_TAP = 0, TRIG_DOUBLE = 1, TRIG_HOLD = 2 };
constexpr double CHORD_ROOM = 0.5;
const char* PadButtonName(int bit);                 // npad bit 0..15: "A", "R3", "Minus", "D-pad Up", ...
void OpenGestureText(char* out, int cap);           // "R3, double tap, 0.80 s" (for a log line)
void StartPadCapture();                             // the next button(s) pressed on the pad become the open buttons
bool PadCapturing();

struct Settings {
    int menuSize = 150;         // %, 75..300 (user 2026-11-26 evening: 150 again; 160 for a few hours)
    int openKey = 0x2d;         // PC: virtual key that opens / closes the menu (2.0.2, user: Insert; was Home), 0 = none
    int openButtons = 1 << 5;   // R3
    int openTrigger = TRIG_DOUBLE;
    int openTime = 800;         // ms: a double tap's most time between the presses, a hold's time
    int railIn = 0;             // 1 = no side bar: the mods are a strip of names in the top line
    int padLog = 0;             // Log detail: 1 = verbose, the host logs every change of the pad's buttons (log_detail;
                                // a settings file's older pad_log = 1 reads as verbose)
    int passInput = 0;          // 1 = the game keeps the pads while the menu is open; the mouse (Switch: touch) works the menu.
                                // PC, either way: the keyboard plays the game while the menu is open (ui_vk.cpp KbmPlays)
    int winW = 0, winH = 0;     // the window as the user dragged it: the page's width (without the side list) and the
                                // window's height, in pixels at Menu size 100 %; 0 = the default (768 x 534)
    int railW = 0;              // the side list's width as dragged, in pixels at Menu size 100 %; 0 = the default (210)
    int remember = 1;           // 1 = the menu opens where it was left; 0 = at its own settings page
    int startNotice = 1;        // PC: 1 = when a mod did not load, a line on the game's picture for 6 s at start
    int textSharp = 0;          // PC (Host::sharpText): 1 = the text from a Windows font built at the menu's own size; 0 = Classic
};
extern Settings g_set;

// One line of a host's log, as the Log page reads it: the fields of HsmlLogLine (loader/core_ui.h, the PC core's ring),
// declared here because the Switch builds take menu.hpp without loader/
struct LogLine {
    uint64_t seq;        // 1, 2, 3, ...: one per line, never reused; a first line above after + 1: older ones were pushed out
    int level;           // HSML_LOG_INFO / _WARNING / _ERROR
    uint32_t ms;         // local time of day in ms
    const char* mod;     // "hsml", "hsml-ui", a mod's name
    const char* text;    // without the time, level and mod
};

struct Host {
    bool pc;                                        // keyboard and mouse: the open key row, key hints
    bool panel;                                     // the window fills ImGui's display (CPU painted: Switch, preview)
    void (*Log)(const char* text);
    void (*Save)();                                 // keep the settings (SettingsWrite) where this host keeps them
    void (*KeyName)(int vk, char* out, int cap);    // pc
    void (*CaptureKey)();                           // pc: the next key pressed becomes the open key
    int (*Capturing)();
    // a mod's images (<mod folder>\banner.png / .jpg, banner2 ..): ImageCount = how many; Image: true = image `index`
    // is there, w x h its size; tex its texture for ImGui (ImTextureID as a 64-bit number), 0 when this host can't
    // draw images (then its fitted outline shows). Only the image on screen is asked for
    // On / Off: the mods to turn on or off at the next game start, as "off = <folder>" / "on = <folder>" lines (the
    // core carries them out before it loads the mods); an empty text: none. May be null: no On / Off in this host
    void (*OnOff)(const char* text);
    int (*ImageCount)(const char* dir);
    bool (*Image)(const char* dir, int index, unsigned long long* tex, int* w, int* h);
    // What players call the menu where it is not HSML's (Switch: no loader there, every mod carries the menu). brand:
    // the top line, the About line and the settings file's first line ("Mod Menu"); brandShort: the menu's own entry
    // in the mod list ("Menu"). Null: "HSML"
    const char* brand;
    const char* brandShort;
    bool touch;                                     // a touch screen works the menu (Switch): the pads can be left to the game
    // a link's address in the default browser (PC); only http:// and https:// addresses come here. Null: links are
    // shown, not opened (Switch: the address shows when the pointer rests on one)
    bool (*OpenUrl)(const char* url);
    // HSML 2.1 (all may be null):
    // The Log page's lines: the shape and contract of HsmlCoreUi::LogRead (loader/core_ui.h): calls `line` for each line
    // with seq > after, oldest first (the pointers only valid during that call; never log from it), returns the newest
    // seq (line may be null: only that). The menu calls it every frame while the Log page shows, from the thread that
    // draws the menu. Null: the page says there is no log on this platform
    uint64_t (*LogRead)(uint64_t after, void (*line)(void* user, const LogLine* l), void* user);
    bool (*CopyText)(const char* text);             // PC: the text to the clipboard (the Log page's Copy). Null: no Copy
    bool (*ShowLogFile)();                          // PC: the log file in the file manager (a fixed path of the host). Null: no button
    // PC: a mod's folder in the file manager; dir is the folder as the core reported it (ModSeen), never a path from
    // mod.txt. Null: the info's Folder row is plain text
    bool (*OpenFolder)(const char* dir);
    // PC: the host can build the menu's font from a system font at the menu's own size ("Text: Sharp"): it does so
    // when Settings::textSharp is on, before Style, and says how big through FontScale
    bool sharpText;
};

void Init(const Host& host, const char* release, const char* port);
void SettingsParse(const char* text);
int SettingsWrite(char* out, int cap);              // "key = value" lines; returns the length

// The mods as the core finds them: once as MOD_LOADING before the mod's HsmlInit and again with the result; a mod
// that is off once. meta = the text of <mod folder>\mod.txt or null. MOD_FAILED right after MOD_LOADING drops the
// page the mod registered in its HsmlInit. reason: with MOD_FAILED, why it did not load (the core's plain words, HSML
// 2.1 on; null from an older core): its info shows it
void ModSeen(const char* folder, const char* dir, const char* meta, int state, const char* reason = nullptr);
// A mod's page (HsmlApi::MenuRegister). folder = the mod folder being loaded, null when called outside HsmlInit.
int Register(const char* folder, const char* mod, const HsmlMenuPage* page);
void OpenPage(const char* mod);                     // any thread: the next frame shows this mod's page
bool ShowsPage(const char* mod);                    // this mod's settings page is the one shown
void Select(int index, int view);                   // index -1 = HSML's own page; view 0 = info, 1 = the mod's page
int ModCount();
int Shown(int* index);                              // which entry shows (-1 = HSML's own page); also in *index
int ShownView();                                    // 0 = its info, 1 = its settings page
bool ShownHasPage();
int ShownImage(int* count);                         // the shown mod's image on screen (0 = the first) and how many it has
bool EnabledBox(float* x, float* y);                // the info's Enabled box as last drawn: its centre; false = not shown
bool ImageArrow(int which, float* x, float* y);     // the info's image arrows as last drawn (0 "<", 1 ">"): the centre; false = not shown
bool FocusInList();                                 // the pad's focus is on an entry of the mod list or its info icon (as of the last frame)
bool FocusOnInfoIcon();                             // ... on an entry's info icon
bool FocusOnToggle();                               // ... on the side list's toggle button (<< / >>)
bool Splitter(float* x, float* y);                  // the edge between the side list and the page as last drawn: its centre
bool LinkAt(int which, float* x, float* y);         // the shown info's links as last drawn (0 = the first): the centre
bool ReasonShown(float* y0, float* y1);             // the shown info's "Not loaded" line as last drawn: its top and bottom
bool FolderLink(float* x, float* y);                // the shown info's Folder link as last drawn (a host with OpenFolder): its centre
bool OpenLink(const char* url);                     // through the host, http:// and https:// only; false = refused or no host call

void Style(float scale, bool painted);              // ImGui's style for the menu; between two frames
// The host built the font atlas at k times the menu's base size (Sharp text: k = the Menu size, so the text is drawn
// 1:1); Style then scales the text by scale / k. 1 = the built-in 13 px font, scaled (the default)
void FontScale(float k);
// A host whose screen is smaller than the menu is made for (Switch: under 1080 rows) passes Style Menu size x k and
// gives k here, so the menu's own measures shrink with it. 1 = none (the default)
void ScreenScale(float k);
void FeedPad(unsigned long long buttons, float lx, float ly);   // npad bits + left stick as ImGui's gamepad keys
bool PadGesture(unsigned long long buttons, double seconds);    // the open gesture: true once when it completes
void Opened();                                      // the menu was just opened: focus goes to the list
bool Folded();                                      // the window is folded to its title bar (its arrow): the game has the controller
bool TakeClose();                                   // true once after the title bar's X: the host closes the menu
void Build();                                       // one frame of the window, between NewFrame and Render
// the mods' optional parts (HsmlMenuPage in ../hsml.h)
bool OverlayWanted();                               // a mod has something to draw on the game's picture now
void Overlays();                                    // ... drawn: between NewFrame and Render, menu open or not
int Input(int kind, int a, int b);                  // HSML_IN_* to the mods' pages; 1 = a mod used it

// The start notice (PC): when a mod did not load, one line on the game's picture for 6 s ("1 mod did not load: open the
// menu, Log"), only while the menu is closed, never again once it went or the menu was opened. No window: it takes no
// input. The host draws it like the overlays (between NewFrame and Render) while NoticeWanted()
int FailedCount();                                  // mods the core did not load
bool NoticeWanted();
void Notice();
void NoticeRestart();                               // (the preview: as at the game's start again)

// Log page (HSML Settings > Log): Select(-1, VIEW_LOG) shows it
enum { VIEW_INFO = 0, VIEW_PAGE = 1, VIEW_LOG = 2 };
// for the preview's checks: the newest line follows (not scrolled up); the lines shown as last drawn (first / last
// seq, how many), the "newer lines" bar; the filter (warnings and errors only, one mod or "" = all)
bool LogFollows();
int LogShown(uint64_t* first, uint64_t* last, bool* newerBar);
void LogFilter(bool warnOnly, const char* mod);
int LogCopy(char* out, int cap);                    // the lines the filter shows as plain text (hsml.log's format); the length

// Layout probe (sh build.sh ui-check): every item of the menu's own pages as drawn, with the clip rect around it, so
// the preview can check for text cut off at an edge, items on top of each other and controls the pad can't reach.
// count is reset by the caller. Null: off (the hosts). The items of the kit (sdk/hsml_kit.hpp) report here too, also
// when a mod's page draws them from its own DLL: SetProbe and FocusProbed point ImGui's io.UserData at the kit's
// ProbeHook (the hosts never call them, so there it stays null). src / line: where the item was drawn ("menu.cpp",
// "hsml_kit.hpp": the kit function's line)
// PROBE_LINETEXT: the text of a line with tools on it (id: the line's item); owner: an item that is a tool of the line
// with that item ID (the kit's LineTools: it may lie on that line, never on its text); openable: a tree line (A or Right
// opens it)
enum { PROBE_ITEM = 0, PROBE_NAV = 1, PROBE_TEXT = 2, PROBE_MARK = 3, PROBE_NOTICE = 4, PROBE_AREA = 5, PROBE_LINETEXT = 6 };
struct ProbeItem { float x0, y0, x1, y1, clip0, clip1; unsigned window, id; int line, kind, shape; unsigned col; const char* src; unsigned owner; bool openable; };
void SetProbe(ProbeItem* items, int cap, int* count);
void FocusProbed(unsigned id);                      // the pad's focus onto that probed item when it is drawn next

}  // namespace hsui

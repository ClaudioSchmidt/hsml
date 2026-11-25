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
    int menuSize = 150;         // %, 75..300
    int openKey = 0x2d;         // PC: virtual key that opens / closes the menu (2.0.2, user: Insert; was Home), 0 = none
    int openButtons = 1 << 5;   // R3
    int openTrigger = TRIG_DOUBLE;
    int openTime = 800;         // ms: a double tap's most time between the presses, a hold's time
    int railIn = 0;             // 1 = no side bar: the mods are a strip of names in the top line
    int padLog = 0;             // 1 = the host logs every change of the pad's buttons
    int passInput = 0;          // 1 = the game keeps the pads while the menu is open; the mouse and keyboard (Switch: touch) work the menu
    int winW = 0, winH = 0;     // the window as the user dragged it: the page's width (without the side list) and the
                                // window's height, in pixels at Menu size 100 %; 0 = the default (768 x 667)
    int railW = 0;              // the side list's width as dragged, in pixels at Menu size 100 %; 0 = the default (210)
    int remember = 1;           // 1 = the menu opens where it was left; 0 = at its own settings page
};
extern Settings g_set;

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
};

void Init(const Host& host, const char* release, const char* port);
void SettingsParse(const char* text);
int SettingsWrite(char* out, int cap);              // "key = value" lines; returns the length

// The mods as the core finds them: once as MOD_LOADING before the mod's HsmlInit and again with the result; a mod
// that is off once. meta = the text of <mod folder>\mod.txt or null.
void ModSeen(const char* folder, const char* dir, const char* meta, int state);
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
bool OpenLink(const char* url);                     // through the host, http:// and https:// only; false = refused or no host call

void Style(float scale, bool painted);              // ImGui's style for the menu; between two frames
// A host whose screen is smaller than the menu is made for (Switch: under 1080 rows) passes Style Menu size x k and
// gives k here, so the menu's own measures shrink with it. 1 = none (the default)
void ScreenScale(float k);
void FeedPad(unsigned long long buttons, float lx, float ly);   // npad bits + left stick as ImGui's gamepad keys
bool PadGesture(unsigned long long buttons, double seconds);    // the open gesture: true once when it completes
void Opened();                                      // the menu was just opened: focus goes to the list
void Build();                                       // one frame of the window, between NewFrame and Render
// the mods' optional parts (HsmlMenuPage in ../hsml.h)
bool OverlayWanted();                               // a mod has something to draw on the game's picture now
void Overlays();                                    // ... drawn: between NewFrame and Render, menu open or not
int Input(int kind, int a, int b);                  // HSML_IN_* to the mods' pages; 1 = a mod used it

}  // namespace hsui

// HSML example mod for Switch / emulator: the smallest client of HSML's Mod Menu (HSML 2.1). One settings page (a tick
// box and a slider), saved to its own text file on the SD card, and a line in the log. It carries no menu: the HSML
// module (HSML\exefs\subsdk3) hosts it and shows this page in its list; without HSML the mod logs one line and runs on
// from its settings file. Copy this folder to start a Switch mod (README.md); a real mod adds its game hooks to exl_main.
// Build: sh example/switch/build.sh -> out/switch/HSML Example/exefs/subsdk4
#include "lib.hpp"
#include "nn/fs.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "imgui.h"
#include "hsml_menu.hpp"

namespace nn::fs { Result MountSdCard(char const* mount); }   // not declared in exlaunch's nn/fs.hpp

// ---- what the Mod Menu shows for this mod, and where its log lines go (hsml switch/client/hsml_client.inc) ----
#define HSML_NX_LOG(...) Logging.Log(__VA_ARGS__)   // exlaunch's log: the emulator's log window and file
#define HSML_NX_TAG "[hsml_example]"
#define HSML_NX_NAME "HSML Example"
#define HSML_NX_VERSION "2.1.0"
#define HSML_NX_AUTHOR "ClaudioSchmidt"
#define HSML_NX_ABOUT "The smallest Switch mod with a page in HSML's Mod Menu: a tick box and a slider, saved to its own file."
#define HSML_NX_META "license = MIT\n"
#include "hsml_client.inc"   // after lib.hpp and nn/fs.hpp; brings nx_fs.hpp (hsnx::ReadText / WriteAt / MakeDir)

namespace {

// The settings file. No nn::fs call that can fail while the game starts (a failing one ends it): hsnx:: looks each
// part of a path up in its folder first. The SD card gets a mount name of this module's own
const char* const DIR = "hsmlex:/OoT-Mods";
const char* const FILE_PATH = "hsmlex:/OoT-Mods/hsml_example.txt";
bool g_sd;   // the SD card is mounted

struct Settings { bool log = true; int value = 5; };
Settings g_set, g_saved;   // what works now / what is in the file
const HsmlApi* g_api;

int Key(const char* text, const char* key, int fallback) {   // "key = <number>" anywhere in the text
    const char* p = strstr(text, key);
    if (!p) return fallback;
    p += strlen(key);
    while (*p == ' ' || *p == '=') p++;
    return atoi(p);
}
void Load() {
    g_sd = nn::fs::MountSdCard("hsmlex") == 0 || nn::fs::MountSdCardForDebug("hsmlex") == 0;
    static char text[512];
    if (g_sd && hsnx::ReadText(FILE_PATH, text, sizeof text) >= 0) {
        g_set.log = Key(text, "log", 1) != 0;
        g_set.value = Key(text, "value", 5);
        if (g_set.value < 1 || g_set.value > 30) g_set.value = 5;
    }
    g_saved = g_set;
    HSML_NX_LOG(HSML_NX_TAG " settings: log %d, value %d (%s)", g_set.log, g_set.value, g_sd ? "SD card" : "no SD card: defaults");
}

// the page: plain Dear ImGui calls inside the menu's window (its header and Save button are the menu's)
void Page(void*) {
    ImGui::SeparatorText("Example");
    ImGui::Checkbox("Write a log line on Save", &g_set.log);
    ImGui::SliderInt("Value", &g_set.value, 1, 30);
    ImGui::TextDisabled("Saved to sdmc:/OoT-Mods/hsml_example.txt");
}
int Dirty(void*) { return g_set.log != g_saved.log || g_set.value != g_saved.value; }   // 1: the menu marks unsaved changes
void Save(void*) {
    char text[128];
    int n = snprintf(text, sizeof text, "# HSML Example settings\nlog = %d\nvalue = %d\n", g_set.log ? 1 : 0, g_set.value);
    bool ok = false;
    if (g_sd) { hsnx::MakeDir(DIR); ok = hsnx::WriteAt(FILE_PATH, text, static_cast<size_t>(n)); }
    if (ok) g_saved = g_set;
    char line[96];
    snprintf(line, sizeof line, "settings %s (value %d)", ok ? "saved" : "not saved: no SD card", g_set.value);
    // through the api: this mod's log and, with HSML, the menu's Log page
    if (g_set.log || !ok) g_api->LogLevel("hsml-example", ok ? HSML_LOG_INFO : HSML_LOG_WARNING, line);
}

}  // namespace

extern "C" void exl_main(void*, void*) {
    exl::hook::Initialize();   // (a real mod installs its game hooks after this)
    Load();
    g_api = HsmlNxInstall();   // finds HSML's module; without it: one log line, and every menu call answers 0
    bool page = HsmlMenuRegister(g_api, "hsml-example", Page, Dirty, Save);
    HSML_NX_LOG(HSML_NX_TAG " started; settings page %s", page ? "in the Mod Menu" : "not registered (no Mod Menu)");
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}

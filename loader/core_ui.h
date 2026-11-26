// HSML core <-> hsml-ui.dll, inside one HSML release (both DLLs ship together and are replaced together): not part of
// the mod API (hsml.h), may change in any release. The core hands this struct to the ui's optional export
//     extern "C" __declspec(dllexport) void HsmlUiCore(const HsmlCoreUi* core);
// once, before HsmlUiStart. The struct lives as long as the process.
#pragma once
#include <stdint.h>

typedef struct HsmlLogLine {
    uint64_t seq;        // 1, 2, 3, ...: one per line, never reused, never smaller than an earlier line's
    int level;           // HSML_LOG_INFO / _WARNING / _ERROR (hsml.h)
    uint32_t ms;         // local time of day in ms (as the file's hh:mm:ss.mmm)
    const char* mod;     // "hsml", "hsml-ui", a mod's name
    const char* text;    // without the time, level and mod
} HsmlLogLine;

typedef struct HsmlCoreUi {
    uint32_t size;       // sizeof(HsmlCoreUi) of the core
    // The log's newest lines (a 64 KB ring: older ones are pushed out). Calls `line` for each line with seq > after,
    // oldest first, and returns the newest seq so far (0: none yet): pass it as `after` next time to get only what is
    // new. A first line's seq above after + 1 means lines were pushed out before they were read. Any thread. `line`
    // runs while the core holds the log's lock: copy what it needs and return; never log from it. The pointers in
    // HsmlLogLine are valid only during that call. `line` may be 0 (only the newest seq is wanted).
    uint64_t (*LogRead)(uint64_t after, void (*line)(void* user, const HsmlLogLine* l), void* user);
} HsmlCoreUi;

// A mod's state as the core reports it, per DLL of a mod folder: OFF (folder starts with _ or -) once; LOADING before
// its HsmlInit and then RUNNING or FAILED (FAILED right after LOADING: the page it registered goes); FAILED alone: the
// DLL did not load, or the mod was skipped before loading (mod.txt: requires, depends, conflicts, a cycle, a doubled id).
enum { HSML_UI_MOD_OFF = 0, HSML_UI_MOD_RUNNING = 1, HSML_UI_MOD_FAILED = 2, HSML_UI_MOD_LOADING = 3 };
// The menu's exports for it. A core calls HsmlUiModStatus when the menu has it (HSML 2.1 on), else HsmlUiMod (which
// every menu keeps, for the cores before it):
//     extern "C" __declspec(dllexport) void HsmlUiModStatus(const char* folder, const char* dir, int state, const char* reason);
//     extern "C" __declspec(dllexport) void HsmlUiMod(const char* folder, const char* dir, int state);
// folder: the mod folder's name as it is (with its _ when off); dir: its full path (mod.txt is read from there).
// reason: with FAILED, why it did not load, in plain words for a player ("needs HSML 9.0 or newer; this is 2.1.0");
// may be 0, and is 0 for the other states. Only valid during the call.

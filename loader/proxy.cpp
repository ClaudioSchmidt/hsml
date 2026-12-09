// HSML proxy: a DLL with the name of a system DLL the port imports, placed where the port's exe loads it from (its own
// folder), so Windows loads it at start. Built once per name (HSML_PROXY_NAME, with <name>_fwd.S, <name>.def and
// <name>_names.inc from gen_fwd.py <name>; entry_stub.S for all):
//   mfplat.dll    the default: every port imports it, no other mod tool uses the name (game folder and bin\)
//   winmm.dll, dbghelp.dll   spares, built but not shipped (OptiScaler and ASI loaders use these names)
//   dwmapi.dll    ReKarina (its exe imports no mfplat; ordinal-only exports kept at their numbers), game folder only
// Where release/pack.py puts each: loader/proxies.txt.
// It passes every export on to System32\<name>.dll and loads the loader core, <game>\hsml\hsml.dll (or hsml.dll beside
// itself), which runs once per process however many proxies load. Without the core it only forwards.
// When: not inside DllMain (under the loader lock, where LoadLibrary and threads are off limits) but at the exe's entry
// point. DllMain puts a 14-byte jmp over the entry point; the jmp leads to entry_stub.S, which puts the 14 bytes back,
// loads the core (it loads the menu and the mods) and goes on into the entry point with every register as Windows
// passed it. The bytes are put back, not moved, so any entry code works. Where the entry point can't be patched, or
// the proxy was loaded later by LoadLibrary (the entry point has run), the core starts inside DllMain, as in HSML 2.0.
#include <windows.h>
#include <cstdio>
#include <cstring>

#ifndef HSML_PROXY_NAME
#error "build with -DHSML_PROXY_NAME=<system dll name without .dll>"
#endif
#define HSML_STR2(x) #x
#define HSML_STR(x) HSML_STR2(x)
#define HSML_WSTR2(x) L## #x
#define HSML_WSTR(x) HSML_WSTR2(x)

extern "C" void* hsml_fwd_slots[];
static const char* const kFwdNames[] = {
#include HSML_NAMES_INC   // "<name>_names.inc", set by build.sh
};

extern "C" {
void hsml_entry_stub();       // entry_stub.S
void hsml_entry_c();          // called by the stub
void* hsml_entry_to;          // the stub goes on there: the entry point
}

namespace {

unsigned long long Missing() { SetLastError(ERROR_PROC_NOT_FOUND); return 0; }   // export the system DLL lacks: fails cleanly

void Forward() {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    wcscpy(path + n, L"\\" HSML_WSTR(HSML_PROXY_NAME) L".dll");
    HMODULE real = LoadLibraryW(path);
    for (size_t i = 0; i < sizeof kFwdNames / sizeof *kFwdNames; i++) {
        void* p = real ? reinterpret_cast<void*>(GetProcAddress(real, kFwdNames[i])) : nullptr;
        hsml_fwd_slots[i] = p ? p : reinterpret_cast<void*>(Missing);
    }
}

void StartCore(HINSTANCE self, const char* how) {
    char exe[MAX_PATH], game[MAX_PATH], core[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    char* sl = strrchr(exe, '\\');
    if (!sl) return;
    strcpy(game, exe); game[sl - exe] = 0;
    char* s = strrchr(game, '\\');
    if (s && !_stricmp(s + 1, "bin")) *s = 0;
    snprintf(core, sizeof core, "%s\\hsml\\hsml.dll", game);
    HMODULE m = LoadLibraryExA(core, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) {   // (development: hsml.dll beside the proxy)
        GetModuleFileNameA(self, core, MAX_PATH);
        if (char* p = strrchr(core, '\\')) strcpy(p + 1, "hsml.dll");
        m = LoadLibraryExA(core, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    auto from = m ? reinterpret_cast<int (*)(const char*, const char*)>(GetProcAddress(m, "HsmlCoreStartFrom")) : nullptr;
    if (from) { from(HSML_STR(HSML_PROXY_NAME) ".dll", how); return; }
    auto start = m ? reinterpret_cast<int (*)(const char*)>(GetProcAddress(m, "HsmlCoreStart")) : nullptr;   // a 2.0 core
    if (start) { start(HSML_STR(HSML_PROXY_NAME) ".dll"); return; }
    // No core: say so where the user looks, but only in a game folder with mods (not in every exe that loads us)
    char mods[MAX_PATH], log[MAX_PATH];
    snprintf(mods, sizeof mods, "%s\\mods", game);
    if (GetFileAttributesA(mods) == INVALID_FILE_ATTRIBUTES) return;
    snprintf(log, sizeof log, "%s\\hsml.log", game);
    if (FILE* f = fopen(log, "w")) {
        fprintf(f, "HSML: %s loaded in %s, but %s\\hsml\\hsml.dll is %s: no mods loaded. Extract the whole HSML zip into %s.\n",
                HSML_STR(HSML_PROXY_NAME) ".dll", exe, game, m ? "not a HSML 1.3+ core" : "missing", game);
        fclose(f);
    }
}

HINSTANCE g_self;
unsigned char* g_entry;          // the exe's entry point while our jmp is on it
unsigned char g_saved[14];       // its own first 14 bytes
DWORD g_entryProt;               // its page protection before (the bytes stay writable until they are back)

// DllMain: a 14-byte `jmp [rip+0]; <hsml_entry_stub>` over the exe's entry point. The page stays writable until the
// stub has put the bytes back, so putting them back can't fail. 0 = done; else why not (a Windows error code, or -1)
long PatchEntry() {
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return -1;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || !nt->OptionalHeader.AddressOfEntryPoint) return -1;
    unsigned char* entry = base + nt->OptionalHeader.AddressOfEntryPoint;
    if (!VirtualProtect(entry, sizeof g_saved, PAGE_EXECUTE_READWRITE, &g_entryProt)) return static_cast<long>(GetLastError());
    memcpy(g_saved, entry, sizeof g_saved);
    unsigned char jmp[14] = {0xff, 0x25, 0, 0, 0, 0};
    void* to = reinterpret_cast<void*>(hsml_entry_stub);
    memcpy(jmp + 6, &to, 8);
    hsml_entry_to = entry;
    g_entry = entry;
    memcpy(entry, jmp, sizeof jmp);
    FlushInstructionCache(GetCurrentProcess(), entry, sizeof jmp);
    return 0;
}

}  // namespace

// The stub's call, at the entry point: the entry's own bytes back, then the core
extern "C" void hsml_entry_c() {
    memcpy(g_entry, g_saved, sizeof g_saved);
    DWORD was;
    VirtualProtect(g_entry, sizeof g_saved, g_entryProt, &was);
    FlushInstructionCache(GetCurrentProcess(), g_entry, sizeof g_saved);
    StartCore(g_self, "at the exe's entry point");
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        g_self = self;
        Forward();
        // reserved is 0 for LoadLibrary (the process runs already: its entry point won't run again), set for the exe's
        // own imports at process start
        if (!reserved) { StartCore(self, "inside DllMain (loaded by LoadLibrary after the process started)"); return TRUE; }
        long e = PatchEntry();
        if (e) {
            char how[128];
            if (e < 0) snprintf(how, sizeof how, "inside DllMain (the exe's entry point was not found)");
            else snprintf(how, sizeof how, "inside DllMain (entry point not writable, error %ld)", e);
            StartCore(self, how);
        }
    }
    return TRUE;
}

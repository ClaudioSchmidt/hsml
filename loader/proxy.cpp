// HSML proxy: a DLL with the name of a system DLL the port imports, placed where the port's exe loads it from (its own
// folder), so Windows loads it at start. Built once per name (HSML_PROXY_NAME, with <name>_fwd.S, <name>.def and
// <name>_names.inc from gen_fwd.py <name>):
//   mfplat.dll    the default: every port imports it, no other mod tool uses the name (game folder and bin\)
//   winmm.dll, dbghelp.dll   spares, built but not shipped (OptiScaler and ASI loaders use these names)
// Where release/pack.py puts each: loader/proxies.txt.
// It passes every export on to System32\<name>.dll and loads the loader core, <game>\hsml\hsml.dll (or hsml.dll beside
// itself), which runs once per process however many proxies load. Without the core it only forwards.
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

void StartCore(HINSTANCE self) {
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
    auto start = m ? reinterpret_cast<int (*)(const char*)>(GetProcAddress(m, "HsmlCoreStart")) : nullptr;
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

}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        Forward();
        StartCore(self);
    }
    return TRUE;
}

// sh build.sh test-start: a mod that tells whether the loader lock is held, in its DllMain (always: the control that
// the check works) and in its HsmlInit (the point of the test: not, when the core starts at the exe's entry point).
// The check: the PEB's LoaderLock (a CRITICAL_SECTION at PEB+0x110 on x64; the field ntdll's own LdrLockLoaderLock
// takes) is held by this thread when its OwningThread is this thread's id. Undocumented, stable since Windows XP x64.
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include "../../hsml.h"

namespace {
bool LoaderLockHeld() {
    auto* peb = reinterpret_cast<unsigned char*>(__readgsqword(0x60));
    auto* cs = *reinterpret_cast<RTL_CRITICAL_SECTION**>(peb + 0x110);
    return cs && reinterpret_cast<DWORD_PTR>(cs->OwningThread) == GetCurrentThreadId();
}
bool g_inDllMain;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) g_inDllMain = LoaderLockHeld();
    return TRUE;
}

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    char t[160];
    snprintf(t, sizeof t, "dllmain: loader lock held: %s", g_inDllMain ? "yes" : "no");
    api->Log("start-check", t);
    snprintf(t, sizeof t, "init: loader lock held: %s, thread %lu", LoaderLockHeld() ? "yes" : "no", GetCurrentThreadId());
    api->Log("start-check", t);
    if (api->version >= 4 && api->size > offsetof(HsmlApi, LogLevel)) api->LogLevel("start-check", HSML_LOG_WARNING, "a warning through LogLevel");
    return 1;
}

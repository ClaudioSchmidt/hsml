// sh build.sh test-start: a stand-in for a port. Imports one function of mfplat.dll (so the proxy beside it loads as
// the exe starts), and has an f_ symbol in its COFF table (so the core takes it for a port, writes hsml.log and loads
// mods\). Built with -DHOST_DYNAMIC it imports nothing from mfplat and loads the proxy with LoadLibrary in main, as a
// process that loads it late would. main prints whether the mods had started before it ran.
// hos_main_base is data that main sets, as in Longshot (it copies it from its game module's table first thing in
// main): at the exe's entry point it still reads 0; loaded late, by LoadLibrary, it reads the value.
// dynhost.exe --run <exe>: runs <exe> without Windows' crash dialog (for the crash-in-HsmlInit run) and returns its
// exit code.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#ifndef HOST_DYNAMIC
extern "C" __declspec(dllimport) LONGLONG WINAPI MFGetSystemTime(void);   // (mfapi.h; declared here to keep it small)
#endif

extern "C" __attribute__((used, noinline)) int f_80020000(int x) { return x + 1; }   // the "guest function"
extern "C" { __attribute__((used)) volatile uint64_t hos_main_base; }

int main(int argc, char** argv) {
    hos_main_base = 0x80020000;
#ifdef HOST_DYNAMIC
    if (argc > 2 && !strcmp(argv[1], "--run")) {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // (inherited by the child)
        STARTUPINFOA si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
        if (!CreateProcessA(argv[2], nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 255;
        WaitForSingleObject(pi.hProcess, 30000);
        DWORD code = 255; GetExitCodeProcess(pi.hProcess, &code);
        printf("%s exit code %08lx\n", argv[2], code);
        return code == 0 ? 0 : 1;
    }
#endif
    bool before = GetModuleHandleA("start-check.dll") != nullptr;   // the test mod, loaded by the core
#ifdef HOST_DYNAMIC
    char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
    *strrchr(path, '\\') = 0; strcat(path, "\\mfplat.dll");
    HMODULE m = LoadLibraryA(path);
    printf("host (LoadLibrary): mfplat.dll %s, mods started before main: %s, after LoadLibrary: %s\n", m ? "loaded" : "NOT loaded",
           before ? "yes" : "no", GetModuleHandleA("start-check.dll") ? "yes" : "no");
#else
    LONGLONG t = MFGetSystemTime();   // through the proxy's forwarder to System32\mfplat.dll
    printf("host (import): MFGetSystemTime %s, mods started before main: %s\n", t > 0 ? "works" : "FAILED", before ? "yes" : "no");
#endif
    return f_80020000(argc) > 0 ? 0 : 1;
}

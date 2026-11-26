// T10 test mod (never shipped): crashes in its HsmlInit with an access violation (writing address 0x10). hsml.log must
// name it, the exception code and the address before the game ends. Windows' crash dialog is switched off first, so an
// unattended run doesn't leave a window that takes the focus.
// Linux (build.sh linux test-start / test-mods): the same, a SIGSEGV; no dialog to switch off there.
#ifdef _WIN32
#include <windows.h>
#endif
#include <cstdint>
#include "hsml_mod.hpp"

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    api->Log("crash-init", "test mod: about to write to address 0x10 in HsmlInit (T10)");
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    volatile uintptr_t bad = 0x10;   // (through a volatile: a plain null write would become a trap instruction)
    *reinterpret_cast<volatile int*>(bad) = 1;
    return 1;
}

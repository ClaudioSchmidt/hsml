// HSML core, Linux: the import table (shims.hpp). Only what a freestanding DLL needs to start, so far: the last-error
// pair. KERNEL32's names are matched case-insensitively in the DLL part ("kernel32.dll" is "KERNEL32.dll"), as Windows does.
#include "shims.hpp"
#include <strings.h>
#include <cstring>
#include "winabi.hpp"

namespace pe {
namespace {

uint32_t sh_GetLastError() { return get_last_error(); }
uint32_t sh_SetLastError(uint32_t e) { set_last_error(e); return 0; }   // (void on Windows: rax is not read)

struct Shim { const char* dll; const char* name; const void* fn; void* thunk; };
Shim g_shims[] = {
    {"KERNEL32.dll", "GetLastError", reinterpret_cast<const void*>(&sh_GetLastError), nullptr},
    {"KERNEL32.dll", "SetLastError", reinterpret_cast<const void*>(&sh_SetLastError), nullptr},
};

}  // namespace

void* Resolve(const Import& imp, bool& bridgeFail) {
    bridgeFail = false;
    if (imp.byOrdinal) return nullptr;
    for (Shim& s : g_shims) {
        if (strcasecmp(s.dll, imp.dll.c_str()) || strcmp(s.name, imp.name.c_str())) continue;
        if (!s.thunk) s.thunk = make_win_thunk(s.fn);
        if (!s.thunk) bridgeFail = true;
        return s.thunk;
    }
    return nullptr;
}

}  // namespace pe

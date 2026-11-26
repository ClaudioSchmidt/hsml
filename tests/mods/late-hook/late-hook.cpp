// T13 test mod (never shipped): 10 s after start, from its own thread, calls Hook on Link's update. HSML must refuse
// (return 0, one warning line in hsml.log); the result also goes to <game>\hsml-test-late-hook.log.
#ifdef _WIN32
#include <windows.h>
#else
#include "../linux_shim.hpp"   // (Linux, build.sh linux test-mods: the few Windows calls these test mods use)
#endif
#include "hsml_mod.hpp"

namespace {
const u64 F_LINK = HS_MAIN + 0x2c215e0;
const HsmlApi* g_api;
GuestFn o_link;
volatile LONG g_calls;
u64 D_link(Ctx* c, u64 a, u64 b, u64 d) { InterlockedIncrement(&g_calls); return o_link(c, a, b, d); }
DWORD WINAPI Late(void*) {
    Sleep(10000);
    o_link = reinterpret_cast<GuestFn>(g_api->Hook("late-hook", F_LINK, reinterpret_cast<void*>(D_link)));
    HsLog("Hook 10 s after start returned %p (%s)", reinterpret_cast<void*>(o_link), o_link ? "ACCEPTED: wrong" : "refused: as it should");
    for (int i = 1; i <= 8; i++) { Sleep(15000); HsLog("after %d s more: the detour ran %ld times", i * 15, static_cast<long>(g_calls)); }
    return 0;
}
}  // namespace

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "late-hook", "hsml-test-late-hook.log")) return 0;
    g_api = api;
    HsLog("late-hook (test mod, T13) from %s: Hook in 10 s", modDir);
    if (HANDLE t = CreateThread(nullptr, 0, Late, nullptr, 0, nullptr)) CloseHandle(t);
    return 1;
}

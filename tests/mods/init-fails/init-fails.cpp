// T12 test mod (never shipped): hooks Link's update (f_82c415e0, as the example mod), registers a menu page, then
// returns 0 from HsmlInit. HSML must take the hook out of its chain and drop the page: the detour never runs. The DLL
// stays loaded, so a thread here writes the detour's call count to <game>\hsml-test-init-fails.log every 15 s.
#ifdef _WIN32
#include <windows.h>
#else
#include "../linux_shim.hpp"   // (Linux, build.sh linux test-mods: the few Windows calls these test mods use)
#endif
#include "imgui.h"
#include "hsml_mod.hpp"
#include "hsml_menu.hpp"

namespace {
const u64 F_LINK = HS_MAIN + 0x2c215e0;
GuestFn o_link;
volatile LONG g_calls;
u64 D_link(Ctx* c, u64 a, u64 b, u64 d) {
    LONG n = InterlockedIncrement(&g_calls);
    if (n <= 3) HsLog("detour ran (call %ld): HSML should have taken this hook out", static_cast<long>(n));
    return o_link(c, a, b, d);
}
DWORD WINAPI Report(void*) {
    for (int i = 1; i <= 60; i++) { Sleep(15000); HsLog("after %d s: the detour ran %ld times", i * 15, static_cast<long>(g_calls)); }
    return 0;
}
void Page(void*) { ImGui::TextUnformatted("init-fails: this page should not show (the mod returned 0)"); }
}  // namespace

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "init-fails", "hsml-test-init-fails.log")) return 0;
    HsLog("init-fails (test mod, T12) from %s", modDir);
    HsLog("menu page: %s", HsmlMenuRegister(api, "init-fails", Page, nullptr, nullptr) ? "registered" : "no shared menu here");
    o_link = HookGuest("link", F_LINK, reinterpret_cast<void*>(D_link));
    HsLog("Link's update: %s; returning 0 now", o_link ? "hooked" : "NOT hooked");
    if (HANDLE t = CreateThread(nullptr, 0, Report, nullptr, 0, nullptr)) CloseHandle(t);
    return 0;
}

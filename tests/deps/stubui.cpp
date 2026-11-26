// sh build.sh test-deps: a stand-in for hsml-ui.dll that only logs what the core tells it about each mod (state and
// reason, loader/core_ui.h). Built twice: as HSML 2.1's menu (HsmlUiModStatus) and, with -DOLD_MENU, as a menu from
// before it (HsmlUiMod only), which a 2.1 core must still feed.
#include <cstdio>
#include "../../hsml.h"
#ifndef _WIN32   // (Linux, build.sh linux test-deps: hsml/libhsml-ui.so)
#define __declspec(x) __attribute__((visibility("default")))
#endif

static const HsmlApi* g_api;
static void Say(const char* folder, int state, const char* how, const char* reason) {
    char t[700];
    snprintf(t, sizeof t, "%s: state %d (%s)%s%s", folder, state, how, reason ? ": " : "", reason ? reason : "");
    if (g_api) g_api->Log("stub-ui", t);
}
extern "C" {
__declspec(dllexport) int HsmlUiStart(const HsmlApi* api) { g_api = api; return 1; }
__declspec(dllexport) void HsmlUiMod(const char* folder, const char*, int state) { Say(folder, state, "HsmlUiMod", nullptr); }
#ifndef OLD_MENU
__declspec(dllexport) void HsmlUiModStatus(const char* folder, const char*, int state, const char* reason) { Say(folder, state, "HsmlUiModStatus", reason); }
#endif
__declspec(dllexport) int HsmlUiRegister(const char*, const char*, const HsmlMenuPage*) { return 0; }
__declspec(dllexport) void HsmlUiOpenPage(const char*) {}
__declspec(dllexport) int HsmlUiIsOpen(void) { return 0; }
__declspec(dllexport) int HsmlUiTakesPad(void) { return 0; }
}

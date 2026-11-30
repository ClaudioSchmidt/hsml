// sh build.sh linux test-pe: a stand-in for hsml-ui.so whose menu is open and has the pads (HsmlUiIsOpen and
// HsmlUiTakesPad answer 1, which the other stand-in, tests/deps/stubui.cpp, never does), and which says so if its
// HsmlUiRegister or HsmlUiOpenPage is ever called. A .dll mod's menu calls must show those answers for IsOpen and
// TakesPad, and must not reach the other two (they get a pointer the bridge never reads).
#include <cstdio>
#include "../../../hsml.h"

static const HsmlApi* g_api;
extern "C" {
__attribute__((visibility("default"))) int HsmlUiStart(const HsmlApi* api) { g_api = api; return 1; }
__attribute__((visibility("default"))) void HsmlUiMod(const char*, const char*, int) {}
__attribute__((visibility("default"))) int HsmlUiRegister(const char* folder, const char* mod, const HsmlMenuPage*) {
    char t[200]; snprintf(t, sizeof t, "HsmlUiRegister called for %s/%s", folder, mod); g_api->Log("menu-ui", t); return 1;
}
__attribute__((visibility("default"))) void HsmlUiOpenPage(const char* mod) { char t[200]; snprintf(t, sizeof t, "HsmlUiOpenPage called for %s", mod); g_api->Log("menu-ui", t); }
__attribute__((visibility("default"))) int HsmlUiIsOpen(void) { return 1; }
__attribute__((visibility("default"))) int HsmlUiTakesPad(void) { return 1; }
}

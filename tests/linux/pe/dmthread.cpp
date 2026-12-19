// A freestanding mod DLL with NO TLS directory and its own DllMain, for the thread notifications of check.sh: Windows sends
// DLL_THREAD_ATTACH and DLL_THREAD_DETACH to every loaded DLL, TLS or not, unless the DLL called DisableThreadLibraryCalls.
// DllMain counts reasons 2 and 3; HsmlInit starts one thread, waits for it and logs "att=<n> det=<m>".
//   (no define)    leaves the notifications on: expects att=1 det=1
//   NODLLCALLS     calls DisableThreadLibraryCalls at process attach: expects att=0 det=0
#include "hsml.h"

typedef void* H;
extern "C" {
__declspec(dllimport) H CreateThread(void*, unsigned long long, unsigned long (*)(void*), void*, unsigned, unsigned*);
__declspec(dllimport) unsigned WaitForSingleObject(H, unsigned);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) int DisableThreadLibraryCalls(H);
}

static volatile int g_att, g_det;
// a pointer in the data section, so the image has a relocation (the loader refuses a fixed-address image without any)
static const char* volatile g_key = "att=";

extern "C" int __stdcall DllMain(H inst, unsigned reason, void*) {
    if (reason == 1) {
#ifdef NODLLCALLS
        if (!DisableThreadLibraryCalls(inst)) return 0;
#else
        (void)inst;
#endif
    } else if (reason == 2) g_att = g_att + 1;
    else if (reason == 3) g_det = g_det + 1;
    return 1;
}

static unsigned long body(void*) { return 0; }

static char* putn(char* o, int v) { char t[12]; int n = 0; do { t[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v); while (n) *o++ = t[--n]; return o; }

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    H t = CreateThread(nullptr, 0, body, nullptr, 0, nullptr);
    if (t) { WaitForSingleObject(t, 5000); CloseHandle(t); }
    char b[64], *o = b;
    for (const char* s = g_key; *s;) *o++ = *s++;
    o = putn(o, g_att);
    for (const char* s = " det="; *s;) *o++ = *s++;
    o = putn(o, g_det);
    *o = 0;
    api->Log("dmthread", b);
    return 1;
}

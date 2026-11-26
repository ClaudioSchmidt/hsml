// sh build.sh linux test-start: one test mod, copied into three mod folders; what it does depends on the folder's name.
//   a-chain      hooks f_80001000 first (the game's own function behind it): its detour adds 100
//   b-fails      chains in front of a-chain (+10000), then its HsmlInit returns 0: HSML must take that hook out
//   start-check  chains in front of a-chain (+1000); logs whether the exe's static constructors ran before its HsmlInit
//                (they must not), the run's tag (HSML_TEST_RUN), a warning through LogLevel; and from a thread of its
//                own, 0.1 s later, calls Hook again: refused, start-up is over
// So the stand-in's main gets 50 + 100 + 1000 = 1150 when everything works.
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "hsml_mod.hpp"

namespace {
const HsmlApi* g_api;
char g_name[64];
GuestFn g_next;
u64 g_add;
u64 D(Ctx* c, u64 a, u64 b, u64 d) { return g_next(c, a, b, d) + g_add; }
u64 DLate(Ctx* c, u64 a, u64 b, u64 d) { return g_next(c, a, b, d); }
void* Late(void*) {
    usleep(100000);
    void* r = g_api->Hook(g_name, 0x80001000, reinterpret_cast<void*>(DLate));
    g_api->Log(g_name, r ? "late hook: ACCEPTED (wrong)" : "late hook: refused");
    return nullptr;
}
}  // namespace

HSML_EXPORT int HsmlInit(const HsmlApi* api, const char* modDir) {
    g_api = api;
    const char* n = strrchr(modDir, '/') ? strrchr(modDir, '/') + 1 : modDir;
    snprintf(g_name, sizeof g_name, "%s", n);
    char t[200];
    if (!strcmp(g_name, "start-check")) {
        const int* ran = static_cast<const int*>(dlsym(RTLD_DEFAULT, "standin_ctor_ran"));
        snprintf(t, sizeof t, "init: the exe's static constructors ran before HsmlInit: %s", !ran ? "unknown (no standin_ctor_ran)" : *ran ? "yes" : "no");
        api->Log(g_name, t);
        snprintf(t, sizeof t, "run tag: %s", getenv("HSML_TEST_RUN") ? getenv("HSML_TEST_RUN") : "none");
        api->Log(g_name, t);
        if (api->version >= 4 && api->size > offsetof(HsmlApi, LogLevel)) api->LogLevel(g_name, HSML_LOG_WARNING, "a warning through LogLevel");
    }
    g_add = !strcmp(g_name, "a-chain") ? 100 : !strcmp(g_name, "b-fails") ? 10000 : 1000;
    g_next = reinterpret_cast<GuestFn>(api->Hook(g_name, 0x80001000, reinterpret_cast<void*>(D)));
    if (!g_next) { api->Log(g_name, "hook failed"); return 0; }
    if (!strcmp(g_name, "start-check")) { pthread_t th; if (!pthread_create(&th, nullptr, Late, nullptr)) pthread_detach(th); }
    return strcmp(g_name, "b-fails") != 0;
}

// HSML mod runtime, see hsml_mod.hpp.
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include "hsml_mod.hpp"

namespace {
constexpr size_t CTX_SAVE = 0x190;   // x0..x31, flags, v0..v7
const HsmlApi* g_api;
const char* g_mod = "mod";
FILE* g_log;
CRITICAL_SECTION g_logLock;
thread_local InHook* t_scope;
}

bool HsmlModStart(const HsmlApi* api, const char* mod, const char* logName) {
    if (!api || api->version < 1 || api->memBase != HS_MEM || api->mainBase != HS_MAIN) return false;
    g_api = api; g_mod = mod;
    InitializeCriticalSection(&g_logLock);
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\%s", api->gameDir, logName);
    g_log = fopen(path, "w");
    return true;
}
const HsmlApi* HsmlApiGet() { return g_api; }
const char* GameDir() { return g_api ? g_api->gameDir : "."; }
const char* PortName() {   // API v2 field; a v1 loader only ran in Hookshot-style ports, which it didn't tell apart
    return g_api && g_api->version >= 2 && g_api->size > offsetof(HsmlApi, port) && g_api->port ? g_api->port : "unknown";
}

void HsLog(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_logLock);
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    char f2[1024]; size_t j = 0;   // %lx / %lu are 64-bit on the Switch (LP64), long is 32-bit here
    for (size_t i = 0; fmt[i] && j < sizeof f2 - 2; i++) {
        f2[j++] = fmt[i];
        if (fmt[i] == 'l' && i && fmt[i - 1] != 'l' && fmt[i + 1] && strchr("xXudi", fmt[i + 1])) f2[j++] = 'l';
    }
    f2[j] = 0;
    va_list a; va_start(a, fmt); vfprintf(g_log, f2, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

u64 HostOfGuest(u64 guest) { return g_api ? g_api->HostOf(guest) : 0; }
GuestFn HookGuest(const char* what, u64 guest, void* detour) {
    GuestFn f = g_api ? reinterpret_cast<GuestFn>(g_api->Hook(g_mod, guest, detour)) : nullptr;
    if (!f) HsLog("hook %s (f_%llx) failed: see hsml.log", what, static_cast<unsigned long long>(guest));
    return f;
}

InHook::InHook(Ctx* c) {
    InHook* prev = t_scope;
    u64 base = prev && prev->sc.ctx == c ? prev->sc.top : c->sp;   // nested in the same context: below the outer scratch
    sc.ctx = c; sc.top = (base - 0x100) & ~15ull; sc.low = sc.top - 0x4000; sc.prev = reinterpret_cast<HsScope*>(prev);
    t_scope = this;
}
InHook::~InHook() { t_scope = reinterpret_cast<InHook*>(sc.prev); }

GuestRet HsCall(uintptr_t fn, const u64* args, int n) {
    GuestRet r{};
    InHook* sc = t_scope;
    u64 host = HostOfGuest(fn);
    if (!sc || !host || n > 8) {
        static volatile LONG warned;
        if (InterlockedIncrement(&warned) <= 10)
            HsLog("call f_%llx skipped (%s)", static_cast<unsigned long long>(fn), !sc ? "outside a hook" : !host ? "no such function" : "args");
        return r;
    }
    Ctx* c = sc->sc.ctx;
    u8 save[CTX_SAVE];
    memcpy(save, c, CTX_SAVE);
    for (int i = 0; i < n; i++) c->x[i] = args[i];
    c->sp = (sc->sc.top - 0x100) & ~15ull;   // the callee's frames go below our scratch
    reinterpret_cast<GuestFn>(host)(c, 0, 0, 0);
    r.x0 = c->x[0]; r.s[0] = c->S(0); r.s[1] = c->S(1); r.s[2] = c->S(2);
    memcpy(c, save, CTX_SAVE);
    return r;
}
uintptr_t ToGuest(const void* p, size_t n) {
    InHook* sc = t_scope;
    if (!sc) return 0;
    u64 t = (sc->sc.top - n) & ~15ull;
    if (t < sc->sc.low) { HsLog("guest scratch full"); return 0; }
    sc->sc.top = t;
    memcpy(P<u8>(t), p, n);
    return t;
}
void FromGuest(void* p, uintptr_t g, size_t n) { if (g) memcpy(p, P<u8>(g), n); }
u64 Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return static_cast<u64>(t.QuadPart); }
u64 TickFreq() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<u64>(f.QuadPart); }

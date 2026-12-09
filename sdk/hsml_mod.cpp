// HSML mod runtime, see hsml_mod.hpp.
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include "hsml_mod.hpp"

// What differs between Windows and Linux: the log's lock and clock, the tick counter, the path separator
#ifdef _WIN32
#include <windows.h>
namespace {
#define HS_SEP "\\"
#define HS_PATHLEN MAX_PATH
CRITICAL_SECTION g_logLock;
void LockInit() { InitializeCriticalSection(&g_logLock); }
void Lock() { EnterCriticalSection(&g_logLock); }
void Unlock() { LeaveCriticalSection(&g_logLock); }
void Now(unsigned* h, unsigned* m, unsigned* s, unsigned* ms) { SYSTEMTIME t; GetLocalTime(&t); *h = t.wHour; *m = t.wMinute; *s = t.wSecond; *ms = t.wMilliseconds; }
}
u64 Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return static_cast<u64>(t.QuadPart); }
u64 TickFreq() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<u64>(f.QuadPart); }
#else
#include <pthread.h>
#include <time.h>
namespace {
#define HS_SEP "/"
#define HS_PATHLEN 4096
pthread_mutex_t g_logLock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
void LockInit() {}
void Lock() { pthread_mutex_lock(&g_logLock); }
void Unlock() { pthread_mutex_unlock(&g_logLock); }
void Now(unsigned* h, unsigned* m, unsigned* s, unsigned* ms) {
    timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    time_t sec = ts.tv_sec; tm t; localtime_r(&sec, &t);
    *h = static_cast<unsigned>(t.tm_hour); *m = static_cast<unsigned>(t.tm_min); *s = static_cast<unsigned>(t.tm_sec);
    *ms = static_cast<unsigned>(ts.tv_nsec / 1000000);
}
}
u64 Ticks() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return static_cast<u64>(t.tv_sec) * 1000000000ull + static_cast<u64>(t.tv_nsec); }
u64 TickFreq() { return 1000000000ull; }   // (ns: as QueryPerformanceCounter, a count and its rate)
#endif

u64 g_hsMem = HS_MEM, g_hsMain = HS_MAIN;
u32 g_hsCtxSp = 0xf8, g_hsCtxV = 0x110;

namespace {
size_t CtxSave() { return g_hsCtxV + 8 * 16; }   // x0..x31, flags, what the port keeps there, v0..v7
constexpr size_t CTX_SAVE_MAX = 0x280;
const HsmlApi* g_api;
const char* g_mod = "mod";
FILE* g_log;
thread_local InHook* t_scope;
}

// The layout check: since HSML 2.1 the loader reads memBase from the port (hos_guest_base, all four ports have it) and
// mainBase where the port says it (hos_main_base: Triforce only; elsewhere the loader reports 0x80020000 unchecked).
// A loader before 2.1 reports the constants, so there the check passes whatever the port does. 2.1.5: ReKarina's
// layout (guest base 0, main 0x7000000000; its Ctx keeps sp at +0x100, v0.. at +0x200) is taken too; any other stays off
bool HsmlModStart(const HsmlApi* api, const char* mod, const char* logName) {
    if (!api || api->version < 1) return false;
    bool usual = api->memBase == HS_MEM && api->mainBase == HS_MAIN;
    bool rekarina = api->memBase == 0 && api->mainBase == 0x7000000000ull;
    if (!usual && !rekarina) return false;
    g_hsMem = api->memBase; g_hsMain = api->mainBase;
    if (rekarina) { g_hsCtxSp = 0x100; g_hsCtxV = 0x200; }
    g_api = api; g_mod = mod;
    LockInit();
    char path[HS_PATHLEN]; snprintf(path, sizeof path, "%s" HS_SEP "%s", api->gameDir, logName);
    g_log = fopen(path, "w");
    return true;
}
const HsmlApi* HsmlApiGet() { return g_api; }
const char* GameDir() { return g_api ? g_api->gameDir : "."; }
const char* PortName() {   // API v2 field; a v1 loader only ran in Hookshot-style ports, which it didn't tell apart
    return g_api && g_api->version >= 2 && g_api->size > offsetof(HsmlApi, port) && g_api->port ? g_api->port : "unknown";
}

// %lx / %lu / %ld / %li / %lo / %lX are 64-bit on the Switch (LP64), where the mods' shared code comes from, but long
// is 32-bit here: inside a conversion (after %, its flags, width and precision) a single l becomes ll. Plain text is
// copied as it is ("could not write old build %lx" keeps its words)
static void HsFormat64(char* out, size_t cap, const char* fmt) {
    size_t j = 0;
    auto put = [&](char c) { if (j + 1 < cap) out[j++] = c; };
    for (size_t i = 0; fmt[i]; ) {
        if (fmt[i] != '%') { put(fmt[i++]); continue; }
        put(fmt[i++]);
        if (fmt[i] == '%') { put(fmt[i++]); continue; }
        while (fmt[i] && strchr("-+ #0'", fmt[i])) put(fmt[i++]);
        while ((fmt[i] >= '0' && fmt[i] <= '9') || fmt[i] == '*') put(fmt[i++]);
        if (fmt[i] == '.') { put(fmt[i++]); while ((fmt[i] >= '0' && fmt[i] <= '9') || fmt[i] == '*') put(fmt[i++]); }
        if (fmt[i] == 'l' && fmt[i + 1] && fmt[i + 1] != 'l' && strchr("xXudio", fmt[i + 1])) { put('l'); put('l'); i++; }
    }
    out[j] = 0;
}

void HsLog(const char* fmt, ...) {
    if (!g_log) return;
    char f2[1024];
    HsFormat64(f2, sizeof f2, fmt);
    Lock();
    unsigned h, m, s, ms; Now(&h, &m, &s, &ms);
    fprintf(g_log, "%02u:%02u:%02u.%03u ", h, m, s, ms);
    va_list a; va_start(a, fmt); vfprintf(g_log, f2, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    Unlock();
}

#ifdef _WIN32
bool HsGuestReadable(uintptr_t p) {
    struct Reg { u64 lo, hi; };
    static thread_local Reg cache[16];
    static thread_local unsigned next;
    for (auto& r : cache) if (p >= r.lo && p < r.hi) return true;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(p + g_hsMem), &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT || !mbi.Protect || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    u64 lo = reinterpret_cast<u64>(mbi.BaseAddress) - g_hsMem;
    cache[next++ % 16] = {lo, lo + mbi.RegionSize};
    return true;
}
#else
bool HsGuestReadable(uintptr_t) { return true; }   // (Linux ports keep the usual layout: GuestHeapPtr's range check)
#endif

u64 HostOfGuest(u64 guest) { return g_api ? g_api->HostOf(guest) : 0; }
GuestFn HookGuest(const char* what, u64 guest, void* detour) {
    GuestFn f = g_api ? reinterpret_cast<GuestFn>(g_api->Hook(g_mod, guest, detour)) : nullptr;
    if (!f) HsLog("hook %s (f_%llx) failed: see hsml.log", what, static_cast<unsigned long long>(guest));
    return f;
}

InHook::InHook(Ctx* c) {
    InHook* prev = t_scope;
    u64 base = prev && prev->sc.ctx == c ? prev->sc.top : c->SP();   // nested in the same context: below the outer scratch
    sc.ctx = c; sc.top = (base - 0x100) & ~15ull; sc.low = sc.top - 0x4000; sc.prev = reinterpret_cast<HsScope*>(prev);
    t_scope = this;
}
InHook::~InHook() { t_scope = reinterpret_cast<InHook*>(sc.prev); }

GuestRet HsCall(uintptr_t fn, const u64* args, int n) {
    GuestRet r{};
    InHook* sc = t_scope;
    u64 host = HostOfGuest(fn);
    if (!sc || !host || n > 8) {
        static int warned;
        if (__atomic_add_fetch(&warned, 1, __ATOMIC_RELAXED) <= 10)
            HsLog("call f_%llx skipped (%s)", static_cast<unsigned long long>(fn), !sc ? "outside a hook" : !host ? "no such function" : "args");
        return r;
    }
    Ctx* c = sc->sc.ctx;
    u8 save[CTX_SAVE_MAX];
    size_t keep = CtxSave();
    memcpy(save, c, keep);
    for (int i = 0; i < n; i++) c->x[i] = args[i];
    c->SP() = (sc->sc.top - 0x100) & ~15ull;   // the callee's frames go below our scratch
    reinterpret_cast<GuestFn>(host)(c, 0, 0, 0);
    r.x0 = c->x[0]; r.s[0] = c->S(0); r.s[1] = c->S(1); r.s[2] = c->S(2);
    memcpy(c, save, keep);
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

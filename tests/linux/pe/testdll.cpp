// A freestanding Windows DLL for the PE loader's test (built by `sh build.sh linux test-pe` with mingw's ucrt g++:
// no CRT, no TLS, one import library of its own; see build.sh). Variants by macro:
//   (none)     the good mod: logs what it finds (relocated pointer, base, last error), calls an unbridged API function
//   NULLINIT   HsmlInit writes through a null pointer
//   FAKEIMP    imports <FAKEIMP> from KERNEL32.dll, which Windows never had: the loader must refuse it by name
//   ORDIMP     imports KERNEL32.dll by ordinal 77
//   NOINIT     no HsmlInit export (a DLL that is not a HSML mod: the loader unloads it)
//   DMCRASH    DllMain writes through a null pointer (after the marker)
//   DMFALSE    DllMain returns FALSE (after the marker): the load is refused
//   HDRWRITE   HsmlInit writes to the first byte of the image (the PE headers, which must be read-only)
//   HOOKDLL    HsmlInit hooks the stand-in's f_80001000 (adds 20000 to what the chain behind it returns) and f_80001200
//              (checks its four arguments, adds 5); with HOOKFAIL it then returns 0, so the core must take the hooks out;
//              with HOOKTWICE it hooks f_80001000 a second time too (adds 300)
//   APIDLL     HsmlInit uses the rest of the API: version and size, HostOf (called, and hooked through HookHost), null detours
//              (refused), HostSym (a function with 8 arguments, data,
//              a name that is not there), HookHost (hos_scale: adds 1), Log and LogLevel, the four menu functions
//   TLSDLL     a native static TLS directory (hand-made: mingw g++ emulates thread_local, and there is no CRT): an int
//              counter that starts at 7 in the template, 64 bytes of zero fill, and a TLS callback. The callback and
//              DllMain append "<who> reason <n> cnt <value of the counter on this thread>" to the file tls-events; HsmlInit
//              hooks f_80001000 with a detour that adds 1 to the counter and logs it and the first zero-fill int.
//              With TLSCRASH the callback writes through a null pointer on DLL_PROCESS_ATTACH. (DMFALSE works with it.)
//   HOOKMANY   HsmlInit hooks f_80001000 until Hook refuses (the thunk pool is full: two thunks a hook), then hooks
//              f_80001200 once more and logs what Hook answered; with POOLODD it first takes one thunk (HostSym), so the
//              pool is left with one thunk or none, whichever the API bridges used (the cases below run both)
// Every variant's DllMain writes the file MARK in the current directory (raw Linux syscalls: this DLL runs on Linux),
// so a test can tell that process-attach ran (the file is there) or did not (it is not).
#include "hsml.h"

#ifndef MARK
#define MARK "marker-good"
#endif

extern "C" {
__declspec(dllimport) unsigned long GetLastError(void);
__declspec(dllimport) void SetLastError(unsigned long);
#ifdef FAKEIMP
__declspec(dllimport) void* FAKEIMP(void);
#endif
#ifdef ORDIMP
__declspec(dllimport) void* HsmlTestOrdinal(void);
#endif
extern char __ImageBase;
}

[[maybe_unused]] static int g_val = 42;
__attribute__((used)) static int* g_ptr = &g_val;                  // needs a base relocation: its value is an address inside the image
[[maybe_unused]] static const char* const g_str = "relocated string";

// (mingw's long is 32 bits: the syscall arguments are long long)
static long long sc(long long n, long long a, long long b, long long c, long long d) {
    register long long r10 asm("r10") = d;
    long long r;
    asm volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}

[[maybe_unused]] static char* put(char* o, const char* s) { while (*s) *o++ = *s++; return o; }
[[maybe_unused]] static char* putn(char* o, unsigned long long v, int base) {
    char t[24]; int n = 0;
    do { t[n++] = "0123456789abcdef"[v % static_cast<unsigned>(base)]; v /= static_cast<unsigned>(base); } while (v);
    while (n) *o++ = t[--n];
    return o;
}

#if defined(HOOKDLL) || defined(APIDLL) || defined(TLSDLL) || defined(HOOKMANY)
typedef unsigned long long u64;
// (a Windows x64 function: what mingw makes of any function here. HSML must reach it through a SysV-callable bridge)
typedef u64 (*Fn4)(void*, u64, u64, u64);
static Fn4 g_next1000, g_next1000b, g_next1200;
[[maybe_unused]] static u64 Det1000(void* c, u64 a, u64 b, u64 d) { return g_next1000(c, a, b, d) + 20000; }
[[maybe_unused]] static u64 Det1200(void* c, u64 a, u64 b, u64 d) {
    u64 r = g_next1200(c, a, b, d) + 5;   // (the trampoline carries all four arguments on)
    return (a == 2 && b == 3 && d == 4 && static_cast<u64*>(c)[0] == 1) ? r : 0;
}
[[maybe_unused]] static u64 Det1000b(void* c, u64 a, u64 b, u64 d) { return g_next1000b(c, a, b, d) + 300; }
typedef u64 (*Fn8)(u64, u64, u64, u64, u64, u64, u64, u64);
typedef u64 (*Fn4h)(u64, u64, u64, u64);
static Fn4h g_nextScale;
typedef u64 (*Fn1)(void*);
static Fn1 g_nextOf;
[[maybe_unused]] static u64 DetOf(void* c) { return g_nextOf(c) + 100; }
[[maybe_unused]] static u64 DetScale(u64 a, u64 b, u64 c, u64 d) { return g_nextScale(a, b, c, d) + 1; }
#endif

#ifdef TLSDLL
extern "C" {
unsigned _tls_index = 0;                                 // the loader writes the slot here
extern char __tls_start__ asm("___tls_start__");         // the linker's bounds of the .tls section (the template)
extern char __tls_end__ asm("___tls_end__");
}
__attribute__((section(".tls"), used)) static int tls_cnt = 7;
// this thread's block: gs:[0x58] is the TLS array, entry _tls_index the block, the template at its start
static char* tls_block() {
    char* arr; asm volatile("movq %%gs:0x58,%0" : "=r"(arr));
    return *reinterpret_cast<char**>(arr + 8ull * _tls_index);
}
static int* tls_counter() { return reinterpret_cast<int*>(tls_block() + (&reinterpret_cast<char&>(tls_cnt) - &__tls_start__)); }
static int* tls_fill() { return reinterpret_cast<int*>(tls_block() + (&__tls_end__ - &__tls_start__)); }   // (SizeOfZeroFill 64)
static void tls_event(const char* who, unsigned long reason) {
    char b[96], *o = put(b, who); o = put(o, " reason "); o = putn(o, reason, 10); o = put(o, " cnt "); o = putn(o, static_cast<unsigned>(*tls_counter()), 10); *o++ = '\n';
    long long fd = sc(257, -100, reinterpret_cast<long long>("tls-events"), 0x441, 0644);   // O_WRONLY|O_CREAT|O_APPEND
    if (fd >= 0) { sc(1, fd, reinterpret_cast<long long>(b), o - b, 0); sc(3, fd, 0, 0, 0); }
}
static void __stdcall TlsCb(void*, unsigned long reason, void*) {
#ifdef TLSCRASH
    if (reason == 1) *static_cast<volatile int*>(nullptr) = 1;
#endif
    tls_event("tls-callback", reason);
}
__attribute__((used)) static void (__stdcall* const g_tlsCbs[])(void*, unsigned long, void*) = {TlsCb, nullptr};
struct TlsDir { u64 start, end, index, callbacks; unsigned zeroFill, chars; };
extern "C" { __attribute__((section(".rdata$T"))) extern const TlsDir _tls_used; }
__attribute__((used, section(".rdata$T"))) extern const TlsDir _tls_used = {
    reinterpret_cast<u64>(&__tls_start__), reinterpret_cast<u64>(&__tls_end__), reinterpret_cast<u64>(&_tls_index),
    reinterpret_cast<u64>(g_tlsCbs), 64, 0};
[[maybe_unused]] static const HsmlApi* g_tlsApi;
[[maybe_unused]] static Fn4 g_nextT;
[[maybe_unused]] static u64 DetT(void* c, u64 a, u64 b, u64 d) {
    int v = ++*tls_counter();
    char m[96], *o = put(m, "f_80001000: counter now "); o = putn(o, static_cast<unsigned>(v), 10);
    o = put(o, ", fill "); o = putn(o, static_cast<unsigned>(*tls_fill()), 10); *o = 0;
    g_tlsApi->Log("tlsdll", m);
    return g_nextT(c, a, b, d);
}
#endif
#ifdef HOOKMANY
static u64 DetMany(void*, u64, u64, u64) { return 777; }   // (never calls on: nothing here needs the trampolines)
#endif

extern "C" int __stdcall DllMain(void*, unsigned long reason, void*) {
    if (reason == 1) {
        long long fd = sc(257, -100, static_cast<long long>(reinterpret_cast<unsigned long long>(MARK)), 0x241, 0644);   // openat(AT_FDCWD, MARK, O_WRONLY|O_CREAT|O_TRUNC)
        if (fd >= 0) { sc(3, fd, 0, 0, 0); }                                    // close
#ifdef TLSDLL
        tls_event("DllMain", reason);
#endif
#ifdef DMCRASH
        *static_cast<volatile int*>(nullptr) = 1;
#endif
#ifdef DMFALSE
        return 0;
#endif
    }
    return 1;
}

#ifndef NOINIT
extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* dir) {
#ifdef HDRWRITE
    *static_cast<volatile char*>(&__ImageBase) = 'X';
    api->Log("alpha", "header page is writable");   // (never reached while the headers are read-only)
    return 1;
#endif
#ifdef NULLINIT
    *static_cast<volatile int*>(nullptr) = 1;
    return 1;
#elif defined(TLSDLL) && defined(INIT0)
    (void)api;
    return 0;   // (turned down by itself: the core must give the TLS slot back)
#elif defined(TLSDLL)
    g_tlsApi = api;
    g_nextT = reinterpret_cast<Fn4>(api->Hook("tlsdll", 0x80001000, reinterpret_cast<void*>(DetT)));
    api->Log("tlsdll", g_nextT ? "hooked" : "hook refused");
    { char m[48], *o = put(m, "tls index "); o = putn(o, _tls_index, 10); *o = 0; api->Log("tlsdll", m); }
    return g_nextT != nullptr;
#elif defined(HOOKMANY)
#ifdef POOLODD
    api->HostSym("hos_sum8");
#endif
    int n = 0;
    while (n < 5000 && api->Hook("hookmany", 0x80001000, reinterpret_cast<void*>(DetMany))) n++;
    void* last = api->Hook("hookmany", 0x80001200, reinterpret_cast<void*>(DetMany));
    char m[96], *o = put(m, "hooks until refusal: "); o = putn(o, static_cast<unsigned>(n), 10);
    o = put(o, ", then Hook(f_80001200) = "); o = putn(o, reinterpret_cast<u64>(last), 10); *o = 0;
    api->Log("hookmany", m);
    return 1;
#elif defined(HOOKDLL)
    g_next1000 = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001000, reinterpret_cast<void*>(Det1000)));
    g_next1200 = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001200, reinterpret_cast<void*>(Det1200)));
#ifdef HOOKTWICE
    g_next1000b = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001000, reinterpret_cast<void*>(Det1000b)));
    if (!g_next1000b) return 0;
#endif
    api->Log("hookdll", g_next1000 && g_next1200 ? "both hooks went in" : "a hook was refused");
#ifdef HOOKFAIL
    return 0;
#else
    return g_next1000 && g_next1200;
#endif
#elif defined(APIDLL)
    char b[256], *o;
    o = put(b, "api version "); o = putn(o, api->version, 10); o = put(o, api->version == 4 ? ", ok" : ", WRONG");
    o = put(o, "; size "); o = putn(o, api->size, 10); o = put(o, api->size == sizeof(HsmlApi) ? ", the core's own" : ", WRONG");
    *o = 0; api->Log("apidll", b);
    // HostOf of a guest function is callable from Windows code, as HostSym's functions are (f_80001100 adds 7 to ctx[0])
    u64 f0 = api->HostOf(0x80001000), none = api->HostOf(0x1234), fo = api->HostOf(0x80001100);
    u64* pf = reinterpret_cast<u64*>(api->HostSym("hos_addr_f1000"));
    u64 ctx[4] = {5, 0, 0, 0};
    u64 viaOf = fo ? reinterpret_cast<Fn1>(fo)(ctx) : 0;
    o = put(b, "HostOf(f_80001100)(ctx) = "); o = putn(o, viaOf, 10);
    o = put(o, "; HostOf(f_80001000) "); o = put(o, f0 && pf && *pf != f0 ? "is a thunk, not the raw address" : "WRONG");
    o = put(o, "; HostOf(no such function) "); o = putn(o, none, 10);
    *o = 0; api->Log("apidll", b);
    // null detours are refused before anything is hooked (f_80001000 and hos_sum8 must still run as before)
    void* nh = api->Hook("apidll", 0x80001000, nullptr);
    void* nhh = api->HookHost("apidll", api->HostSym("hos_sum8"), nullptr);
    o = put(b, "null detour: Hook "); o = putn(o, reinterpret_cast<u64>(nh), 10); o = put(o, ", HookHost "); o = putn(o, reinterpret_cast<u64>(nhh), 10);
    *o = 0; api->Log("apidll", b);
    // HookHost takes the wrapped HostOf address and hooks the function behind it
    g_nextOf = reinterpret_cast<Fn1>(api->HookHost("apidll", fo, reinterpret_cast<void*>(DetOf)));
    api->Log("apidll", g_nextOf ? "HookHost(HostOf(f_80001100)): in" : "HookHost(HostOf(f_80001100)): refused");
    Fn8 sum8 = reinterpret_cast<Fn8>(api->HostSym("hos_sum8"));
    o = put(b, "HostSym(hos_sum8)(1..8) = "); o = putn(o, sum8 ? sum8(1, 2, 3, 4, 5, 6, 7, 8) : 0, 10);
    *o = 0; api->Log("apidll", b);
    const int* data = reinterpret_cast<const int*>(api->HostSym("hos_data"));
    o = put(b, "HostSym(hos_data) reads "); o = putn(o, data ? static_cast<unsigned>(*data) : 0, 16);
    o = put(o, "; HostSym(no_such_symbol) = "); o = putn(o, api->HostSym("no_such_symbol"), 10);
    *o = 0; api->Log("apidll", b);
    g_nextScale = reinterpret_cast<Fn4h>(api->HookHost("apidll", api->HostSym("hos_scale"), reinterpret_cast<void*>(DetScale)));
    api->Log("apidll", g_nextScale ? "HookHost(hos_scale): in" : "HookHost(hos_scale): refused");
    api->LogLevel("apidll", HSML_LOG_WARNING, "a warning through LogLevel");
    api->LogLevel("apidll", HSML_LOG_ERROR, "an error through LogLevel");
    int reg = api->MenuRegister("apidll", reinterpret_cast<const HsmlMenuPage*>(0xdeadbeefull));   // (a garbage pointer: never read)
    api->MenuOpenPage("apidll");
    o = put(b, "MenuRegister(garbage) = "); o = putn(o, static_cast<unsigned>(reg), 10);
    o = put(o, ", MenuIsOpen = "); o = putn(o, static_cast<unsigned>(api->MenuIsOpen()), 10);
    o = put(o, ", MenuTakesPad = "); o = putn(o, static_cast<unsigned>(api->MenuTakesPad()), 10);
    *o = 0; api->Log("apidll", b);
    return g_nextScale != 0 && g_nextOf != 0;
#else
    char b[256], *o;
#ifdef FAKEIMP
    if (api->version == 0xdead) FAKEIMP();   // (never taken: the import is what counts)
#endif
#ifdef ORDIMP
    if (api->version == 0xdead) HsmlTestOrdinal();
#endif
    o = put(b, "relocated pointer reads "); o = putn(o, static_cast<unsigned>(*g_ptr), 10);
    o = put(o, g_ptr == &g_val ? ", points at its own variable" : ", WRONG target");
    o = put(o, ", string reads \""); o = put(o, g_str); o = put(o, "\"");
    *o = 0; api->Log("alpha", b);
    o = put(b, "image base "); o = putn(o, reinterpret_cast<unsigned long long>(&__ImageBase), 16);
    o = put(o, reinterpret_cast<unsigned long long>(&__ImageBase) != 0x10000000ull ? ": moved from its preferred base 10000000" : ": at its preferred base");
    *o = 0; api->Log("alpha", b);
    SetLastError(1234);
    o = put(b, "last error through KERNEL32: "); o = putn(o, GetLastError(), 10);
    *o = 0; api->Log("alpha", b);
    o = put(b, "api version "); o = putn(o, api->version, 10); o = put(o, ", HostOf returns "); o = putn(o, api->HostOf(0x1000), 10);
    o = put(o, ", modDir ends "); { const char* e = dir; while (*e) e++; o = put(o, e - dir >= 4 ? e - 4 : dir); }
    *o = 0; api->Log("alpha", b);
    return 1;
#endif
}
#endif   // NOINIT

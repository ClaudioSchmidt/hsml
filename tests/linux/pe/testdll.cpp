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
//   SHIMDLL    HsmlInit calls a representative of each shim group (KERNEL32 memory, sync, time, WriteProcessMemory and
//              RtlLookupFunctionEntry; the UCRT string and onexit sets; bcrypt's BCryptHash) and logs each result as a
//              "[shimdll] ..." line that check.sh compares with the contract.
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

#ifdef SHIMDLL
typedef unsigned long long (*FnP)(void*);
static FnP g_nextPass;
static unsigned long long DetPass(void* c) { return g_nextPass(c); }
typedef unsigned long long u64;
extern "C" {
// (the import library each of these comes from is in build.sh: KERNEL32.dll, the two UCRT sets and bcrypt.dll)
__declspec(dllimport) void* VirtualAlloc(void*, u64, unsigned, unsigned);
__declspec(dllimport) int VirtualProtect(void*, u64, unsigned, unsigned*);
__declspec(dllimport) int VirtualFree(void*, u64, unsigned);
__declspec(dllimport) void InitializeSRWLock(void*);
__declspec(dllimport) void AcquireSRWLockExclusive(void*);
__declspec(dllimport) void ReleaseSRWLockExclusive(void*);
__declspec(dllimport) unsigned char TryAcquireSRWLockExclusive(void*);
__declspec(dllimport) void InitializeCriticalSection(void*);
__declspec(dllimport) void EnterCriticalSection(void*);
__declspec(dllimport) int TryEnterCriticalSection(void*);
__declspec(dllimport) void LeaveCriticalSection(void*);
__declspec(dllimport) void DeleteCriticalSection(void*);
__declspec(dllimport) unsigned TlsAlloc(void);
__declspec(dllimport) int TlsSetValue(unsigned, void*);
__declspec(dllimport) void* TlsGetValue(unsigned);
__declspec(dllimport) int TlsFree(unsigned);
__declspec(dllimport) u64 GetTickCount64(void);
__declspec(dllimport) void Sleep(unsigned);
__declspec(dllimport) void* GetCurrentProcess(void);
__declspec(dllimport) int WriteProcessMemory(void*, void*, const void*, u64, u64*);
__declspec(dllimport) u64 RtlLookupFunctionEntry(u64, u64*, void*);
__declspec(dllimport) void* CreateFileMappingA(void*, void*, unsigned, unsigned, unsigned, const char*);
__declspec(dllimport) void* MapViewOfFile(void*, unsigned, unsigned, unsigned, u64);
__declspec(dllimport) int UnmapViewOfFile(void*);
__declspec(dllimport) int CloseHandle(void*);
__declspec(dllimport) int __stdio_common_vsprintf(u64, char*, u64, const char*, void*, char*);
__declspec(dllimport) int strncmp(const char*, const char*, u64);
__declspec(dllimport) u64 strcspn(const char*, const char*);
struct OnexitTable { void* first; void* last; void* end; };
__declspec(dllimport) int _initialize_onexit_table(OnexitTable*);
__declspec(dllimport) int _register_onexit_function(OnexitTable*, int (*)(void));
__declspec(dllimport) int _execute_onexit_table(OnexitTable*);
__declspec(dllimport) unsigned BCryptHash(void*, unsigned char*, unsigned, unsigned char*, unsigned, unsigned char*, unsigned);
}
// The lowest free file descriptor (open and close /dev/null): a leak of descriptors moves it up.
static long long probe_fd() { long long fd = sc(2, reinterpret_cast<long long>("/dev/null"), 0, 0, 0); if (fd >= 0) sc(3, fd, 0, 0, 0); return fd; }
static int vs(u64 opts, char* buf, u64 n, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vsprintf(opts, buf, n, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static unsigned long long vm_bytes() {   // the first number of /proc/self/statm is the address space in pages
    char t[64]; long long fd = sc(2, reinterpret_cast<long long>("/proc/self/statm"), 0, 0, 0);
    if (fd < 0) return 0;
    long long n = sc(0, fd, reinterpret_cast<long long>(t), 63, 0); sc(3, fd, 0, 0, 0);
    unsigned long long v = 0;
    for (long long i = 0; i < n && t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + static_cast<unsigned>(t[i] - '0');
    return v * 4096;
}
static char g_bigfmt[130000];
static char g_exitOrder[8];
static int g_exitN;
static int ExitA(void) { g_exitOrder[g_exitN++] = '1'; return 0; }
static int ExitB(void) { g_exitOrder[g_exitN++] = '2'; return 0; }
static int ExitC(void) { g_exitOrder[g_exitN++] = '3'; return 0; }
static char g_wbuf[16] = "AAAAAAAA";
static u64 g_srw, g_cs[5];
static char* hex2(char* o, unsigned v) { *o++ = "0123456789abcdef"[(v >> 4) & 15]; *o++ = "0123456789abcdef"[v & 15]; return o; }
static char* hex8(char* o, unsigned v) { for (int i = 28; i >= 0; i -= 4) *o++ = "0123456789abcdef"[(v >> i) & 15]; return o; }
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
#elif defined(SHIMDLL)
    char b[512], *o;
    { // BCryptHash: SHA-256 of "abc" (pseudo handle 0x41), the FIPS 180-4 test vector, and of nothing
        unsigned char out[32], none[32];
        unsigned st = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, reinterpret_cast<unsigned char*>(const_cast<char*>("abc")), 3, out, 32);
        o = put(b, "sha256(abc) = "); for (int i = 0; i < 32; i++) o = hex2(o, out[i]);
        o = put(o, ", status "); o = hex8(o, st); *o = 0; api->Log("shimdll", b);
        st = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, nullptr, 0, none, 32);
        o = put(b, "sha256(empty) = "); for (int i = 0; i < 32; i++) o = hex2(o, none[i]);
        o = put(o, ", status "); o = hex8(o, st); *o = 0; api->Log("shimdll", b);
        unsigned char* in = reinterpret_cast<unsigned char*>(const_cast<char*>("abc"));
        unsigned bad = BCryptHash(reinterpret_cast<void*>(0x1234), nullptr, 0, in, 3, out, 32);
        unsigned sha1 = BCryptHash(reinterpret_cast<void*>(0x31), nullptr, 0, in, 3, out, 32);
        unsigned small = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, in, 3, out, 16);
        unsigned hmac = BCryptHash(reinterpret_cast<void*>(0x41), in, 3, in, 3, out, 32);
        unsigned nullin = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, nullptr, 3, out, 32);
        o = put(b, "BCryptHash statuses: unknown handle "); o = hex8(o, bad); o = put(o, ", SHA-1 "); o = hex8(o, sha1);
        o = put(o, ", 16-byte output "); o = hex8(o, small); o = put(o, ", HMAC secret "); o = hex8(o, hmac);
        o = put(o, ", null input with a length "); o = hex8(o, nullin); *o = 0; api->Log("shimdll", b);
    }
    { // strings
        int eq3 = strncmp("abcd", "abcz", 3), lt4 = strncmp("abcd", "abcz", 4);
        o = put(b, "strncmp(3) = "); o = putn(o, static_cast<unsigned>(eq3), 10); o = put(o, ", strncmp(4) < 0: "); o = put(o, lt4 < 0 ? "yes" : "NO");
        o = put(o, ", strcspn = "); o = putn(o, strcspn("hello, world", ", "), 10); *o = 0; api->Log("shimdll", b);
    }
    { // the onexit trio: run last registered first, then the table is empty
        OnexitTable t = {reinterpret_cast<void*>(1), reinterpret_cast<void*>(2), reinterpret_cast<void*>(3)};
        int r0 = _initialize_onexit_table(&t);
        bool empty = !t.first && !t.last && !t.end;
        int r1 = _register_onexit_function(&t, ExitA) | _register_onexit_function(&t, ExitB) | _register_onexit_function(&t, ExitC);
        int r2 = _execute_onexit_table(&t);
        int r3 = _execute_onexit_table(&t);   // (nothing left to run)
        o = put(b, "onexit: init "); o = putn(o, static_cast<unsigned>(r0), 10); o = put(o, empty ? " (empty)" : " (NOT empty)");
        o = put(o, ", register "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, ", ran "); o = put(o, g_exitOrder);
        o = put(o, ", execute "); o = putn(o, static_cast<unsigned>(r2), 10); o = put(o, ", again "); o = putn(o, static_cast<unsigned>(r3), 10);
        o = put(o, ", after "); o = put(o, g_exitN == 3 ? "3 calls" : "WRONG count"); *o = 0; api->Log("shimdll", b);
    }
    { // memory
        char* p = static_cast<char*>(VirtualAlloc(nullptr, 4096, 0x3000, 4));
        bool w = false;
        if (p) { p[0] = 'x'; p[4095] = 'y'; w = p[0] == 'x' && p[4095] == 'y'; }
        unsigned old = 0xffff;
        int pr = p ? VirtualProtect(p, 4096, 2, &old) : 0;
        int fr = p ? VirtualFree(p, 0, 0x8000) : 0;
        SetLastError(0);
        void* huge = VirtualAlloc(nullptr, 1ull << 41, 0x3000, 4);
        o = put(b, "memory: VirtualAlloc "); o = put(o, p ? "ok" : "NULL"); o = put(o, ", writable "); o = put(o, w ? "yes" : "NO");
        o = put(o, ", VirtualProtect "); o = putn(o, static_cast<unsigned>(pr), 10); o = put(o, " old "); o = putn(o, old, 10);
        o = put(o, ", VirtualFree "); o = putn(o, static_cast<unsigned>(fr), 10); o = put(o, ", absurd size "); o = put(o, huge ? "NOT null" : "null");
        o = put(o, " error "); o = putn(o, GetLastError(), 10); *o = 0; api->Log("shimdll", b);
    }
    { // sync
        InitializeSRWLock(&g_srw);
        AcquireSRWLockExclusive(&g_srw);
        int heldTry = TryAcquireSRWLockExclusive(&g_srw) & 0xff;
        ReleaseSRWLockExclusive(&g_srw);
        int freeTry = TryAcquireSRWLockExclusive(&g_srw) & 0xff;
        ReleaseSRWLockExclusive(&g_srw);
        InitializeCriticalSection(g_cs);
        EnterCriticalSection(g_cs);
        int again = TryEnterCriticalSection(g_cs);   // (the owner may re-enter)
        LeaveCriticalSection(g_cs); LeaveCriticalSection(g_cs);
        DeleteCriticalSection(g_cs);
        unsigned t1 = TlsAlloc(), t2 = TlsAlloc();
        int s1 = TlsSetValue(t1, reinterpret_cast<void*>(0x1234)), s2 = TlsSetValue(t2, reinterpret_cast<void*>(0x5678));
        u64 v1 = reinterpret_cast<u64>(TlsGetValue(t1)), v2 = reinterpret_cast<u64>(TlsGetValue(t2));
        int fr = TlsFree(t1) & TlsFree(t2);
        o = put(b, "sync: SRW try while held "); o = putn(o, static_cast<unsigned>(heldTry), 10); o = put(o, ", after release ");
        o = putn(o, static_cast<unsigned>(freeTry), 10); o = put(o, "; CS re-enter "); o = putn(o, static_cast<unsigned>(again), 10);
        o = put(o, "; TLS "); o = put(o, t1 != t2 && t1 != 0xffffffffu && t2 != 0xffffffffu ? "distinct" : "NOT distinct");
        o = put(o, " set "); o = putn(o, static_cast<unsigned>(s1 & s2), 10); o = put(o, " read "); o = putn(o, v1, 16); o = put(o, ","); o = putn(o, v2, 16);
        o = put(o, " free "); o = putn(o, static_cast<unsigned>(fr), 10); *o = 0; api->Log("shimdll", b);
    }
    { // TLS indexes: an index that was never allocated or is already freed is refused, as on Windows; a freed one is not handed out again
        unsigned t = TlsAlloc();
        int f1 = TlsFree(t);
        SetLastError(0); int f2 = TlsFree(t); unsigned e2 = GetLastError();
        SetLastError(0); int f3 = TlsFree(63 == t ? 62 : 63); unsigned e3 = GetLastError();
        SetLastError(0); void* g4 = TlsGetValue(t); unsigned e4 = GetLastError();
        SetLastError(0); int s5 = TlsSetValue(t, reinterpret_cast<void*>(1)); unsigned e5 = GetLastError();
        unsigned t2 = TlsAlloc(); int f6 = TlsFree(t2); TlsFree(t2);
        o = put(b, "TLS indexes: free 1st "); o = putn(o, static_cast<unsigned>(f1), 10);
        o = put(o, ", free again "); o = putn(o, static_cast<unsigned>(f2), 10); o = put(o, " error "); o = putn(o, e2, 10);
        o = put(o, ", free never allocated "); o = putn(o, static_cast<unsigned>(f3), 10); o = put(o, " error "); o = putn(o, e3, 10);
        o = put(o, ", get freed "); o = putn(o, reinterpret_cast<u64>(g4), 10); o = put(o, " error "); o = putn(o, e4, 10);
        o = put(o, ", set freed "); o = putn(o, static_cast<unsigned>(s5), 10); o = put(o, " error "); o = putn(o, e5, 10);
        o = put(o, ", never reused "); o = put(o, t2 != t ? "yes" : "NO"); o = put(o, ", fresh one frees "); o = putn(o, static_cast<unsigned>(f6), 10);
        *o = 0; api->Log("shimdll", b);
    }
    { // file mappings: the handle and its views are counted, the last of them frees an unnamed mapping; a named one is shared
        long long fd0 = probe_fd(); unsigned fails = 0;
        for (int i = 0; i < 2000; i++) {
            void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr);
            if (!h) { fails++; continue; }
            void* v = MapViewOfFile(h, 2, 0, 0, 0);
            if (i & 1) { CloseHandle(h); if (v) UnmapViewOfFile(v); }
            else { if (v) UnmapViewOfFile(v); CloseHandle(h); }
        }
        long long fd1 = probe_fd();
        void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr);
        char* v = static_cast<char*>(MapViewOfFile(h, 2, 0, 0, 0));
        v[0] = 'k'; CloseHandle(h);
        bool alive = v[0] == 'k';
        int un = UnmapViewOfFile(v);
        SetLastError(0); int again = UnmapViewOfFile(v); unsigned eAgain = GetLastError();
        // a named mapping: shared while a handle or view is open (183, same memory), gone with the last of them
        void* n1 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, "hsml-test-map");
        char* nv = static_cast<char*>(MapViewOfFile(n1, 2, 0, 0, 0)); nv[0] = 'n';
        SetLastError(0);
        void* n1b = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, "hsml-test-map");
        unsigned eShared = GetLastError();
        char* nvb = static_cast<char*>(MapViewOfFile(n1b, 2, 0, 0, 0));
        bool shared = nvb && nvb[0] == 'n';
        CloseHandle(n1); CloseHandle(n1b); UnmapViewOfFile(nvb);
        bool viewHolds = nv[0] == 'n';          // one view is still open, so the name still shares it
        SetLastError(0);
        void* n1c = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, "hsml-test-map");
        unsigned eHeld = GetLastError();
        char* nvc = static_cast<char*>(MapViewOfFile(n1c, 2, 0, 0, 0));
        bool heldSame = nvc && nvc[0] == 'n';
        UnmapViewOfFile(nv); UnmapViewOfFile(nvc); CloseHandle(n1c);
        SetLastError(0);
        void* n2 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, "hsml-test-map");
        unsigned eNamed = GetLastError();
        char* nv2 = static_cast<char*>(MapViewOfFile(n2, 2, 0, 0, 0));
        bool fresh = nv2 && nv2[0] == 0;
        // distinct names, one per call: nothing may pile up (a leak ends in failures near the descriptor limit)
        long long fd2 = probe_fd(); unsigned nfails = 0;
        for (int i = 0; i < 2000; i++) {
            char nm[32]; char* q = put(nm, "hsml-uniq-"); q = putn(q, static_cast<unsigned>(i), 10); *q = 0;
            void* nh = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
            if (!nh) { nfails++; continue; }
            CloseHandle(nh);
        }
        long long fd3 = probe_fd();
        o = put(b, "mappings: 2000 create/map/close/unmap rounds, failures "); o = putn(o, fails, 10);
        o = put(o, ", descriptors leaked "); o = putn(o, static_cast<unsigned>(fd1 - fd0), 10);
        o = put(o, "; view outlives its closed handle: "); o = put(o, alive ? "yes" : "NO"); o = put(o, ", unmap "); o = putn(o, static_cast<unsigned>(un), 10);
        o = put(o, ", unmap again "); o = putn(o, static_cast<unsigned>(again), 10); o = put(o, " error "); o = putn(o, eAgain, 10);
        o = put(o, "; named, while open: error "); o = putn(o, eShared, 10); o = put(o, " shared: "); o = put(o, shared ? "yes" : "NO");
        o = put(o, ", with only a view open: error "); o = putn(o, eHeld, 10); o = put(o, " "); o = put(o, viewHolds && heldSame ? "same" : "NOT same");
        o = put(o, "; named after all closed: error "); o = putn(o, eNamed, 10); o = put(o, ", fresh zeroed memory: "); o = put(o, fresh ? "yes" : "NO");
        o = put(o, "; 2000 distinct names: failures "); o = putn(o, nfails, 10); o = put(o, ", descriptors leaked "); o = putn(o, static_cast<unsigned>(fd3 - fd2), 10);
        *o = 0; api->Log("shimdll", b);
        if (nv2) UnmapViewOfFile(nv2);
        if (n2) CloseHandle(n2);
    }
    { // printf: exact fit, caps on width and precision, no exception out of a thunk
        char z[8] = "ZZZZZZ";
        int r1 = vs(1, z, 5, "%s", "abcde");   // _vsnprintf passes bit 0 (legacy null termination)
        bool exact = r1 == 5 && z[5] == 'Z' && z[0] == 'a' && z[4] == 'e';
        char t1[8] = "ZZZZZZ", t2[8] = "ZZZZZZ", t3[8] = "ZZZZZZ";
        int r2 = vs(1, t1, 4, "%s", "abcde"), r3 = vs(2, t2, 5, "%s", "abcde"), r4 = vs(0, t3, 4, "%s", "abcde");
        bool cut = t1[0] == 'a' && t1[3] == 'd' && t1[4] == 'Z';   // count characters, no NUL, nothing past them
        char sink[4] = "ZZZ";
        int n1 = vs(1, nullptr, 0, "%s", "abcde"), n2 = vs(2, nullptr, 0, "%s", "abcde"), n3 = vs(0, nullptr, 0, "%s", "abcde");
        int z1 = vs(1, sink, 0, "%s", "abcde"), z2 = vs(1, sink, 0, "%s", ""), z3 = vs(2, sink, 0, "%s", "abcde"), z4 = vs(0, sink, 0, "%s", "abcde");
        bool untouched = sink[0] == 'Z';
        char small[16];
        int w1 = vs(2, small, 16, "%2000000000d", 1), w2 = vs(2, small, 16, "%99999999999999999999d", 1);
        int w3 = vs(2, small, 16, "%*d", -2147483647 - 1, 5), w4 = vs(2, small, 16, "%.2000000000d", 1), w5 = vs(2, small, 16, "%4096d", 1);
        char* f = g_bigfmt; for (int i = 0; i < 20000; i++) f = put(f, "%4096d"); *f = 0;
        struct { u64 cur, max; } rl, lim;
        sc(97, 9, reinterpret_cast<long long>(&rl), 0, 0);
        lim = rl; lim.cur = vm_bytes() + (40ull << 20);
        if (lim.cur < rl.cur) sc(160, 9, reinterpret_cast<long long>(&lim), 0, 0);
        int big = vs(2, small, 16, g_bigfmt, 1);
        sc(160, 9, reinterpret_cast<long long>(&rl), 0, 0);
        o = put(b, "printf: legacy exact fit returns "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, exact ? ", no NUL written" : ", WRONG bytes");
        o = put(o, "; legacy truncation "); o = put(o, r2 == -1 ? "-1" : "NOT -1"); o = put(o, cut ? ", count characters and no NUL" : ", WRONG bytes");
        o = put(o, ", standard "); o = putn(o, static_cast<unsigned>(r3), 10);
        o = put(o, " ["); o = put(o, t2); o = put(o, "], neither bit "); o = put(o, r4 == -2 ? "-2" : "NOT -2"); o = put(o, " ["); o = put(o, t3);
        o = put(o, "]; no buffer, count 0: "); o = putn(o, static_cast<unsigned>(n1), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(n2), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(n3), 10);
        o = put(o, "; buffer, count 0: "); o = put(o, z1 == -1 ? "-1" : "NOT -1"); o = put(o, " "); o = putn(o, static_cast<unsigned>(z2), 10); o = put(o, " ");
        o = putn(o, static_cast<unsigned>(z3), 10); o = put(o, " "); o = put(o, z4 == -1 ? "-1" : "NOT -1"); o = put(o, untouched ? ", untouched" : ", WRITTEN");
        o = put(o, "; caps "); o = putn(o, static_cast<unsigned>(w1), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w2), 10); *o++ = ' ';
        o = putn(o, static_cast<unsigned>(w3), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w4), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w5), 10);
        o = put(o, "; out of memory returns "); o = put(o, big == -1 ? "-1" : "NOT -1"); *o = 0; api->Log("shimdll", b);
    }
    { // time
        u64 t0 = GetTickCount64();
        Sleep(50);
        u64 d = GetTickCount64() - t0;
        o = put(b, "time: Sleep(50) moved GetTickCount64 by 50..1999 ms: "); o = put(o, d >= 50 && d < 2000 ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
    }
    { // WriteProcessMemory: own process only
        void* me = GetCurrentProcess();
        u64 w1 = 99, w2 = 99, w3 = 99, w4 = 99, w5 = 99;
        int r1 = WriteProcessMemory(me, g_wbuf, "ZZZ", 3, &w1);
        char* p = static_cast<char*>(VirtualAlloc(nullptr, 4096, 0x3000, 4));
        p[0] = 'a'; p[1] = 'b';
        unsigned old;
        VirtualProtect(p, 4096, 2, &old);   // read-only: only /proc/self/mem gets a write through
        int r2 = WriteProcessMemory(me, p, "QQ", 2, &w2);
        char c0 = p[0], c1 = p[1];
        SetLastError(0);
        int r3 = WriteProcessMemory(reinterpret_cast<void*>(0x1234), g_wbuf + 8, "BAD", 3, &w3);
        unsigned e3 = GetLastError();
        SetLastError(0);
        int r4 = WriteProcessMemory(me, reinterpret_cast<void*>(8), "x", 1, &w4);
        unsigned e4 = GetLastError();
        int r5 = WriteProcessMemory(me, g_wbuf, "", 0, &w5);
        o = put(b, "WriteProcessMemory: own data "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, " wrote "); o = putn(o, w1, 10);
        o = put(o, " now "); g_wbuf[8] = 0; o = put(o, g_wbuf);
        o = put(o, "; read-only page "); o = putn(o, static_cast<unsigned>(r2), 10); o = put(o, " wrote "); o = putn(o, w2, 10);
        o = put(o, " now "); *o++ = c0; *o++ = c1;
        o = put(o, "; other process "); o = putn(o, static_cast<unsigned>(r3), 10); o = put(o, " error "); o = putn(o, e3, 10);
        o = put(o, " wrote "); o = putn(o, w3, 10); o = put(o, "; unmapped "); o = putn(o, static_cast<unsigned>(r4), 10);
        o = put(o, " error "); o = putn(o, e4, 10); o = put(o, " wrote "); o = putn(o, w4, 10);
        o = put(o, "; zero bytes "); o = putn(o, static_cast<unsigned>(r5), 10); *o = 0; api->Log("shimdll", b);
    }
    { // RtlLookupFunctionEntry: the game ELF's sized function symbols (hos_addr_f1000 holds f_80001000's raw host address)
        u64 raw = *reinterpret_cast<u64*>(api->HostSym("hos_addr_f1000"));
        u64 base = 0xdead, base2 = 0xdead, base3 = 0xdead, base4 = 0xdead, base5 = 0xdead;
        const unsigned* rf = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw, &base, nullptr));
        u64 begin = rf ? base + rf[0] : 0, size = rf ? static_cast<u64>(rf[1]) - rf[0] : 0;
        const unsigned* mid = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + 1, &base2, nullptr));
        bool midSame = mid && mid == rf && base2 == base;   // (the same stable entry, as on Windows: a caller may hold several)
        const unsigned* last = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + size - 1, &base4, nullptr));
        const unsigned* past = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + size, &base5, nullptr));
        u64 data = reinterpret_cast<u64>(&g_val);
        bool dataNull = RtlLookupFunctionEntry(data, &base3, nullptr) == 0 && base3 == 0;
        bool dllNull = RtlLookupFunctionEntry(reinterpret_cast<u64>(&__ImageBase) + 0x1000, &base3, nullptr) == 0;
        bool zeroNull = RtlLookupFunctionEntry(0, &base3, nullptr) == 0;
        o = put(b, "RtlLookupFunctionEntry(f_80001000): found "); o = put(o, rf ? "yes" : "NO"); o = put(o, ", ImageBase + Begin == the host address: ");
        o = put(o, rf && begin == raw ? "yes" : "NO"); o = put(o, ", size "); o = putn(o, size, 10);
        o = put(o, ", UnwindData "); o = putn(o, rf ? rf[2] : 99, 10);
        o = put(o, ", middle finds it: "); o = put(o, midSame ? "yes" : "NO");
        o = put(o, ", last byte finds it: "); o = put(o, last && last[0] == rf[0] ? "yes" : "NO");
        o = put(o, ", first byte after: "); o = put(o, past != rf ? "another or none" : "SAME");
        o = put(o, ", data NULL: "); o = put(o, dataNull ? "yes" : "NO");
        o = put(o, ", DLL NULL: "); o = put(o, dllNull ? "yes" : "NO");
        o = put(o, ", 0 NULL: "); o = put(o, zeroNull ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
    }
    { // RtlLookupFunctionEntry of a thunk: HostOf's address is a Win64 thunk, and on Windows it is the function itself
        u64 raw = *reinterpret_cast<u64*>(api->HostSym("hos_addr_f1000"));
        u64 base0 = 0, base1 = 0;
        const unsigned* rr = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw, &base0, nullptr));
        u64 th = api->HostOf(0x80001000);
        u64 base = 0xdead, bm = 0xdead, bk = 0xdead, bs = 0xdead, bt = 0xdead;
        const unsigned* rf = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(th, &base, nullptr));
        bool same = rf && rr && th != raw && base + rf[0] == raw && rf[1] - rf[0] == rr[1] - rr[0] && base == base0;
        const unsigned* m1 = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(th + 1, &bm, nullptr));
        const unsigned* m2 = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(th + 16, &bk, nullptr));
        // a detour's SysV thunk sits just before the Windows thunk of its trampoline (BridgeHook makes them in that order)
        g_nextPass = reinterpret_cast<FnP>(api->Hook("shimdll", 0x80001100, reinterpret_cast<void*>(DetPass)));
        u64 tr = reinterpret_cast<u64>(g_nextPass);
        const unsigned* sv = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(tr - 32, &bs, nullptr));
        const unsigned* tw = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(tr, &bt, nullptr));
        o = put(b, "RtlLookupFunctionEntry(thunk of f_80001000): the function's own entry "); o = put(o, same ? "yes" : "NO");
        o = put(o, "; mid-thunk NULL: "); o = put(o, !m1 && !m2 && !bm && !bk ? "yes" : "NO");
        o = put(o, "; SysV detour thunk NULL: "); o = put(o, g_nextPass && !sv && !bs ? "yes" : "NO");
        o = put(o, "; thunk of a trampoline NULL: "); o = put(o, g_nextPass && !tw && !bt ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
        (void)base1;
    }
    return 1;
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

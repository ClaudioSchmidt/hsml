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

extern "C" int __stdcall DllMain(void*, unsigned long reason, void*) {
    if (reason == 1) {
        long long fd = sc(257, -100, static_cast<long long>(reinterpret_cast<unsigned long long>(MARK)), 0x241, 0644);   // openat(AT_FDCWD, MARK, O_WRONLY|O_CREAT|O_TRUNC)
        if (fd >= 0) { sc(3, fd, 0, 0, 0); }                                    // close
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

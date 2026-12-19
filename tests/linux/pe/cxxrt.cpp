// A freestanding Windows DLL for the PE loader's test (built by `sh build.sh linux test-pe`): the C runtime and KERNEL32
// pieces a C++ runtime needs at load (PR A slice 02). HsmlInit calls each and logs the result as a "[cxxrt] ..." line that
// check.sh compares with the contract. No CRT: the imports are the loader's own shims. It exports CxxExport for GetProcAddress.
#include "hsml.h"
typedef unsigned long long u64;
typedef unsigned short u16;
typedef unsigned int u32;
struct CFile;
extern "C" {
// KERNEL32
__declspec(dllimport) u32 FlsAlloc(void*);
__declspec(dllimport) void* FlsGetValue(u32);
__declspec(dllimport) int FlsSetValue(u32, void*);
__declspec(dllimport) int FlsFree(u32);
__declspec(dllimport) int InitOnceExecuteOnce(void*, int (*)(void*, void*, void**), void*, void**);
__declspec(dllimport) int SleepConditionVariableSRW(void*, void*, u32, u32);
__declspec(dllimport) void WakeConditionVariable(void*);
__declspec(dllimport) void WakeAllConditionVariable(void*);
__declspec(dllimport) int SwitchToThread(void);
__declspec(dllimport) int QueryPerformanceCounter(long long*);
__declspec(dllimport) int QueryPerformanceFrequency(long long*);
__declspec(dllimport) void GetSystemTimeAsFileTime(u64*);
__declspec(dllimport) void GetLocalTime(u16*);
__declspec(dllimport) u32 GetTickCount(void);
__declspec(dllimport) void* GetProcAddress(void*, const char*);
__declspec(dllimport) void* GetModuleHandleA(const char*);
__declspec(dllimport) int IsDebuggerPresent(void);
__declspec(dllimport) void OutputDebugStringA(const char*);
__declspec(dllimport) void* GlobalAlloc(u32, u64);
__declspec(dllimport) void* GlobalFree(void*);
__declspec(dllimport) void* GlobalLock(void*);
__declspec(dllimport) int GlobalUnlock(void*);
__declspec(dllimport) int MultiByteToWideChar(u32, u32, const char*, int, u16*, int);
__declspec(dllimport) int WideCharToMultiByte(u32, u32, const u16*, int, char*, int, const char*, int*);
__declspec(dllimport) u32 GetLastError(void);
__declspec(dllimport) void SetLastError(u32);
__declspec(dllimport) void InitializeSRWLock(void*);
__declspec(dllimport) void AcquireSRWLockExclusive(void*);
__declspec(dllimport) void ReleaseSRWLockExclusive(void*);
// CRT
__declspec(dllimport) void* _aligned_malloc(u64, u64);
__declspec(dllimport) void _aligned_free(void*);
__declspec(dllimport) int* _errno(void);
__declspec(dllimport) char* strerror(int);
__declspec(dllimport) char* strchr(const char*, int);
__declspec(dllimport) char* strstr(const char*, const char*);
__declspec(dllimport) char* strncpy(char*, const char*, u64);
__declspec(dllimport) u64 strnlen(const char*, u64);
__declspec(dllimport) char* strcat(char*, const char*);
__declspec(dllimport) char* _strdup(const char*);
__declspec(dllimport) int _strnicmp(const char*, const char*, u64);
__declspec(dllimport) int atoi(const char*);
__declspec(dllimport) double atof(const char*);
__declspec(dllimport) int strtol(const char*, char**, int);
__declspec(dllimport) long long strtoll(const char*, char**, int);
__declspec(dllimport) u32 strtoul(const char*, char**, int);
__declspec(dllimport) u64 strtoull(const char*, char**, int);
__declspec(dllimport) float strtof(const char*, char**);
__declspec(dllimport) void qsort(void*, u64, u64, int (*)(const void*, const void*));
__declspec(dllimport) void* localeconv(void);
__declspec(dllimport) u32 ___lc_codepage_func(void);
__declspec(dllimport) int ___mb_cur_max_func(void);
__declspec(dllimport) u64 mbrtowc(u16*, const char*, u64, void*);
__declspec(dllimport) u64 mbsrtowcs(u16*, const char**, u64, void*);
__declspec(dllimport) u64 wcrtomb(char*, u16, void*);
__declspec(dllimport) int fflush(CFile*);
__declspec(dllimport) int fputc(int, CFile*);
__declspec(dllimport) int fputs(const char*, CFile*);
__declspec(dllimport) int fseek(CFile*, int, int);
__declspec(dllimport) int ftell(CFile*);
__declspec(dllimport) void _lock_file(CFile*);
__declspec(dllimport) void _unlock_file(CFile*);
__declspec(dllimport) CFile* fopen(const char*, const char*);
__declspec(dllimport) CFile* _wfopen(const u16*, const u16*);
__declspec(dllimport) int fclose(CFile*);
__declspec(dllimport) u64 fread(void*, u64, u64, CFile*);
__declspec(dllimport) u64 wcslen(const u16*);
__declspec(dllimport) u64 wcsnlen(const u16*, u64);
__declspec(dllimport) int wcstol(const u16*, u16**, int);
__declspec(dllimport) long long wcstoll(const u16*, u16**, int);
__declspec(dllimport) u32 wcstoul(const u16*, u16**, int);
__declspec(dllimport) u64 wcstoull(const u16*, u16**, int);
__declspec(dllimport) double wcstod(const u16*, u16**);
__declspec(dllimport) u32 fputwc(u16, CFile*);
__declspec(dllimport) int __stdio_common_vfwprintf(u64, CFile*, const u16*, void*, char*);
__declspec(dllimport) int __stdio_common_vsscanf(u64, const char*, u64, const char*, void*, char*);
__declspec(dllimport) float sinf(float);
__declspec(dllimport) float cosf(float);
__declspec(dllimport) float acosf(float);
__declspec(dllimport) float atan2f(float, float);
__declspec(dllimport) float ceilf(float);
__declspec(dllimport) float fmodf(float, float);
__declspec(dllimport) float logf(float);
__declspec(dllimport) float powf(float, float);
__declspec(dllimport) float sqrtf(float);
__declspec(dllimport) double log(double);
__declspec(dllimport) double pow(double, double);
__declspec(dllexport) int CxxExport(void) { return 4242; }
}

static const HsmlApi* g_api;
static char g_mod[512];
static char* put(char* o, const char* s) { while (*s) *o++ = *s++; return o; }
static char* putn(char* o, u64 v, int base) {
    char t[24]; int n = 0;
    do { t[n++] = "0123456789abcdef"[v % static_cast<unsigned>(base)]; v /= static_cast<unsigned>(base); } while (v);
    while (n) *o++ = t[--n];
    return o;
}
static char* puts_(char* o, long long v) { if (v < 0) { *o++ = '-'; v = -v; } return putn(o, static_cast<u64>(v), 10); }
static void emit(char* b, char* o) { *o = 0; g_api->Log("cxxrt", b); }
static bool eq(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static int g_once_runs;
static int once_cb(void*, void* p, void** ctx) { g_once_runs++; *ctx = p; return 1; }
static int once_fail(void*, void*, void**) { g_once_runs++; return 0; }
static int cmp_int(const void* a, const void* b) { int x = *static_cast<const int*>(a), y = *static_cast<const int*>(b); return x < y ? -1 : x > y; }
static int g_dtor;
static void fls_dtor(void* v) { g_dtor += static_cast<int>(reinterpret_cast<u64>(v)); }

static u64* g_re_once; static int g_re_inner = -9, g_re_calls; static u32 g_re_err;
static int once_rec(void*, void*, void** ctx) {   // calls InitOnceExecuteOnce on its own word from inside its callback
    g_re_calls++; SetLastError(0);
    g_re_inner = InitOnceExecuteOnce(g_re_once, once_cb, nullptr, ctx); g_re_err = GetLastError();
    *ctx = reinterpret_cast<void*>(0x80); return 1;
}
static char* rv(char* o, long long r, u32 e) { o = puts_(o, r); o = put(o, "/"); return putn(o, e, 10); }   // "<result>/<last error>"
static u16 g_digits[5100];

static float fb(float v) { return v; }
static char* hexf(char* o, float f) { u32 u; __builtin_memcpy(&u, &f, 4); o = put(o, "0x"); return putn(o, u, 16); }
static char* hexd(char* o, double d) { u64 u; __builtin_memcpy(&u, &d, 8); o = put(o, "0x"); return putn(o, u, 16); }

static int vscan(const char* s, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vsscanf(0, s, ~0ull, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static int vscan_len(const char* s, u64 len, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vsscanf(0, s, len, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static int vfw(CFile* f, const u16* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vfwprintf(0, f, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* dir) {
    g_api = api;
    { u64 n = 0; while (dir[n] && n < 400) { g_mod[n] = dir[n]; n++; } g_mod[n] = 0; }
    char b[1024], *o;

    // ---- Fls / InitOnce / condition variable / time ----
    {
        u32 i = FlsAlloc(reinterpret_cast<void*>(fls_dtor));
        SetLastError(77); void* v0 = FlsGetValue(i); u32 e0 = GetLastError();
        int s = FlsSetValue(i, reinterpret_cast<void*>(5));
        void* v1 = FlsGetValue(i);
        SetLastError(0); void* vb = FlsGetValue(100000); u32 eb = GetLastError();
        int sb = FlsSetValue(100000, nullptr);
        int f1 = FlsFree(i); int f2 = FlsFree(i);
        o = put(b, "fls: index ok "); o = putn(o, i != 0xFFFFFFFFu, 10); o = put(o, ", fresh value "); o = putn(o, reinterpret_cast<u64>(v0), 10);
        o = put(o, " error "); o = putn(o, e0, 10); o = put(o, ", set "); o = putn(o, s, 10); o = put(o, " read "); o = putn(o, reinterpret_cast<u64>(v1), 10);
        o = put(o, ", bad index value "); o = putn(o, reinterpret_cast<u64>(vb), 10); o = put(o, " error "); o = putn(o, eb, 10);
        o = put(o, " set "); o = putn(o, sb, 10); o = put(o, ", free "); o = putn(o, f1, 10); o = put(o, " again "); o = putn(o, f2, 10);
        o = put(o, ", destructor saw "); o = putn(o, static_cast<u64>(g_dtor), 10);
        emit(b, o);
    }
    {
        u64 once = 0; void* c1 = nullptr; void* c2 = nullptr;
        int r1 = InitOnceExecuteOnce(&once, once_cb, reinterpret_cast<void*>(0x1230), &c1);
        int r2 = InitOnceExecuteOnce(&once, once_cb, reinterpret_cast<void*>(0x9990), &c2);
        int runs = g_once_runs;
        u64 once2 = 0; void* c3 = nullptr;
        int r3 = InitOnceExecuteOnce(&once2, once_fail, nullptr, &c3);
        int r4 = InitOnceExecuteOnce(&once2, once_cb, reinterpret_cast<void*>(0x40), &c3);
        o = put(b, "once: first "); o = putn(o, r1, 10); o = put(o, " ctx "); o = putn(o, reinterpret_cast<u64>(c1), 16);
        o = put(o, ", second "); o = putn(o, r2, 10); o = put(o, " ctx "); o = putn(o, reinterpret_cast<u64>(c2), 16);
        o = put(o, ", callback ran "); o = putn(o, static_cast<u64>(runs), 10); o = put(o, " times for them; failing callback "); o = putn(o, r3, 10);
        o = put(o, " then retry "); o = putn(o, r4, 10); o = put(o, " ctx "); o = putn(o, reinterpret_cast<u64>(c3), 16);
        emit(b, o);
    }
    {   // a word that is not 0, 1 or 2|ctx fails at once; a call from inside its own callback fails instead of waiting for itself
        int before = g_once_runs;
        u64 w3 = 3, w4 = 4; void* c = nullptr;
        SetLastError(0); int r3 = InitOnceExecuteOnce(&w3, once_cb, reinterpret_cast<void*>(0x10), &c); u32 e3 = GetLastError();
        SetLastError(0); int r4 = InitOnceExecuteOnce(&w4, once_cb, reinterpret_cast<void*>(0x10), &c); u32 e4 = GetLastError();
        int ran = g_once_runs - before;
        u64 wr = 0; g_re_once = &wr; void* cr = nullptr;
        int outer = InitOnceExecuteOnce(&wr, once_rec, nullptr, &cr);
        o = put(b, "once hostile: word 3 "); o = rv(o, r3, e3); o = put(o, ", word 4 "); o = rv(o, r4, e4); o = put(o, ", callback ran "); o = putn(o, static_cast<u64>(ran), 10);
        o = put(o, ", recursion inner "); o = rv(o, g_re_inner, g_re_err); o = put(o, " calls "); o = putn(o, static_cast<u64>(g_re_calls), 10);
        o = put(o, " outer "); o = putn(o, static_cast<u64>(outer), 10); o = put(o, " ctx "); o = putn(o, reinterpret_cast<u64>(cr), 16);
        emit(b, o);
    }
    {
        u64 srw = 0, cv = 0; InitializeSRWLock(&srw);
        AcquireSRWLockExclusive(&srw);
        long long t0, t1; QueryPerformanceCounter(&t0);
        SetLastError(0); int w = SleepConditionVariableSRW(&cv, &srw, 30, 0); u32 e = GetLastError();
        QueryPerformanceCounter(&t1);
        long long fq; QueryPerformanceFrequency(&fq);
        ReleaseSRWLockExclusive(&srw);   // (the wait must have taken the lock back)
        WakeConditionVariable(&cv); WakeAllConditionVariable(&cv);
        o = put(b, "condvar: timed wait "); o = putn(o, w, 10); o = put(o, " error "); o = putn(o, e, 10);
        o = put(o, ", waited at least 25 ms "); o = put(o, (t1 - t0) * 1000 / fq >= 25 ? "yes" : "no");
        o = put(o, ", less than 2 s "); o = put(o, (t1 - t0) * 1000 / fq < 2000 ? "yes" : "no");
        o = put(o, ", wakes fine, switch "); o = putn(o, SwitchToThread() >= 0, 10);
        emit(b, o);
    }
    {
        long long q1 = 0, q2 = 0, fq = 0; QueryPerformanceCounter(&q1); QueryPerformanceCounter(&q2); QueryPerformanceFrequency(&fq);
        u64 ft = 0; GetSystemTimeAsFileTime(&ft);
        u16 st[8] = {0}; GetLocalTime(st);
        u32 tk = GetTickCount();
        o = put(b, "time: qpc frequency "); o = putn(o, static_cast<u64>(fq), 10); o = put(o, ", monotonic "); o = put(o, q2 >= q1 && q1 > 0 ? "yes" : "no");
        o = put(o, ", filetime after 2020 "); o = put(o, ft > 132223104000000000ull ? "yes" : "no");
        o = put(o, ", local year sane "); o = put(o, st[0] >= 2024 && st[0] < 2200 && st[1] >= 1 && st[1] <= 12 && st[3] >= 1 && st[3] <= 31 ? "yes" : "no");
        o = put(o, ", ticks "); o = put(o, tk != 0 ? "nonzero" : "zero");
        emit(b, o);
    }
    // ---- process / module / memory ----
    {
        void* self = GetModuleHandleA("cx.dll");
        void* pf = self ? GetProcAddress(self, "CxxExport") : nullptr;
        SetLastError(0); void* pm = self ? GetProcAddress(self, "NoSuchExport") : nullptr; u32 em = GetLastError();
        void* k32 = GetModuleHandleA("kernel32.dll");
        void* pk = k32 ? GetProcAddress(k32, "GetTickCount") : nullptr;
        SetLastError(0); void* pk2 = k32 ? GetProcAddress(k32, "NoSuchKernelThing") : nullptr; u32 ek = GetLastError();
        SetLastError(0); void* none = GetModuleHandleA("no_such.dll"); u32 en = GetLastError();
        void* mainimg = GetModuleHandleA(nullptr);
        o = put(b, "module: own handle "); o = putn(o, self != nullptr, 10); o = put(o, ", export called "); o = putn(o, pf ? reinterpret_cast<int (*)()>(pf)() : -1, 10);
        o = put(o, ", unknown export "); o = putn(o, pm != nullptr, 10); o = put(o, " error "); o = putn(o, em, 10);
        o = put(o, ", kernel32 handle "); o = putn(o, k32 != nullptr, 10); o = put(o, " GetTickCount found "); o = putn(o, pk != nullptr, 10);
        o = put(o, ", kernel32 unknown "); o = putn(o, pk2 != nullptr, 10); o = put(o, " error "); o = putn(o, ek, 10);
        o = put(o, ", missing module "); o = putn(o, none != nullptr, 10); o = put(o, " error "); o = putn(o, en, 10);
        o = put(o, ", main image "); o = putn(o, mainimg != nullptr, 10); o = put(o, ", debugger "); o = putn(o, IsDebuggerPresent(), 10);
        OutputDebugStringA("cxxrt debug string");
        emit(b, o);
    }
    {   // the four unwind entry points are also found by name on the KERNEL32 handle (the same ones the import binder gives)
        void* k32 = GetModuleHandleA("kernel32.dll");
        o = put(b, "module raw: RaiseException "); o = putn(o, GetProcAddress(k32, "RaiseException") != nullptr, 10);
        o = put(o, " RtlUnwindEx "); o = putn(o, GetProcAddress(k32, "RtlUnwindEx") != nullptr, 10);
        o = put(o, " RtlCaptureContext "); o = putn(o, GetProcAddress(k32, "RtlCaptureContext") != nullptr, 10);
        o = put(o, " RtlRestoreContext "); o = putn(o, GetProcAddress(k32, "RtlRestoreContext") != nullptr, 10);
        o = put(o, " RtlNoSuchThing "); o = putn(o, GetProcAddress(k32, "RtlNoSuchThing") != nullptr, 10);
        emit(b, o);
    }
    {
        void* h = GlobalAlloc(0x42, 100);   // GMEM_MOVEABLE | GMEM_ZEROINIT
        char* p = static_cast<char*>(GlobalLock(h));
        bool zero = p != nullptr; for (int i = 0; p && i < 100; i++) if (p[i]) zero = false;
        if (p) p[99] = 7;
        int un = GlobalUnlock(h);
        void* fr = GlobalFree(h);
        void* big = GlobalAlloc(0, ~0ull);
        void* al = _aligned_malloc(100, 64); bool aligned = (reinterpret_cast<u64>(al) & 63) == 0; if (al) *static_cast<char*>(al) = 1; _aligned_free(al);
        o = put(b, "global: lock "); o = putn(o, p != nullptr, 10); o = put(o, " zeroed "); o = putn(o, zero, 10); o = put(o, ", unlock "); o = putn(o, un >= 0, 10);
        o = put(o, ", free "); o = putn(o, fr == nullptr, 10); o = put(o, ", absurd size "); o = putn(o, big != nullptr, 10); o = put(o, ", aligned_malloc 64 "); o = putn(o, aligned, 10);
        emit(b, o);
    }
    {
        u16 w[32]; char n[32]; int bad = 0;
        const char* u8 = "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80";   // A, e-acute, euro, U+1F600
        int n1 = MultiByteToWideChar(65001, 0, u8, -1, w, 32);
        int n0 = MultiByteToWideChar(65001, 0, u8, -1, nullptr, 0);
        int back = WideCharToMultiByte(65001, 0, w, -1, n, 32, nullptr, nullptr);
        bool same = eq(n, u8);
        int small = MultiByteToWideChar(65001, 0, u8, -1, w, 3); u32 es = GetLastError();
        SetLastError(0); int cp = MultiByteToWideChar(932, 0, u8, -1, w, 32); u32 ec = GetLastError();
        SetLastError(0); int cp2 = WideCharToMultiByte(1252, 0, w, -1, n, 32, nullptr, nullptr); u32 ec2 = GetLastError();
        u16 lone[3] = {0xD800, 'x', 0}; int ln = WideCharToMultiByte(65001, 0, lone, -1, n, 32, nullptr, nullptr);
        bad = (static_cast<unsigned char>(n[0]) == 0xEF && static_cast<unsigned char>(n[1]) == 0xBF && static_cast<unsigned char>(n[2]) == 0xBD && n[3] == 'x');
        int acp = MultiByteToWideChar(0, 0, "hi", -1, w, 32);
        o = put(b, "multibyte: utf8 to utf16 "); o = putn(o, n1, 10); o = put(o, " (sizing "); o = putn(o, n0, 10); o = put(o, ", surrogates "); o = putn(o, w[3] == 0xD83D && w[4] == 0xDE00, 10);
        o = put(o, "), back "); o = putn(o, back, 10); o = put(o, " same "); o = putn(o, same, 10);
        o = put(o, ", too small "); o = putn(o, small, 10); o = put(o, " error "); o = putn(o, es, 10);
        o = put(o, ", code page 932 "); o = putn(o, cp, 10); o = put(o, " error "); o = putn(o, ec, 10);
        o = put(o, ", code page 1252 back "); o = putn(o, cp2, 10); o = put(o, " error "); o = putn(o, ec2, 10);
        o = put(o, ", lone surrogate gives U+FFFD "); o = putn(o, bad, 10); o = put(o, " in "); o = putn(o, ln, 10); o = put(o, ", CP_ACP "); o = putn(o, acp, 10);
        emit(b, o);
    }
    {   // flag validation, "<result>/<last error>": UTF-8 takes only MB_ERR_INVALID_CHARS (8) or WC_ERR_INVALID_CHARS (0x80)
        u16 w[32]; char n[32]; const char* u8 = "A\xc3\xa9"; u16 wi[3] = {'A', 0xE9, 0};
        SetLastError(0); int a1 = MultiByteToWideChar(65001, 4, u8, -1, w, 32); u32 ea1 = GetLastError();
        SetLastError(0); int a2 = MultiByteToWideChar(65001, 0x7777, u8, -1, w, 32); u32 ea2 = GetLastError();
        SetLastError(0); int a3 = MultiByteToWideChar(65001, 8, u8, -1, w, 32); u32 ea3 = GetLastError();
        SetLastError(0); int b1 = WideCharToMultiByte(65001, 4, wi, -1, n, 32, nullptr, nullptr); u32 eb1 = GetLastError();
        SetLastError(0); int b2 = WideCharToMultiByte(65001, 0x7777, wi, -1, n, 32, nullptr, nullptr); u32 eb2 = GetLastError();
        SetLastError(0); int b3 = WideCharToMultiByte(65001, 0x80, wi, -1, n, 32, nullptr, nullptr); u32 eb3 = GetLastError();
        SetLastError(0); int c1 = WideCharToMultiByte(0, 0x80, wi, -1, n, 32, nullptr, nullptr); u32 ec1 = GetLastError();
        SetLastError(0); int c2 = MultiByteToWideChar(0, 0x7777, u8, -1, w, 32); u32 ec2 = GetLastError();
        SetLastError(0); int c3 = MultiByteToWideChar(0, 8, u8, -1, w, 32); u32 ec3 = GetLastError();
        SetLastError(0); int c4 = WideCharToMultiByte(0, 0x400, wi, -1, n, 32, nullptr, nullptr); u32 ec4 = GetLastError();
        o = put(b, "multibyte flags: utf8 mb 4 "); o = rv(o, a1, ea1); o = put(o, ", mb 7777 "); o = rv(o, a2, ea2); o = put(o, ", mb 8 "); o = rv(o, a3, ea3);
        o = put(o, ", wc 4 "); o = rv(o, b1, eb1); o = put(o, ", wc 7777 "); o = rv(o, b2, eb2); o = put(o, ", wc 80 "); o = rv(o, b3, eb3);
        o = put(o, "; acp wc 80 "); o = rv(o, c1, ec1); o = put(o, ", mb 7777 "); o = rv(o, c2, ec2); o = put(o, ", mb 8 "); o = rv(o, c3, ec3); o = put(o, ", wc 400 "); o = rv(o, c4, ec4);
        emit(b, o);
    }
    // ---- CRT strings and conversions ----
    {
        char buf[64]; buf[0] = 0;
        strncpy(buf, "abcdef", 3); buf[3] = 0; strcat(buf, "XY");
        char* d = _strdup("dup me");
        char* e1; long long ll = strtoll("-9000000000xyz", &e1, 10);
        char* e2; u32 ul = strtoul("ff zz", &e2, 16);
        char* e3; u64 ull = strtoull("18446744073709551615", &e3, 10);
        char* e4; int lo = strtol("0x1F", &e4, 0);
        char* e5; float tf = strtof("2.5e1rest", &e5);
        o = put(b, "strings: strchr "); o = putn(o, strchr("hello", 'l') - "hello", 10); o = put(o, " strstr "); o = putn(o, strstr("hello", "llo") - "hello", 10);
        o = put(o, " missing "); o = putn(o, strstr("hello", "z") == nullptr, 10); o = put(o, " strnlen "); o = putn(o, strnlen("hello", 3), 10);
        o = put(o, " ["); o = put(o, buf); o = put(o, "] dup ["); o = put(o, d); o = put(o, "] nicmp "); o = putn(o, _strnicmp("HeLLo", "hellX", 4), 10);
        o = put(o, " atoi "); o = puts_(o, atoi("-123")); o = put(o, " atof*100 "); o = puts_(o, static_cast<long long>(atof("2.75") * 100));
        o = put(o, " strtoll "); o = puts_(o, ll); o = put(o, " end "); o = putn(o, e1 - "-9000000000xyz", 10);
        o = put(o, " strtoul "); o = putn(o, ul, 10); o = put(o, " end "); o = putn(o, e2 - "ff zz", 10);
        o = put(o, " strtoull "); o = putn(o, ull, 16); o = put(o, " strtol "); o = putn(o, lo, 10); o = put(o, " end "); o = putn(o, e4 - "0x1F", 10);
        o = put(o, " strtof "); o = putn(o, static_cast<u64>(tf), 10); o = put(o, " end "); o = putn(o, e5 - "2.5e1rest", 10);
        emit(b, o);
    }
    {
        int* en = _errno(); *en = 0; SetLastError(0);
        char* se = strerror(2); char* se2 = strerror(22);
        int arr[6] = {5, 3, 9, -1, 7, 3}; qsort(arr, 6, sizeof(int), cmp_int);
        char* dec = static_cast<char*>(localeconv());
        o = put(b, "utility: errno ptr "); o = putn(o, en != nullptr && _errno() == en, 10);
        o = put(o, ", strerror(2) ["); o = put(o, se); o = put(o, "] strerror(22) ["); o = put(o, se2); o = put(o, "]");
        o = put(o, ", qsort "); for (int i = 0; i < 6; i++) { o = puts_(o, arr[i]); *o++ = ','; }
        o = put(o, " decimal point ["); o = put(o, dec && *reinterpret_cast<char**>(dec) ? *reinterpret_cast<char**>(dec) : "?");
        o = put(o, "], codepage "); o = putn(o, ___lc_codepage_func(), 10); o = put(o, ", mb_cur_max "); o = putn(o, ___mb_cur_max_func(), 10);
        emit(b, o);
    }
    {
        u16 w; const char* e = "\xe2\x82\xac"; u64 r = mbrtowc(&w, e, 3, nullptr);
        u16 ws[16]; const char* src = "ab\xf0\x9f\x98\x80"; u64 n = mbsrtowcs(ws, &src, 16, nullptr);
        char mb[8]; u64 wr = wcrtomb(mb, 0x20AC, nullptr);
        o = put(b, "mbcs: mbrtowc "); o = putn(o, r, 10); o = put(o, " unit "); o = putn(o, w, 16);
        o = put(o, ", mbsrtowcs "); o = putn(o, n, 10); o = put(o, " pair "); o = putn(o, ws[2], 16); o = put(o, ","); o = putn(o, ws[3], 16); o = put(o, " src consumed "); o = putn(o, src == nullptr, 10);
        o = put(o, ", wcrtomb "); o = putn(o, wr, 10); o = put(o, " "); o = putn(o, static_cast<unsigned char>(mb[0]), 16); o = put(o, " "); o = putn(o, static_cast<unsigned char>(mb[1]), 16); o = put(o, " "); o = putn(o, static_cast<unsigned char>(mb[2]), 16);
        emit(b, o);
    }
    // ---- wide strings ----
    {
        static const u16 abc[] = {'a', 'b', 'c', 0};
        static const u16 neg[] = {'-', '4', '2', 'x', 0};
        static const u16 big[] = {'4', '0', '0', '0', '0', '0', '0', '0', '0', '0', 0};
        static const u16 dbl[] = {'2', '.', '5', 'e', '1', '!', 0};
        u16* e1; int l = wcstol(neg, &e1, 10);
        long long ll = wcstoll(neg, nullptr, 10);
        u16* e3; u64 ull = wcstoull(big, &e3, 10);
        u16* e4; double d = wcstod(dbl, &e4);
        o = put(b, "wide: wcslen "); o = putn(o, wcslen(abc), 10); o = put(o, " wcsnlen "); o = putn(o, wcsnlen(abc, 2), 10);
        o = put(o, " wcstol "); o = puts_(o, l); o = put(o, " end "); o = putn(o, static_cast<u64>(e1 - neg), 10);
        o = put(o, " wcstoll "); o = puts_(o, ll); o = put(o, " wcstoull "); o = putn(o, ull, 10); o = put(o, " end "); o = putn(o, static_cast<u64>(e3 - big), 10);
        o = put(o, " wcstoul "); o = putn(o, wcstoul(big, nullptr, 10), 10); o = put(o, " wcstod*10 "); o = puts_(o, static_cast<long long>(d * 10)); o = put(o, " end "); o = putn(o, static_cast<u64>(e4 - dbl), 10);
        emit(b, o);
    }
    {   // numeric text longer than 4096 units is consumed whole
        for (int i = 0; i < 5000; i++) g_digits[i] = '0';
        g_digits[4999] = '7'; g_digits[5000] = 0;
        u16 *l1, *l2, *l3, *l4; u32 ul = wcstoul(g_digits, &l1, 10);
        u64 v1 = wcstoull(g_digits, &l2, 10); long long v2 = wcstoll(g_digits, &l3, 10); int v3 = wcstol(g_digits, &l4, 10);
        for (int i = 0; i < 5000; i++) g_digits[i] = '0';
        const char* tail = ".25e1!!"; int k = 5000; while (*tail) g_digits[k++] = static_cast<u16>(*tail++);
        g_digits[k] = 0;
        u16* l5; double d = wcstod(g_digits, &l5);
        o = put(b, "wide long: wcstoull "); o = putn(o, v1, 10); o = put(o, " end "); o = putn(o, static_cast<u64>(l2 - g_digits), 10);
        o = put(o, " wcstoll "); o = putn(o, static_cast<u64>(v2), 10); o = put(o, " end "); o = putn(o, static_cast<u64>(l3 - g_digits), 10);
        o = put(o, " wcstol "); o = putn(o, static_cast<u64>(v3), 10); o = put(o, " end "); o = putn(o, static_cast<u64>(l4 - g_digits), 10);
        o = put(o, " wcstoul "); o = putn(o, ul, 10); o = put(o, " end "); o = putn(o, static_cast<u64>(l1 - g_digits), 10);
        o = put(o, " wcstod*10 "); o = putn(o, static_cast<u64>(d * 10), 10); o = put(o, " end "); o = putn(o, static_cast<u64>(l5 - g_digits), 10); o = put(o, " of "); o = putn(o, static_cast<u64>(k), 10);
        emit(b, o);
    }
    {   // stream calls on a file of the mod folder; check.sh reads wide.txt back
        char path[600]; o = put(path, g_mod); o = put(o, "\\wide.txt"); *o = 0;
        CFile* f = fopen(path, "wb");
        int r1 = f ? fputc('A', f) : -9;
        int r2 = f ? fputs("bc", f) : -9;
        int t1 = f ? ftell(f) : -9;
        u32 w1 = f ? fputwc(0x00E9, f) : 0;
        u32 w2 = f ? fputwc(0xD83D, f) : 0; u32 w3 = f ? fputwc(0xDE00, f) : 0;     // a surrogate pair, one unit at a time
        static const u16 fmt[] = {'[', '%', 'd', ',', '%', 'l', 's', ',', '%', 's', ',', '%', 'c', ']', 0};
        static const u16 wstr[] = {0x20AC, 'x', 0};
        static const u16 wstr2[] = {'w', 0xD83D, 0xDE00, 0};
        int vr = f ? vfw(f, fmt, 42, wstr, wstr2, static_cast<int>(0xE9)) : -9;
        int fl = f ? fflush(f) : -9;
        _lock_file(f); _unlock_file(f);
        int t2 = f ? ftell(f) : -9;
        int sk = f ? fseek(f, 1, 0) : -9; int t3 = f ? ftell(f) : -9;
        char rb[4] = {0};
        if (f) fclose(f);
        // the wide-path open: a missing file in the mod folder, and the one just written
        u16 wp[600]; { u64 n = 0; for (const char* p = path; *p; p++) wp[n++] = static_cast<unsigned char>(*p); wp[n] = 0; }
        static const u16 mrb[] = {'r', 'b', 0};
        CFile* g = _wfopen(wp, mrb);
        if (g) { fread(rb, 1, 3, g); fclose(g); }
        o = put(b, "stdio: fputc "); o = putn(o, static_cast<u64>(r1), 10); o = put(o, " fputs "); o = putn(o, static_cast<u64>(r2 >= 0), 10); o = put(o, " ftell "); o = putn(o, static_cast<u64>(t1), 10);
        o = put(o, " fputwc "); o = putn(o, w1, 16); o = put(o, " "); o = putn(o, w2, 16); o = put(o, " "); o = putn(o, w3, 16);
        o = put(o, " vfwprintf "); o = putn(o, static_cast<u64>(vr), 10); o = put(o, " fflush "); o = putn(o, static_cast<u64>(fl), 10);
        o = put(o, " ftell "); o = putn(o, static_cast<u64>(t2), 10); o = put(o, " fseek "); o = putn(o, static_cast<u64>(sk), 10); o = put(o, " ftell "); o = putn(o, static_cast<u64>(t3), 10);
        o = put(o, " _wfopen read ["); o = put(o, rb); o = put(o, "]");
        emit(b, o);
    }
    {   // fputs / fputc on a stream the DLL never opened: refused
        o = put(b, "stdio refusals: fputc on a bad stream "); o = puts_(o, fputc('x', reinterpret_cast<CFile*>(0x1000)));
        o = put(o, " fflush "); o = puts_(o, fflush(reinterpret_cast<CFile*>(0x1000)));
        o = put(o, " fputwc "); o = putn(o, fputwc('x', reinterpret_cast<CFile*>(0x1000)), 16);
        emit(b, o);
    }
    // ---- sscanf ----
    {
        int a = 0; char s[8] = {0}; float f = 0;
        int r = vscan("12 ab 3.5", "%d %2s %f", &a, s, &f);
        o = put(b, "sscanf: "); o = putn(o, static_cast<u64>(r), 10); o = put(o, " ["); o = putn(o, static_cast<u64>(a), 10); o = put(o, "] ["); o = put(o, s); o = put(o, "] ["); o = putn(o, static_cast<u64>(f * 10), 10); o = put(o, "]");
        int x = 0; int r2 = vscan("7 5", "%d %*d%%", &x);   // (a skipped one and an escaped percent count for no slot)
        int* errp = _errno(); *errp = 0;
        int sink[17]; for (int i = 0; i < 17; i++) sink[i] = 0;
        int r3 = vscan("1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17", "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                       &sink[0], &sink[1], &sink[2], &sink[3], &sink[4], &sink[5], &sink[6], &sink[7], &sink[8], &sink[9], &sink[10], &sink[11], &sink[12], &sink[13], &sink[14], &sink[15], &sink[16]);
        int written = 0; for (int i = 0; i < 17; i++) written += sink[i] != 0;
        o = put(o, "; skipped/percent "); o = puts_(o, r2); o = put(o, " x "); o = putn(o, static_cast<u64>(x), 10);
        o = put(o, "; 17 conversions "); o = puts_(o, r3); o = put(o, " errno "); o = putn(o, static_cast<u64>(*errp), 10); o = put(o, " written "); o = putn(o, static_cast<u64>(written), 10);
        int sink16[16]; for (int i = 0; i < 16; i++) sink16[i] = 0;
        int r4 = vscan("1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16", "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                       &sink16[0], &sink16[1], &sink16[2], &sink16[3], &sink16[4], &sink16[5], &sink16[6], &sink16[7], &sink16[8], &sink16[9], &sink16[10], &sink16[11], &sink16[12], &sink16[13], &sink16[14], &sink16[15]);
        o = put(o, "; 16 conversions "); o = puts_(o, r4); o = put(o, " last "); o = putn(o, static_cast<u64>(sink16[15]), 10);
        emit(b, o);
    }
    {   // conversions the format rewriting passes through, and the limits
        int a = 0, nn = -1; int r1 = vscan("12 34", "%d%n", &a, &nn);
        u64 ptr = 0; int r2 = vscan("0x1f", "%p", &ptr);
        int x = 0; int r3 = vscan("5 6", "%*d %d", &x);
        char st[8] = {0}; int r4 = vscan("xyz]a", "%[^]a]", st);
        char hs[8] = {0}; int r5 = vscan("abc", "%hs", hs);
        long long i64 = 0; int r6 = vscan("-9000000000", "%I64d", &i64);
        u64 zu = 0; int r7 = vscan("123456789012", "%zu", &zu);
        signed char hh = 0; int r8 = vscan("100", "%hhd", &hh);
        char wb[32]; for (int i = 0; i < 32; i++) wb[i] = 0x55;
        int r9 = vscan("abcdefghij", "%100s", wb);
        int touched = 0; for (int i = 0; i < 32; i++) touched += wb[i] != 0x55;
        int d0 = 0; char c0[4] = {0};
        int f1 = vscan("1", "%1$d", &d0); int f2 = vscan("a", "%lc", c0); int f3 = vscan("a", "%[]", c0);
        int sk[16]; for (int i = 0; i < 16; i++) sk[i] = 0;
        int r10 = vscan("1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24",
                        "%d %*d %d %*d %d %*d %d %*d %d %*d %d %*d %d %*d %d %*d %d %d %d %d %d %d %d %d",
                        &sk[0], &sk[1], &sk[2], &sk[3], &sk[4], &sk[5], &sk[6], &sk[7], &sk[8], &sk[9], &sk[10], &sk[11], &sk[12], &sk[13], &sk[14], &sk[15]);
        int ln = 0; int r11 = vscan_len("12345", 2, "%d", &ln);
        o = put(b, "sscanf more: n "); o = puts_(o, r1); o = put(o, " "); o = putn(o, static_cast<u64>(nn), 10);
        o = put(o, ", p "); o = puts_(o, r2); o = put(o, " "); o = putn(o, ptr, 16);
        o = put(o, ", skip "); o = puts_(o, r3); o = put(o, " "); o = putn(o, static_cast<u64>(x), 10);
        o = put(o, ", set "); o = puts_(o, r4); o = put(o, " ["); o = put(o, st); o = put(o, "]");
        o = put(o, ", hs "); o = puts_(o, r5); o = put(o, " ["); o = put(o, hs); o = put(o, "]");
        o = put(o, ", I64 "); o = puts_(o, r6); o = put(o, " "); o = puts_(o, i64);
        o = put(o, ", zu "); o = puts_(o, r7); o = put(o, " "); o = putn(o, zu, 10);
        o = put(o, ", hhd "); o = puts_(o, r8); o = put(o, " "); o = puts_(o, hh);
        o = put(o, ", wide width "); o = puts_(o, r9); o = put(o, " wrote "); o = putn(o, static_cast<u64>(touched), 10);
        o = put(o, ", refused "); o = puts_(o, f1); o = put(o, " "); o = puts_(o, f2); o = put(o, " "); o = puts_(o, f3);
        o = put(o, ", mixed "); o = puts_(o, r10); o = put(o, " second "); o = putn(o, static_cast<u64>(sk[1]), 10); o = put(o, " last "); o = putn(o, static_cast<u64>(sk[15]), 10);
        o = put(o, ", len "); o = puts_(o, r11); o = put(o, " "); o = putn(o, static_cast<u64>(ln), 10);
        emit(b, o);
    }
    // ---- float: bit patterns, and a callee-saved register must survive ----
    {
        o = put(b, "float:");
        o = put(o, " sinf "); o = hexf(o, sinf(fb(1.25f)));
        o = put(o, " cosf "); o = hexf(o, cosf(fb(0.75f)));
        o = put(o, " acosf "); o = hexf(o, acosf(fb(0.3f)));
        o = put(o, " atan2f "); o = hexf(o, atan2f(fb(1.5f), fb(-2.5f)));
        o = put(o, " ceilf "); o = hexf(o, ceilf(fb(2.1f)));
        o = put(o, " fmodf "); o = hexf(o, fmodf(fb(10.5f), fb(3.25f)));
        o = put(o, " logf "); o = hexf(o, logf(fb(7.5f)));
        o = put(o, " powf "); o = hexf(o, powf(fb(1.7f), fb(2.9f)));
        o = put(o, " sqrtf "); o = hexf(o, sqrtf(fb(2.0f)));
        volatile double d1 = 12.5, d2 = 1.0001, d3 = 12345.5;
        o = put(o, " log "); o = hexd(o, log(d1));
        o = put(o, " pow "); o = hexd(o, pow(d2, d3));
        emit(b, o);
    }
    {   // (one asm block: set xmm6, call sinf on 0.5f, read xmm6; the compiler must not touch it in between)
        u64 after; u64 pat = 0x1122334455667788ull; u32 half = 0x3f000000u;
        void* fn = reinterpret_cast<void*>(sinf);
        asm volatile("movq %[p], %%xmm6\n\t"
                     "movd %[h], %%xmm0\n\t"
                     "mov %%rsp, %%r12\n\t"
                     "sub $48, %%rsp\n\t"
                     "and $-16, %%rsp\n\t"
                     "call *%[f]\n\t"
                     "mov %%r12, %%rsp\n\t"
                     "movq %%xmm6, %[o]"
                     : [o] "=&r"(after)
                     : [p] "r"(pat), [h] "r"(half), [f] "r"(fn)
                     : "rax", "rcx", "rdx", "r8", "r9", "r10", "r11", "r12", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "memory", "cc");
        o = put(b, "float: xmm6 survives "); o = putn(o, after == pat, 10);
        emit(b, o);
    }
    return 1;
}

extern "C" int DllMain(void*, unsigned long, void*) { return 1; }

// A pointer to itself: gives the image a base relocation, which the loader needs when it is not mapped at its ImageBase.
extern "C" void* const g_cxxrt_reloc_anchor = (void*)&g_cxxrt_reloc_anchor;

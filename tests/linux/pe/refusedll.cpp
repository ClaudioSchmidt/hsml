// A mod DLL whose HsmlInit is refused (it returns 0) while a thread it started inside HsmlInit goes on running (check.sh, the
// threads section; loader/linux/pe/tls.cpp tls_refuse). The thread keeps a value in its static TLS and, in a loop, makes a shim
// call (TlsGetValue, which syncs the thread with the TLS registry) and reads the value back: if the loader freed the thread's TLS block when it turned the DLL down, the next shim
// call would have replaced it with a new block (the value gone) or left a dangling pointer (a crash). The thread writes its
// verdict to the file thr-events: "refuse-loop-done <wrong reads> <rounds>".
#include "hsml.h"

typedef unsigned long long u64;
typedef unsigned u32;
typedef void* H;

extern "C" {
__declspec(dllimport) H CreateThread(void*, u64, unsigned long (*)(void*), void*, u32, u32*);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) void Sleep(u32);
__declspec(dllimport) u32 TlsAlloc(void);
__declspec(dllimport) void* TlsGetValue(u32);
unsigned _tls_index = 0;
extern char __tls_start__ asm("___tls_start__");
extern char __tls_end__ asm("___tls_end__");
}

static long long sc(long long n, long long a, long long b, long long c, long long d) {
    register long long r10 asm("r10") = d;
    long long r;
    asm volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}
static char* put(char* o, const char* s) { while (*s) *o++ = *s++; return o; }
static char* putn(char* o, unsigned long long v) {
    char t[24]; int n = 0;
    do { t[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v);
    while (n) *o++ = t[--n];
    return o;
}

__attribute__((section(".tls"), used)) static int tls_val = 7;
static int* tls_ptr() {
    char* arr; asm volatile("movq %%gs:0x58,%0" : "=r"(arr));
    char* block = *reinterpret_cast<char**>(arr + 8ull * _tls_index);
    return reinterpret_cast<int*>(block + (&reinterpret_cast<char&>(tls_val) - &__tls_start__));
}

static void event(const char* a, long long n, long long m) {
    char b[96], *o = put(b, a); *o++ = ' '; o = putn(o, static_cast<unsigned long long>(n)); *o++ = ' ';
    o = putn(o, static_cast<unsigned long long>(m)); *o++ = '\n';
    long long fd = sc(257, -100, reinterpret_cast<long long>("thr-events"), 0x441, 0644);   // O_WRONLY|O_CREAT|O_APPEND
    if (fd >= 0) { sc(1, fd, reinterpret_cast<long long>(b), o - b, 0); sc(3, fd, 0, 0, 0); }
}

struct TlsDir { u64 start, end, index, callbacks; unsigned zeroFill, chars; };
extern "C" { __attribute__((section(".rdata$T"))) extern const TlsDir _tls_used; }
__attribute__((used, section(".rdata$T"))) extern const TlsDir _tls_used = {
    reinterpret_cast<u64>(&__tls_start__), reinterpret_cast<u64>(&__tls_end__), reinterpret_cast<u64>(&_tls_index), 0, 64, 0};

static volatile int g_ready;
static u32 g_idx;
static unsigned long __stdcall Looper(void*) {
    *tls_ptr() = 4242;
    g_ready = 1;
    long long wrong = 0;
    const int rounds = 120;
    for (int i = 0; i < rounds; i++) {
        Sleep(2);
        TlsGetValue(g_idx);          // a shim call that syncs the thread with the loader's TLS registry (Sleep does not)
        if (*tls_ptr() != 4242) wrong++;
    }
    event("refuse-loop-done", wrong, rounds);
    return 0;
}

extern "C" int __stdcall DllMain(void*, unsigned long, void*) { return 1; }

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi*, const char*) {
    g_idx = TlsAlloc();
    H t = CreateThread(nullptr, 0, Looper, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    for (int i = 0; i < 2000 && !g_ready; i++) Sleep(1);   // (the thread has its value set and has run)
    Sleep(20);                                              // (and has made a few shim calls while the DLL was still accepted)
    return 0;                                               // refused
}

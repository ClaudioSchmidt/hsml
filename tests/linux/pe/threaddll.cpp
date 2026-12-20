// A mod DLL for the thread cases of check.sh (loader/linux/pe/threads.cpp): freestanding, native static TLS directory
// (a counter that starts at 7), a callback, FLS with a destructor. HsmlInit starts threads (_beginthreadex, CreateThread,
// ExitThread, _endthreadex), waits for them, uses events, a semaphore, DuplicateHandle, FlsFree over two threads and the
// refused calls, and logs each result as a "[thr] ..." line. The TLS callback, the FLS destructors and the thread
// bodies append to the file thr-events, in the order they run: check.sh compares that order.
//   S_NOSUSPEND  (a build of its own) only SuspendThread, twice: the loader says so once for this mod
#include "hsml.h"

typedef unsigned long long u64;
typedef unsigned u32;
typedef void* H;

extern "C" {
__declspec(dllimport) unsigned long GetLastError(void);
__declspec(dllimport) void SetLastError(unsigned long);
__declspec(dllimport) u32 FlsAlloc(void*);
__declspec(dllimport) int FlsSetValue(u32, void*);
__declspec(dllimport) int FlsFree(u32);
__declspec(dllimport) H CreateThread(void*, u64, unsigned long (*)(void*), void*, u32, u32*);
__declspec(dllimport) void ExitThread(u32);
__declspec(dllimport) H GetCurrentThread(void);
__declspec(dllimport) u32 GetCurrentThreadId(void);
__declspec(dllimport) u32 GetThreadId(H);
__declspec(dllimport) H GetCurrentProcess(void);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) u32 WaitForSingleObject(H, u32);
__declspec(dllimport) u32 WaitForMultipleObjects(u32, const H*, int, u32);
__declspec(dllimport) H CreateEventA(void*, int, int, const char*);
__declspec(dllimport) int SetEvent(H);
__declspec(dllimport) int ResetEvent(H);
__declspec(dllimport) H CreateSemaphoreA(void*, long, long, const char*);
__declspec(dllimport) int ReleaseSemaphore(H, long, long*);
__declspec(dllimport) int DuplicateHandle(H, H, H, H*, u32, int, u32);
__declspec(dllimport) int GetHandleInformation(H, u32*);
__declspec(dllimport) u32 SuspendThread(H);
__declspec(dllimport) u32 ResumeThread(H);
__declspec(dllimport) int GetThreadContext(H, void*);
__declspec(dllimport) int GetExitCodeThread(H, u32*);
__declspec(dllimport) int SetThreadPriority(H, int);
__declspec(dllimport) int GetThreadPriority(H);
__declspec(dllimport) H OpenProcess(u32, int, u32);
__declspec(dllimport) u32 GetCurrentProcessId(void);
__declspec(dllimport) int GetProcessAffinityMask(H, u64*, u64*);
__declspec(dllimport) int SetProcessAffinityMask(H, u64);
__declspec(dllimport) void Sleep(u32);
__declspec(dllimport) u64 _beginthreadex(void*, u32, u32 (*)(void*), void*, u32, u32*);
__declspec(dllimport) void _endthreadex(u32);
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
static char* putn(char* o, unsigned long long v, int base) {
    char t[24]; int n = 0;
    do { t[n++] = "0123456789abcdef"[v % static_cast<unsigned>(base)]; v /= static_cast<unsigned>(base); } while (v);
    while (n) *o++ = t[--n];
    return o;
}
static char* putsn(char* o, long long v) { if (v < 0) { *o++ = '-'; v = -v; } return putn(o, static_cast<unsigned long long>(v), 10); }

__attribute__((section(".tls"), used)) static int tls_cnt = 7;
static char* tls_block() {
    char* arr; asm volatile("movq %%gs:0x58,%0" : "=r"(arr));
    return *reinterpret_cast<char**>(arr + 8ull * _tls_index);
}
static int* tls_counter() { return reinterpret_cast<int*>(tls_block() + (&reinterpret_cast<char&>(tls_cnt) - &__tls_start__)); }

static void event(const char* a, long long n, long long m) {   // one line of thr-events: "<a> <n> <m>"
    char b[96], *o = put(b, a); *o++ = ' '; o = putsn(o, n); *o++ = ' '; o = putsn(o, m); *o++ = '\n';
    long long fd = sc(257, -100, reinterpret_cast<long long>("thr-events"), 0x441, 0644);   // O_WRONLY|O_CREAT|O_APPEND
    if (fd >= 0) { sc(1, fd, reinterpret_cast<long long>(b), o - b, 0); sc(3, fd, 0, 0, 0); }
}
static void __stdcall TlsCb(void*, unsigned long reason, void*) {
#ifdef S_NOSUSPEND
    (void)reason; return;      // (the other build's threads attach here too: only the main DLL's callbacks are counted)
#endif
    if (reason == 1) return;   // (process attach: before the counter's block has anything to say)
    event("tls-callback", static_cast<long long>(reason), *tls_counter());
    if (reason == 3 && *tls_counter() == 109) { *tls_counter() = 0; event("detach-exit", 0, 0); ExitThread(6); }   // (ExitThread from a detach callback: ends this callback only)
    if (reason == 2) *tls_counter() = 1007;   // (the mark "the attach callback ran on this thread": the body prints it)
}
__attribute__((used)) static void (__stdcall* const g_tlsCbs[])(void*, unsigned long, void*) = {TlsCb, nullptr};
struct TlsDir { u64 start, end, index, callbacks; unsigned zeroFill, chars; };
extern "C" { __attribute__((section(".rdata$T"))) extern const TlsDir _tls_used; }
__attribute__((used, section(".rdata$T"))) extern const TlsDir _tls_used = {
    reinterpret_cast<u64>(&__tls_start__), reinterpret_cast<u64>(&__tls_end__), reinterpret_cast<u64>(&_tls_index),
    reinterpret_cast<u64>(g_tlsCbs), 64, 0};

static const HsmlApi* g_api;
static void say(const char* a, long long v) { char b[160], *o = put(b, a); o = putsn(o, v); *o = 0; g_api->Log("thr", b); }

#ifndef S_NOSUSPEND
static u32 g_fls, g_fls2;
static void __stdcall FlsDtor(void* v) { event("fls-dtor", reinterpret_cast<long long>(v), 0); }
static void __stdcall FlsDtor2(void* v) { event("fls2-dtor", reinterpret_cast<long long>(v), 0); }
static u32 g_fls3;
static void __stdcall FlsDtor3(void*) { event("fls3-exit", 0, 0); ExitThread(5); }   // ExitThread from an Fls destructor

// the thread bodies: the argument is the tag (1, 2, 3, 4). Each sets its own tag in its own TLS counter and its own FLS value
static void body(long long tag) {
    event("thread-start", tag, *tls_counter());   // (the counter starts at 7 for every thread: the template)
    *tls_counter() = static_cast<int>(100 + tag);
    FlsSetValue(g_fls, reinterpret_cast<void*>(tag));
    event("thread-body", tag, *tls_counter());
}
static u32 __stdcall ThreadA(void* a) { body(reinterpret_cast<long long>(a)); return 41; }                     // _beginthreadex
static unsigned long __stdcall ThreadB(void* a) { body(reinterpret_cast<long long>(a)); return 42; }          // CreateThread
static unsigned long __stdcall ThreadX(void* a) { body(reinterpret_cast<long long>(a)); ExitThread(77); return 1; }
static u32 __stdcall ThreadE(void* a) { body(reinterpret_cast<long long>(a)); _endthreadex(88); return 1; }
static u32 __stdcall ThreadXF(void* a) { body(reinterpret_cast<long long>(a)); FlsSetValue(g_fls3, reinterpret_cast<void*>(1)); return 33; }
static u32 __stdcall ThreadXD(void* a) { body(reinterpret_cast<long long>(a)); return 34; }   // (its detach callback calls ExitThread)
static H g_ev[2];
static unsigned long __stdcall ThreadSetter(void*) { Sleep(40); SetEvent(g_ev[0]); Sleep(20); SetEvent(g_ev[1]); return 0; }
static H g_ready, g_go;
static volatile long g_val, g_ran, g_seen;
static unsigned long __stdcall ThreadS(void* a) {   // started suspended: reads what the creator set after CreateThread returned
    g_ran = 1; g_seen = g_val; body(reinterpret_cast<long long>(a)); return 61;
}
static unsigned long __stdcall ThreadFls(void*) {   // the second thread of the FlsFree case
    FlsSetValue(g_fls2, reinterpret_cast<void*>(5));
    SetEvent(g_ready);
    WaitForSingleObject(g_go, 10000);
    return 0;
}
static unsigned long __stdcall ThreadWait(void*) { WaitForSingleObject(g_go, 10000); return 5; }
#endif

extern "C" int __stdcall DllMain(void*, unsigned long reason, void*) {
    if (reason == 1) {
        long long fd = sc(257, -100, reinterpret_cast<long long>("marker-thr"), 0x241, 0644);
        if (fd >= 0) sc(3, fd, 0, 0, 0);
    }
    return 1;
}

// What the DLL does with threads runs from a hooked game function, after the core accepted the DLL: only then do its threads
// get DLL_THREAD_ATTACH (the core turns a DLL's TLS callbacks on when HsmlInit has returned non-zero). The stand-in calls it.
static int run(void);
#ifndef S_NOSUSPEND
typedef u64 (*Fn4)(void*, u64, u64, u64);
static Fn4 g_next;
static u64 Det(void* c, u64 a, u64 b, u64 d) {
    static int once = 0;
    if (!once) { once = 1; run(); }
    return g_next(c, a, b, d);
}
#endif
// a thread started and waited for inside HsmlInit itself: its attach callback must run before its routine (as on Windows,
// where a DLL's TLS is live before its entry point), and the wait must not deadlock
#ifndef S_NOSUSPEND
static u32 __stdcall ThreadI(void* a) { body(reinterpret_cast<long long>(a)); return 45; }
#endif
extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
#ifdef S_NOSUSPEND
    return run();   // (the refused-call variant has no threads: it answers from HsmlInit)
#else
    g_fls = FlsAlloc(reinterpret_cast<void*>(FlsDtor));
    u32 ti = 0;
    H it = reinterpret_cast<H>(_beginthreadex(nullptr, 0, ThreadI, reinterpret_cast<void*>(5), 0, &ti));
    say("init thread wait ", WaitForSingleObject(it, 10000));
    u32 ci = 0; GetExitCodeThread(it, &ci);
    say("init thread exit code ", ci);
    CloseHandle(it);
    g_next = reinterpret_cast<Fn4>(api->Hook("thr", 0x80001000, reinterpret_cast<void*>(Det)));
    return g_next != nullptr;
#endif
}
static int run(void) {
    H me = GetCurrentThread();
#ifdef S_NOSUSPEND
    say("suspend1 ", static_cast<long long>(static_cast<int>(SuspendThread(me))));
    say("suspend2 ", static_cast<long long>(static_cast<int>(SuspendThread(me))));
    return 1;
#else
    // two threads, started the two ways; the creator waits for both (wait-all): the exit order has run before it returns
    u32 tidA = 0, tidB = 0;
    H a = reinterpret_cast<H>(_beginthreadex(nullptr, 0, ThreadA, reinterpret_cast<void*>(1), 0, &tidA));
    H b = CreateThread(nullptr, 0, ThreadB, reinterpret_cast<void*>(2), 0, &tidB);
    say("begin ok ", a != nullptr);
    say("create ok ", b != nullptr);
    say("tids differ and are set ", tidA != 0 && tidB != 0 && tidA != tidB && tidA != GetCurrentThreadId());
    say("GetThreadId matches ", GetThreadId(a) == tidA && GetThreadId(b) == tidB);
    H both[2] = {a, b};
    say("wait-all threads ", WaitForMultipleObjects(2, both, 1, 10000));
    event("wait-returned", 0, 0);
    u32 ca = 0, cb = 0;
    say("exit codes ", GetExitCodeThread(a, &ca) && GetExitCodeThread(b, &cb) ? static_cast<long long>(ca * 100 + cb) : -1);
    say("main thread's counter untouched ", *tls_counter());
    CloseHandle(a); CloseHandle(b);
    // ExitThread and _endthreadex
    u32 tx = 0, te = 0;
    H x = CreateThread(nullptr, 0, ThreadX, reinterpret_cast<void*>(3), 0, &tx);
    H e = reinterpret_cast<H>(_beginthreadex(nullptr, 0, ThreadE, reinterpret_cast<void*>(4), 0, &te));
    say("wait ExitThread ", WaitForSingleObject(x, 10000));
    say("wait _endthreadex ", WaitForSingleObject(e, 10000));
    u32 cx = 0, ce = 0;
    GetExitCodeThread(x, &cx); GetExitCodeThread(e, &ce);
    say("ExitThread code ", cx); say("_endthreadex code ", ce);
    CloseHandle(x); CloseHandle(e);
    event("exit-calls-done", 0, 0);
    // CREATE_SUSPENDED (the winpthreads shape): the thread has not run when CreateThread returns, sees what the creator sets
    // next, runs only after ResumeThread (which gives back the previous count, 1), and a second ResumeThread gives 0
    u32 ts = 0;
    H sus = CreateThread(nullptr, 0, ThreadS, reinterpret_cast<void*>(6), 4, &ts);
    say("suspended create ok ", sus != nullptr && ts != 0);
    g_val = 1234;
    Sleep(60);
    u32 cs = 0; GetExitCodeThread(sus, &cs);
    say("nothing ran before the resume ", g_ran == 0 && cs == 259);
    say("wait on the suspended thread (timeout) ", WaitForSingleObject(sus, 10));
    event("before-resume", 0, 0);
    say("ResumeThread of the suspended thread ", ResumeThread(sus));
    say("wait for it ", WaitForSingleObject(sus, 10000));
    say("it saw the value set after the create ", g_seen);
    cs = 0; GetExitCodeThread(sus, &cs);
    say("its exit code ", cs);
    say("ResumeThread of a thread not suspended ", ResumeThread(sus));
    CloseHandle(sus);
    // a suspended thread whose handle is closed and never resumed stays parked: it runs nothing (the tag 7 never shows up)
    H pk = CreateThread(nullptr, 0, ThreadS, reinterpret_cast<void*>(7), 4, nullptr);
    say("close the handle of a never-resumed thread ", CloseHandle(pk));
    Sleep(30);
    // events: wait-all over two manual-reset events a thread sets, then the timeout, then an auto-reset event
    g_ev[0] = CreateEventA(nullptr, 1, 0, nullptr);
    g_ev[1] = CreateEventA(nullptr, 1, 0, nullptr);
    say("wait-all not yet (timeout) ", WaitForMultipleObjects(2, g_ev, 1, 10));
    H st = CreateThread(nullptr, 0, ThreadSetter, nullptr, 0, nullptr);
    say("wait-all events ", WaitForMultipleObjects(2, g_ev, 1, 10000));
    say("wait-any on a set manual event ", WaitForMultipleObjects(2, g_ev, 0, 0));
    ResetEvent(g_ev[0]);
    say("wait-any after reset of 0 gives index ", WaitForMultipleObjects(2, g_ev, 0, 0));
    ResetEvent(g_ev[1]);
    say("wait-any none set ", WaitForMultipleObjects(2, g_ev, 0, 20));
    WaitForSingleObject(st, 10000); CloseHandle(st);
    H au = CreateEventA(nullptr, 0, 0, nullptr);
    SetEvent(au);
    say("auto-reset first wait ", WaitForSingleObject(au, 0));
    say("auto-reset second wait ", WaitForSingleObject(au, 0));
    say("wait on a bad handle ", WaitForSingleObject(reinterpret_cast<H>(0x77770), 0));
    say("... its error ", GetLastError());
    CloseHandle(au); CloseHandle(g_ev[0]); CloseHandle(g_ev[1]);
    // a semaphore released twice lets two waits through; the third times out
    H sem = CreateSemaphoreA(nullptr, 0, 10, nullptr);
    long prev = -1;
    say("release 2 ", ReleaseSemaphore(sem, 2, &prev));
    say("... previous count ", prev);
    say("sem wait 1 ", WaitForSingleObject(sem, 0));
    say("sem wait 2 ", WaitForSingleObject(sem, 0));
    say("sem wait 3 ", WaitForSingleObject(sem, 30));
    say("release 0 ", ReleaseSemaphore(sem, 0, nullptr));
    say("... its error ", GetLastError());
    say("release past the max ", ReleaseSemaphore(sem, 11, nullptr));
    say("... its error ", GetLastError());
    CloseHandle(sem);
    // wait-all takes nothing unless every object is ready: a semaphore holding 1 and an auto-reset event not set time out,
    // and the semaphore still has its count
    H sa = CreateSemaphoreA(nullptr, 1, 10, nullptr), ea = CreateEventA(nullptr, 0, 0, nullptr);
    H pair[2] = {sa, ea};
    say("wait-all over a ready semaphore and an unset auto-reset event (timeout) ", WaitForMultipleObjects(2, pair, 1, 30));
    say("the semaphore was not taken by it ", WaitForSingleObject(sa, 0));
    CloseHandle(sa); CloseHandle(ea);
    // ExitThread called from an Fls destructor and from a detach callback ends that callback only: the thread is still
    // marked done, with its own exit code, and the rest of its end ran
    g_fls3 = FlsAlloc(reinterpret_cast<void*>(FlsDtor3));
    H xf = reinterpret_cast<H>(_beginthreadex(nullptr, 0, ThreadXF, reinterpret_cast<void*>(8), 0, nullptr));
    say("wait for the thread whose Fls destructor calls ExitThread ", WaitForSingleObject(xf, 10000));
    u32 cxf = 0; GetExitCodeThread(xf, &cxf);
    say("... its exit code ", cxf);
    CloseHandle(xf);
    H xd = reinterpret_cast<H>(_beginthreadex(nullptr, 0, ThreadXD, reinterpret_cast<void*>(9), 0, nullptr));
    say("wait for the thread whose detach callback calls ExitThread ", WaitForSingleObject(xd, 10000));
    u32 cxd = 0; GetExitCodeThread(xd, &cxd);
    say("... its exit code ", cxd);
    CloseHandle(xd);
    event("exit-in-end-done", 0, 0);
    // a handle to this very thread (the game's, which the loader did not start): a running thread, so a timed wait times
    // out; closing the last handle frees the loader's object and a new one is made for the next handle
    H fd1 = nullptr, fd2 = nullptr;
    say("duplicate of the pseudo handle ", DuplicateHandle(GetCurrentProcess(), me, GetCurrentProcess(), &fd1, 0, 0, 2));
    say("its thread id is this thread's ", GetThreadId(fd1) == GetCurrentThreadId());
    say("a timed wait on it (this thread is running) ", WaitForSingleObject(fd1, 20));
    say("its exit code is still active ", [&] { u32 c = 0; GetExitCodeThread(fd1, &c); return c; }());
    say("close it ", CloseHandle(fd1));
    say("a new duplicate after the last close ", DuplicateHandle(GetCurrentProcess(), me, GetCurrentProcess(), &fd2, 0, 0, 2));
    say("... also times out ", WaitForSingleObject(fd2, 20));
    say("close the new one ", CloseHandle(fd2));
    // DuplicateHandle of a thread handle: both wait, closing one keeps the other
    g_go = CreateEventA(nullptr, 1, 0, nullptr);
    H w = CreateThread(nullptr, 0, ThreadWait, nullptr, 0, nullptr);
    H d = nullptr;
    say("duplicate ", DuplicateHandle(GetCurrentProcess(), w, GetCurrentProcess(), &d, 0, 0, 2));
    say("handles differ ", d != nullptr && d != w);
    u32 fl = 99;
    say("GetHandleInformation ", GetHandleInformation(d, &fl));
    say("... flags ", fl);
    say("the thread is still running (wait 10 ms) ", WaitForSingleObject(w, 10));
    CloseHandle(w);
    say("the duplicate waits after the other was closed (still running) ", WaitForSingleObject(d, 10));
    SetEvent(g_go);
    say("the duplicate waits for the end ", WaitForSingleObject(d, 10000));
    u32 cw = 0; GetExitCodeThread(d, &cw);
    say("... exit code ", cw);
    say("close the duplicate ", CloseHandle(d));
    say("close it again ", CloseHandle(d));
    say("... its error ", GetLastError());
    // the refused calls
    say("SuspendThread ", static_cast<long long>(static_cast<int>(SuspendThread(me))));
    say("... its error ", GetLastError());
    say("SuspendThread again ", static_cast<long long>(static_cast<int>(SuspendThread(me))));
    say("ResumeThread (running thread) ", static_cast<long long>(static_cast<int>(ResumeThread(me))));
    say("GetThreadContext ", GetThreadContext(me, nullptr));
    say("... its error ", GetLastError());
    // priority is recorded, process handles
    say("SetThreadPriority ", SetThreadPriority(me, 2));
    say("GetThreadPriority ", GetThreadPriority(me));
    H self = OpenProcess(0x1fffff, 0, GetCurrentProcessId());
    say("OpenProcess(own) ", self != nullptr);
    say("OpenProcess(other) ", OpenProcess(0x1fffff, 0, GetCurrentProcessId() + 1) != nullptr);
    say("... its error ", GetLastError());
    u64 pm = 0, sm = 0;
    say("GetProcessAffinityMask ", GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm));
    say("... a process mask is set and inside the system mask ", pm != 0 && (pm & ~sm) == 0);
    say("SetProcessAffinityMask(same) ", SetProcessAffinityMask(GetCurrentProcess(), pm));
    say("SetProcessAffinityMask(0) ", SetProcessAffinityMask(GetCurrentProcess(), 0));
    CloseHandle(self);
    // FlsFree runs the destructor for every thread's value: this thread's 9 and the other thread's 5
    g_fls2 = FlsAlloc(reinterpret_cast<void*>(FlsDtor2));
    g_ready = CreateEventA(nullptr, 1, 0, nullptr);
    ResetEvent(g_go);
    H t3 = CreateThread(nullptr, 0, ThreadFls, nullptr, 0, nullptr);
    WaitForSingleObject(g_ready, 10000);
    FlsSetValue(g_fls2, reinterpret_cast<void*>(9));
    say("FlsFree ", FlsFree(g_fls2));
    event("flsfree-returned", 0, 0);
    SetEvent(g_go);
    WaitForSingleObject(t3, 10000);
    event("fls-thread-done", 0, 0);
    CloseHandle(t3); CloseHandle(g_go); CloseHandle(g_ready);
    say("done ", 1);
    return 1;
#endif
}

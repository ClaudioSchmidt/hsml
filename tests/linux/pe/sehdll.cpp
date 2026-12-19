// A mod DLL for the exception-dispatch cases of check.sh (loader/linux/pe/unwind.cpp): hand-made frames in sehasm.S
// (every unwind-code kind, handlers, a chained entry) driven by the handlers here. One scenario per build, chosen with
// -DS_<NAME>; each one logs its steps with api->Log("seh", ...) and check.sh compares the sequence.
//   S_THREE   an exception accepted three frames up: termination handlers in order, every nonvolatile register back
//   S_CHAIN   the same through a frame whose unwind data is chained
//   S_RESUME  a cleanup handler (during the unwind) goes to its landing pad, which raises again (_Unwind_Resume's shape)
//   S_INNER   a handler raises another exception while the search is running; the frames above accept that one
//   S_DEEP    a handler that raises in every call: the nesting stops at 64
//   S_NOH     nobody handles it
//   S_CAP     nobody handles it, 10100 frames down
//   S_HZ      (with HZ_<n> in hostile.S) the same, through unwind data that is not what it should be
//   S_VU      RtlLookupFunctionEntry + RtlVirtualUnwind on a captured context
//   S_VUPC    RtlVirtualUnwind with an entry of this DLL and a control address outside it
//   S_TAMPER  (with HZ_TAMPER in hostile.S, whose .pdata is writable) the DLL edits its own function table after it was
//             published, then raises through it
//   S_NEST    RtlUnwindEx called from a termination handler that an RtlUnwindEx is running: NEST_LIM nested unwinds
//   S_CHLONG  a function whose unwind info is chained CHL_N times (chainlong.S)
//   S_FRR     a search that needs FR_N+2 frames to reach the handler, which continues the execution (the raise's frame cap)
//   S_FRU     the same, the handler unwinds to its frame (RtlUnwindEx's frame cap)
//   S_LJ      a handler leaves by longjmp (no RtlUnwindEx, no RtlRestoreContext), 70 times; then a handled raise and an
//             unhandled one: the records the escapes left are not counted as nesting
//   S_XSTALE  one escape by longjmp, then a handled raise from frames below it, with big locals filled with 0x41 over
//             the stack the escaped dispatch used (S_XSTALE0: the same without the pattern)
//   S_XGROW   70 escapes by longjmp, each from deeper frames than the one before, then a handled and an unhandled raise
//   S_POISON  like S_XSTALE, the stack below the escape filled with groups shaped like a record (PH: their phase)
//   S_MXCSR   RtlRestoreContext with a CONTEXT whose MxCsr has reserved bits set
//   S_TWO     two threads (CreateThread) each raise and catch, the first 2 rounds with both inside the dispatch at once (a barrier
//             in the accepting handler); in round 1 the second thread leaves its dispatch by longjmp while the first is
//             mid-dispatch; then 200 rounds without a barrier. The dispatch records are per thread: every raise is caught
//   S_CODES   frames with the 32-bit ALLOC_LARGE, SAVE_NONVOL_FAR, SAVE_XMM128_FAR and PUSH_MACHFRAME codes (sehasm.S)
#include "hsml.h"

typedef unsigned long long u64;
typedef unsigned u32;

#ifdef S_TWO
extern "C" {
__declspec(dllimport) void* CreateThread(void*, u64, unsigned long (__stdcall*)(void*), void*, u32, u32*);
__declspec(dllimport) u32 WaitForSingleObject(void*, u32);
__declspec(dllimport) void* CreateEventA(void*, int, int, const char*);
__declspec(dllimport) int SetEvent(void*);
__declspec(dllimport) u32 GetCurrentThreadId(void);
}
#endif
extern "C" {
__declspec(dllimport) void RaiseException(u32, u32, u32, const u64*);
__declspec(dllimport) void RtlUnwindEx(void*, void*, void*, void*, void*, void*);
__declspec(dllimport) void RtlCaptureContext(void*);
__declspec(dllimport) void RtlRestoreContext(void*, void*);
__declspec(dllimport) int VirtualProtect(void*, u64, unsigned long, unsigned long*);
__declspec(dllimport) void* RtlLookupFunctionEntry(u64, u64*, void*);
__declspec(dllimport) void* RtlVirtualUnwind(u32, u64, u64, void*, void*, void**, u64*, void*);
}

struct EXC { u32 code, flags; EXC* rec; void* addr; u32 n; u64 info[15]; };
struct DC { u64 ControlPc, ImageBase; void* FunctionEntry; u64 Establisher; u64 TargetIp; void* Ctx; void* Lang; void* Data; void* Hist; };

static const HsmlApi* g_api;
extern "C" {
void* g_callee;   // what top3 / top_nh call
void* g_land;     // where h_accept unwinds to
int g_quiet;      // S_TWO: the threads do not log (the order of their lines would not be fixed)
void seh_log(const char* s) { if (!g_quiet) g_api->Log("seh", s); }
void frameL();
void top3(); void top_nh(); void mid2(); void chn(); void frameB(); void frameC(); void frameD();
void raiser(); void recn(u32); void hz_raise();
void nestt(); void topc(); void fxA(); void chl();
extern char top3_land[], frameB_land[], nestt_land[], topc_land[];

#ifdef S_TWO
static void two_mid_dispatch();
#endif
int h_accept(EXC* r, void* est, void*, DC* dc) {
    if (r->flags & 2) { seh_log("BUG: the accepting handler was called during an unwind"); return 1; }
    seh_log("accept: search");
#ifdef S_TWO
    two_mid_dispatch();
#endif
    RtlUnwindEx(est, g_land, r, nullptr, dc->Ctx, dc->Hist);
    seh_log("BUG: RtlUnwindEx returned");
    return 1;
}
int h_term1(EXC* r, void*, void*, DC*) { seh_log((r->flags & 2) ? "term: mid1" : "BUG: term mid1 in the search"); return 1; }
int h_term2(EXC* r, void*, void*, DC*) { seh_log((r->flags & 2) ? "term: mid2" : "BUG: term mid2 in the search"); return 1; }
static int g_cl;
int h_cleanup(EXC* r, void* est, void*, DC* dc) {
    if (!(r->flags & 2)) { seh_log("BUG: cleanup handler in the search"); return 1; }
    if (g_cl++ == 0) {
        seh_log("cleanup: to its landing pad");
        RtlUnwindEx(est, frameB_land, r, nullptr, dc->Ctx, dc->Hist);
        seh_log("BUG: RtlUnwindEx returned");
    } else seh_log("cleanup: passes");
    return 1;
}
int h_inner(EXC* r, void*, void*, DC*) {
    if (r->flags & 2) return 1;
    if (r->code == 0xE0000001u) {
        seh_log("inner: raises another from the handler");
        RaiseException(0xE0000002u, 0, 0, nullptr);
        seh_log("BUG: RaiseException returned");
    } else seh_log("inner: the second exception passes");
    return 1;
}
#ifndef NEST_LIM
#define NEST_LIM 63
#endif
static u64 g_est;
static unsigned g_n;
// the bottom frame's handler of S_NEST: accepts, and starts the first unwind
int h_acc2(EXC* r, void* est, void*, DC* dc) {
    if (r->flags & 2) { seh_log("BUG: the accepting handler was called during an unwind"); return 1; }
    seh_log("accept: search");
    g_est = reinterpret_cast<u64>(est); g_n = 1;
    RtlUnwindEx(est, g_land, r, nullptr, dc->Ctx, dc->Hist);
    seh_log("BUG: RtlUnwindEx returned");
    return 1;
}
// the termination handler of the frame above the raiser: every unwind that reaches it starts another one (to the same
// target), NEST_LIM unwinds in all, each running inside the previous one's handler call
int h_nest(EXC* r, void*, void*, DC* dc) {
    if (!(r->flags & 2) || (r->flags & 0x20)) return 1;
    if (g_n < NEST_LIM) {
        g_n++;
        RtlUnwindEx(reinterpret_cast<void*>(g_est), g_land, r, nullptr, dc->Ctx, dc->Hist);
        seh_log("BUG: RtlUnwindEx returned");
    } else if (g_n == NEST_LIM) { g_n++; seh_log("nest: the deepest unwind is running"); }
    return 1;
}
// the handler of S_FRR: continues the execution after RaiseException
int h_cont(EXC* r, void*, void*, DC*) {
    if (r->flags & 2) return 1;
    seh_log("continue: search");
    return 0;
}
// the handler of S_LJ: leaves the dispatch by longjmp
static void* g_jb[5];
int h_lj(EXC* r, void*, void*, DC*) {
    if (r->flags & 2) return 1;
    __builtin_longjmp(g_jb, 1);
}
int h_always(EXC* r, void*, void*, DC*) {
    if (r->flags & 2) return 1;
    seh_log("deep: raise");
    RaiseException(0xE0000003u, 0, 0, nullptr);
    return 1;
}
}

#ifdef S_TWO
static void* g_start; static void* g_rdy[2]; static void* g_bar[2][2];
static u32 g_tid[2];
static volatile int g_round[2], g_ok[2], g_esc, g_bug;
static void* g_jb2[5];
// the accepting handler: in rounds 0 and 1 each thread says it is inside its dispatch and waits for the other to be
// inside its own; in round 1 the second thread then leaves by longjmp (its record stays behind)
static void two_mid_dispatch() {
    int role = GetCurrentThreadId() == g_tid[0] ? 0 : 1;
    int r = g_round[role];
    if (r > 1) return;
    SetEvent(g_bar[r][role]);
    if (WaitForSingleObject(g_bar[r][1 - role], 10000) != 0) g_bug++;
    if (role == 1 && r == 1) __builtin_longjmp(g_jb2, 1);
}
static unsigned long __stdcall two_thread(void* a) {
    int role = static_cast<int>(reinterpret_cast<long long>(a));
    g_tid[role] = GetCurrentThreadId();
    SetEvent(g_rdy[role]);
    WaitForSingleObject(g_start, 10000);
    for (int r = 0; r < 202; r++) {
        g_round[role] = r;
        if (role == 1 && r == 1) {
            if (__builtin_setjmp(g_jb2) == 0) { top3(); g_bug++; } else g_esc++;
        } else { top3(); g_ok[role]++; }
    }
    return 0;
}
static void two() {
    g_callee = reinterpret_cast<void*>(raiser); g_land = top3_land;
    g_start = CreateEventA(nullptr, 1, 0, nullptr);
    for (int i = 0; i < 2; i++) { g_rdy[i] = CreateEventA(nullptr, 1, 0, nullptr); g_bar[0][i] = CreateEventA(nullptr, 1, 0, nullptr); g_bar[1][i] = CreateEventA(nullptr, 1, 0, nullptr); }
    void* t[2];
    for (int i = 0; i < 2; i++) t[i] = CreateThread(nullptr, 0, two_thread, reinterpret_cast<void*>(static_cast<long long>(i)), 0, nullptr);
    WaitForSingleObject(g_rdy[0], 10000); WaitForSingleObject(g_rdy[1], 10000);
    g_quiet = 1;
    SetEvent(g_start);
    WaitForSingleObject(t[0], 20000); WaitForSingleObject(t[1], 20000);
    g_quiet = 0;
    if (g_ok[0] == 202 && g_ok[1] == 201 && g_esc == 1 && g_bug == 0) seh_log("two: both threads caught every raise, one escaped by longjmp");
    else { char b[80] = "two: BUG ok0 "; char* o = b + 13; *o++ = '0' + g_ok[0] / 100; *o++ = '0' + g_ok[0] / 10 % 10; *o++ = '0' + g_ok[0] % 10; *o++ = ' '; *o++ = '0' + g_ok[1] / 100; *o++ = '0' + g_ok[1] / 10 % 10; *o++ = '0' + g_ok[1] % 10; *o++ = ' '; *o++ = '0' + g_esc % 10; *o++ = ' '; *o++ = '0' + g_bug % 10; *o = 0; seh_log(b); }
}
#endif

#ifdef S_LJ
static void __attribute__((noinline)) lj_once() {
    if (__builtin_setjmp(g_jb) == 0) { g_callee = reinterpret_cast<void*>(frameL); top_nh(); seh_log("BUG: returned"); }
}
#endif
#ifndef PH
#define PH 0
#endif
#if defined(S_XSTALE) || defined(S_XSTALE0) || defined(S_XGROW) || defined(S_POISON)
static void __attribute__((noinline)) lj_once() {
    if (__builtin_setjmp(g_jb) == 0) { g_callee = reinterpret_cast<void*>(frameL); top_nh(); seh_log("BUG: returned"); }
}
static void do_handled() { g_callee = reinterpret_cast<void*>(raiser); g_land = top3_land; top3(); }
__attribute__((unused)) static void do_unhandled() { g_callee = reinterpret_cast<void*>(raiser); top_nh(); }
// k frames of locals (3000 bytes each, filled), then f
static void __attribute__((noinline)) fat(int k, void (*f)()) {
    volatile u64 b[375];
    for (int i = 0; i < 375; i++) {
#if defined(S_POISON)
        // 4-word groups shaped like a record {up, resume, depth, anchor}: pointers into this very buffer and a depth of
        // 0, at the phase PH (a record's place in the buffer is not known)
        b[i] = ((i + PH) % 4 == 2) ? 0ull : reinterpret_cast<u64>(&b[(i / 4) * 4]);
#elif defined(S_XSTALE0) || defined(S_XGROW)
        b[i] = 0;
#else
        b[i] = 0x4141414141414141ull;
#endif
    }
    if (k) fat(k - 1, f); else f();
    __asm__ volatile("" :: "r"(&b[0]) : "memory");
}
#endif
#ifdef S_MXCSR
static void __attribute__((noinline)) mx_probe() {
    alignas(16) char c[0x4d0];
    static volatile int once;
    RtlCaptureContext(c);
    if (!once) {
        once = 1;
        *reinterpret_cast<u32*>(c + 0x34) |= 0x10000u;   // a reserved MxCsr bit: ldmxcsr of it is #GP
        RtlRestoreContext(c, nullptr);
        seh_log("BUG: RtlRestoreContext returned");
        return;
    }
    seh_log("mxcsr: restored");
    seh_log((__builtin_ia32_stmxcsr() & 0xffff0000u) == 0 ? "mxcsr: reserved bits clear" : "BUG: reserved bits set");
}
#endif
#ifdef S_VU
static void __attribute__((noinline)) probe() {
    alignas(16) char c[0x4d0];
    RtlCaptureContext(c);
    u64 rip = *reinterpret_cast<u64*>(c + 0xf8), sp = *reinterpret_cast<u64*>(c + 0x98), base = 0, est = 0;
    void* rf = RtlLookupFunctionEntry(rip, &base, nullptr);
    void* hd = nullptr;
    seh_log(rf ? "vu: the entry of the probe is found" : "vu: BUG: no entry");
    RtlVirtualUnwind(0, base, rip, rf, c, &hd, &est, nullptr);
    u64 rip2 = *reinterpret_cast<u64*>(c + 0xf8), sp2 = *reinterpret_cast<u64*>(c + 0x98);
    seh_log(rip2 == reinterpret_cast<u64>(__builtin_return_address(0)) ? "vu: rip is the return address" : "vu: BUG: wrong rip");
    seh_log(sp2 > sp && sp2 - sp < 0x2000 ? "vu: rsp moved up by the frame" : "vu: BUG: wrong rsp");
    seh_log(RtlLookupFunctionEntry(0x10, &base, nullptr) == nullptr ? "vu: no entry for a bad address" : "vu: BUG: entry for 0x10");
}
#endif

#ifdef S_VUPC
static void __attribute__((noinline)) probe2() {
    alignas(16) char c[0x4d0];
    RtlCaptureContext(c);
    u64 rip = *reinterpret_cast<u64*>(c + 0xf8), base = 0, est = 0;
    void* rf = RtlLookupFunctionEntry(rip, &base, nullptr);
    void* hd = nullptr;
    // the entry of probe2, with a control address in another function of this DLL
    RtlVirtualUnwind(0, base, reinterpret_cast<u64>(raiser), rf, c, &hd, &est, nullptr);
    seh_log("BUG: RtlVirtualUnwind returned");
}
#endif

#ifdef S_TAMPER
static void __attribute__((noinline)) tamper() {
    u64 base = 0;
    u32* rf = static_cast<u32*>(RtlLookupFunctionEntry(reinterpret_cast<u64>(hz_raise), &base, nullptr));
    if (!rf) { seh_log("BUG: no entry"); return; }
    u64 pg = reinterpret_cast<u64>(rf) & ~0xFFFull; unsigned long old;
    if (!VirtualProtect(reinterpret_cast<void*>(pg), 4096, 4 /* PAGE_READWRITE */, &old)) { seh_log("BUG: VirtualProtect"); return; }
    rf[2] |= 1;   // the unwind data of hz_raise becomes "indirect", in the DLL's own (writable) function table
    hz_raise();
}
#endif

extern "C" int __stdcall DllMain(void*, unsigned long, void*) { return 1; }

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
#if defined(S_THREE)
    g_callee = reinterpret_cast<void*>(mid2); g_land = top3_land; top3();
#elif defined(S_CHAIN)
    g_callee = reinterpret_cast<void*>(chn); g_land = top3_land; top3();
#elif defined(S_RESUME)
    g_callee = reinterpret_cast<void*>(frameB); g_land = top3_land; top3();
#elif defined(S_INNER)
    g_callee = reinterpret_cast<void*>(frameC); g_land = top3_land; top3();
#elif defined(S_DEEP)
    g_callee = reinterpret_cast<void*>(frameD); top_nh();
#elif defined(S_LJ)
    for (int i = 0; i < 70; i++) lj_once();
    seh_log("lj: 70 escapes");
    g_callee = reinterpret_cast<void*>(raiser); g_land = top3_land; top3();
    g_callee = reinterpret_cast<void*>(raiser); top_nh();
#elif defined(S_XSTALE) || defined(S_XSTALE0) || defined(S_POISON)
    lj_once();
    fat(3, do_handled);
#elif defined(S_XGROW)
    for (int i = 0; i < 70; i++) fat(i, lj_once);
    seh_log("lj: 70 escapes");
    fat(70, do_handled);
    fat(70, do_unhandled);
#elif defined(S_MXCSR)
    mx_probe();
#elif defined(S_TWO)
    two();
#elif defined(S_NOH)
    g_callee = reinterpret_cast<void*>(raiser); top_nh();
#elif defined(S_CAP)
    recn(10100);
#elif defined(S_HZ)
    hz_raise();
#elif defined(S_VU)
    probe();
#elif defined(S_VUPC)
    probe2();
#elif defined(S_TAMPER)
    tamper();
#elif defined(S_NEST)
    g_land = nestt_land; nestt();
#elif defined(S_CHLONG)
    g_callee = reinterpret_cast<void*>(chl); g_land = top3_land; top3();
#elif defined(S_FRR) || defined(S_FRU)
    g_land = topc_land; topc();
#elif defined(S_CODES)
    g_callee = reinterpret_cast<void*>(fxA); g_land = top3_land; top3();
#endif
    seh_log("returned");
    return 1;
}

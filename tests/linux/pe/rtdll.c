// A mod DLL for check.sh: a C file built with -fexceptions and __attribute__((cleanup)), linked against a real
// unwinder runtime (mingw's libgcc_eh, or llvm-mingw's libunwind), no C++ runtime. It raises an exception with
// _Unwind_RaiseException on an object of its own, three frames deep, with a cleanup in each frame between, and
// ends the unwind with _Unwind_ForcedUnwind and a stop function that jumps to the frame that "catches" it.
#include "hsml.h"
#include <unwind.h>

static const HsmlApi* g_api;
static void lg(const char* s) { g_api->Log("rt", s); }

static void cl1(int* p) { (void)p; lg("cleanup: frame 1"); }
static void cl2(int* p) { (void)p; lg("cleanup: frame 2"); }
static void cl3(int* p) { (void)p; lg("cleanup: frame 3"); }

static struct _Unwind_Exception g_exc;
static void* g_jb[5];
static unsigned g_stops;
void* const g_anchor = &g_exc;   // one absolute address, so the image has a relocation (the loader wants one)

#if !defined(R_RAISE)
static _Unwind_Reason_Code stop(int ver, _Unwind_Action act, _Unwind_Exception_Class cls,
                                struct _Unwind_Exception* e, struct _Unwind_Context* c, void* arg) {
    (void)ver; (void)cls; (void)e; (void)c; (void)arg;
    g_stops++;
    if (act & _UA_END_OF_STACK) { lg("stop: end of stack"); __builtin_longjmp(g_jb, 1); }
    return _URC_NO_REASON;
}
#endif

static void exc_cleanup(_Unwind_Reason_Code r, struct _Unwind_Exception* e) { (void)r; (void)e; }

__attribute__((noinline)) static void f3(void) {
    int x __attribute__((cleanup(cl3))) = 0; (void)x;
    g_exc.exception_class = 0x48534d4c43585800ull;
    g_exc.exception_cleanup = exc_cleanup;
#if defined(R_RAISE)
    // a raise that no frame catches (C frames have only cleanups, which the search phase does not run): on Windows the
    // process ends here; HSML ends it with its own line (Behaviour 3)
    _Unwind_RaiseException(&g_exc);
    lg("BUG: RaiseException returned");
#else
    // the documented way to unwind C frames: every cleanup runs in order, the stop function sees each frame, and at the
    // end of the stack it jumps back to HsmlInit
    _Unwind_ForcedUnwind(&g_exc, stop, 0);
    lg("BUG: ForcedUnwind returned");
#endif
}
__attribute__((noinline)) static void f2(void) { int x __attribute__((cleanup(cl2))) = 0; (void)x; f3(); lg("BUG: f2 continued"); }
__attribute__((noinline)) static void f1(void) { int x __attribute__((cleanup(cl1))) = 0; (void)x; f2(); lg("BUG: f1 continued"); }

__declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* d) {
    (void)d;
    g_api = api;
    if (__builtin_setjmp(g_jb) == 0) f1();
    lg(g_stops ? "caught: back in HsmlInit" : "BUG: no stop call");
    lg("returned");
    return 1;
}
int __stdcall DllMain(void* a, unsigned long b, void* c) { (void)a; (void)b; (void)c; return 1; }

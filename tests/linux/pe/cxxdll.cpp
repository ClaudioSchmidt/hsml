// A real C++ mod DLL for the PE loader's test (PR A slice 04), built by `sh build.sh linux test-pe` with the whole C++ runtime
// linked in statically, once with mingw g++ (libstdc++, libgcc, winpthreads) and once with llvm-mingw (libc++, libunwind).
// HsmlInit runs the cases and logs each result as a "[cxx] name: result" line that check.sh compares with the contract.
//   (no define)  every case that must work
//   C_UNCAUGHT   a throw nothing catches (Behaviour 3: the process ends with SIGSEGV's status)
//   C_QSORT      a throw out of a qsort comparator, which is C code outside the DLL (Behaviour 3)
#include "hsml.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <setjmp.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static const HsmlApi* g_api;
static void say(const char* name, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(const char* name, const char* fmt, ...) {
    char b[512], m[600];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    snprintf(m, sizeof m, "%s: %s", name, b);
    g_api->Log("cxx", m);
}

static int g_dtors;
struct Guard { int id; explicit Guard(int i) : id(i) {} ~Guard() { g_dtors = g_dtors * 10 + id; } };

struct MyErr { int code; };

__attribute__((noinline)) static void thrower(int v) { if (v) throw MyErr{v}; }
__attribute__((noinline)) static void frame3(int v) { Guard g(3); thrower(v); }
__attribute__((noinline)) static void frame2(int v) { Guard g(2); frame3(v); }
[[maybe_unused]] __attribute__((noinline)) static void frame1(int v) { Guard g(1); frame2(v); }

#if defined(C_UNCAUGHT)
static void run() { frame1(7); }
#elif defined(C_QSORT)
static int cmp(const void*, const void*) { throw MyErr{9}; }
static void run() { int a[4] = {3, 1, 2, 0}; qsort(a, 4, sizeof a[0], cmp); say("qsort", "returned"); }
#else
static void case_throw() {
    g_dtors = 0;
    try { frame1(5); say("throw", "not thrown"); } catch (const MyErr& e) { say("throw", "caught %d, destructors %d", e.code, g_dtors); }
}
static void case_rethrow() {
    int stage = 0;
    try {
        try { frame1(6); } catch (const MyErr&) { stage = 1; throw; }
    } catch (const MyErr& e) { say("rethrow", "outer caught %d after inner stage %d", e.code, stage); }
}
static void case_catch_all() {
    try { throw 42; } catch (...) { say("catch-all", "caught an int"); }
    try { throw std::string("s"); } catch (...) { say("catch-all", "caught a string"); }
}
static void case_what() {
    try { throw std::runtime_error("the runtime_error text"); } catch (const std::exception& e) { say("what", "%s", e.what()); }
    try { std::vector<int> v; (void)v.at(3); } catch (const std::out_of_range&) { say("what", "out_of_range from vector::at"); }
    try { throw std::logic_error("logic"); } catch (const std::runtime_error&) { say("what", "wrong handler"); }
    catch (const std::logic_error& e) { say("what", "%s", e.what()); }
}
static void case_new() {
    volatile size_t n = (size_t)1 << 62;
    try { char* volatile p = new char[n]; (void)p; say("new", "no throw"); } catch (const std::bad_alloc&) { say("new", "bad_alloc caught"); }
}
static thread_local int t_counter = 5;
static thread_local std::string t_text = "main";
struct TlsDtor { int* out; ~TlsDtor() { *out += 1; } };
static int g_tlsdtors;
static void case_thread() {
    t_counter = 100; t_text = "main-changed";
    int seen = -1; std::string seen_text;
    std::thread th([&] { seen = t_counter; t_counter = 7; seen_text = t_text; t_text = "thread"; thread_local TlsDtor d{&g_tlsdtors}; (void)d; });
    th.join();
    say("thread", "thread saw %d/%s, main keeps %d/%s, tls destructors %d", seen, seen_text.c_str(), t_counter, t_text.c_str(), g_tlsdtors);
    int sum = 0; std::vector<std::thread> v; static int part[4];
    for (int i = 0; i < 4; i++) v.emplace_back([i] { int s = 0; for (int k = 0; k <= 1000 * (i + 1); k++) s += k % 7; part[i] = s; });
    for (auto& t : v) t.join();
    for (int p : part) sum += p;
    say("thread", "four threads summed %d", sum);
    bool caught = false;
    std::thread th2([&] { try { frame1(3); } catch (const MyErr&) { caught = true; } });
    th2.join();
    say("thread", "exception caught inside a thread: %d", (int)caught);
}
static void case_math() {
    volatile double x = 0.7, y = 2.5; volatile float f = 1.3f;
    double r[] = {std::sin(x), std::cos(x), std::tan(x), std::exp(x), std::log(y), std::pow(x, y), std::sqrt(y), std::atan2(x, y), std::fmod(y, x), std::floor(-x), std::ceil(x), std::cbrt(y), std::hypot(x, y)};
    float rf[] = {std::sinf(f), std::sqrtf(f), std::powf(f, 2.5f)};
    char b[400]; char* o = b;
    for (double d : r) { unsigned long long u; memcpy(&u, &d, 8); o += snprintf(o, 20, "%016llx ", u); }
    for (float d : rf) { unsigned u; memcpy(&u, &d, 4); o += snprintf(o, 20, "%08x ", u); }
    say("math", "%s", b);
}
static void case_wstring() {
    std::wstring w = L"h\u00e9llo \u4e16\u754c";
    std::wstring a = w + L"!";
    say("wstring", "length %llu, after append %llu, find %llu, compare %d", (unsigned long long)w.size(), (unsigned long long)a.size(), (unsigned long long)a.find(L'\u4e16'), (int)(w < a));
    char u8[64]; int n = (int)wcstombs(u8, L"abc", sizeof u8);
    say("wstring", "wcstombs %d %s", n, u8);
    wchar_t wb[16]; int m = swprintf(wb, 16, L"%d-%ls", 12, L"xy");
    say("wstring", "swprintf %d %llu", m, (unsigned long long)wcslen(wb));
}

// ---- plain setjmp/longjmp from <setjmp.h> (the compiler's own setjmp, not __builtin_setjmp): the loader's setjmp/longjmp shims ----
typedef unsigned long long u64;
struct Regs { u64 g[7]; u64 x[10][2]; };
// loads distinct values into rbx, rsi, rdi, r12-r15 and xmm6-xmm15 (base b)
static void load_regs() {
    asm volatile(
        "movabsq $0x1100000000000001,%%rbx\n movabsq $0x1100000000000002,%%rsi\n movabsq $0x1100000000000003,%%rdi\n"
        "movabsq $0x1100000000000004,%%r12\n movabsq $0x1100000000000005,%%r13\n movabsq $0x1100000000000006,%%r14\n"
        "movabsq $0x1100000000000007,%%r15\n"
        "movabsq $0x2200000000000000,%%rax\n"
        ".irp n,6,7,8,9,10,11,12,13,14,15\n addq $0x101,%%rax\n movq %%rax,%%xmm\\n\n punpcklqdq %%xmm\\n,%%xmm\\n\n.endr\n"
        ::: "rax", "rbx", "rsi", "rdi", "r12", "r13", "r14", "r15", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
}
static void smash_regs() {
    asm volatile(
        "movabsq $0x7700000000000001,%%rbx\n movabsq $0x7700000000000002,%%rsi\n movabsq $0x7700000000000003,%%rdi\n"
        "movabsq $0x7700000000000004,%%r12\n movabsq $0x7700000000000005,%%r13\n movabsq $0x7700000000000006,%%r14\n"
        "movabsq $0x7700000000000007,%%r15\n"
        "movabsq $0x6600000000000000,%%rax\n"
        ".irp n,6,7,8,9,10,11,12,13,14,15\n addq $0x303,%%rax\n movq %%rax,%%xmm\\n\n punpcklqdq %%xmm\\n,%%xmm\\n\n.endr\n"
        ::: "rax", "rbx", "rsi", "rdi", "r12", "r13", "r14", "r15", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
}
static void save_regs(Regs* r) {
    register Regs* p asm("rax") = r;
    asm volatile(
        "movq %%rbx,0(%0)\n movq %%rsi,8(%0)\n movq %%rdi,16(%0)\n movq %%r12,24(%0)\n movq %%r13,32(%0)\n movq %%r14,40(%0)\n movq %%r15,48(%0)\n"
        "movups %%xmm6,56(%0)\n movups %%xmm7,72(%0)\n movups %%xmm8,88(%0)\n movups %%xmm9,104(%0)\n movups %%xmm10,120(%0)\n"
        "movups %%xmm11,136(%0)\n movups %%xmm12,152(%0)\n movups %%xmm13,168(%0)\n movups %%xmm14,184(%0)\n movups %%xmm15,200(%0)\n"
        : "+r"(p) :: "memory");
}
static jmp_buf g_jb;
static volatile int g_stop = 0, g_go = 1;
static Regs g_smashed;
__attribute__((noinline)) static int deep_jump(int n, int val) {
    if (n == g_stop) { smash_regs(); save_regs(&g_smashed); if (g_go) longjmp(g_jb, val); return -1; }
    volatile int pad = n;
    int r = deep_jump(n - 1, val);
    return r + pad;
}
static void case_longjmp() {
    static Regs first, second;
    volatile int kept = 11;
    load_regs();
    volatile int rv = setjmp(g_jb);   // (in memory: the compiler would hold it in a callee-saved register and change what the check compares)
    save_regs(rv == 0 ? &first : &second);   // right after the setjmp returns, either way
    if (rv == 0) {
        kept = 22;
        int r = deep_jump(50, 0);
        say("longjmp", "returned %d", r);
    } else {
        say("longjmp", "value %d after 51 frames (0 becomes 1), volatile local %d, smash changed the registers %d, registers restored %d", (int)rv, (int)kept,
            (int)(memcmp(&first, &g_smashed, sizeof first) != 0), (int)(memcmp(&first, &second, sizeof first) == 0));
    }
}
// longjmp out of code that runs inside an exception dispatch (a destructor in the cleanup pass), 80 times, then a handled throw:
// the dispatches the escapes left behind are not counted as nesting (the flag keeps the compiler from seeing a noreturn destructor)
static volatile int g_arm = 1;
struct JumpOut { ~JumpOut() noexcept(false) { if (g_arm) longjmp(g_jb, 2); } };
static int g_escapes;
static void case_escape() {
    for (int i = 0; i < 80; i++) {
        if (setjmp(g_jb) == 0) {
            try { JumpOut j; throw MyErr{i}; } catch (...) { say("escape", "BUG: the catch ran"); }
        } else g_escapes++;
    }
    int caught = 0;
    try { throw MyErr{7}; } catch (const MyErr& e) { caught = e.code; }
    say("escape", "%d escapes by longjmp out of a throw, then a handled throw: caught %d", g_escapes, caught);
}
static void run() {
    case_longjmp(); case_escape(); case_throw(); case_rethrow(); case_catch_all(); case_what(); case_new(); case_thread(); case_math(); case_wstring();
}
#endif

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
    say("start", "runtime up");
    run();
    say("end", "done");
    return 0;
}

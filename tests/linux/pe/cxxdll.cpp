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
static void run() {
    case_throw(); case_rethrow(); case_catch_all(); case_what(); case_new(); case_thread(); case_math(); case_wstring();
}
#endif

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
    say("start", "runtime up");
    run();
    say("end", "done");
    return 0;
}

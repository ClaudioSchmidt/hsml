// HSML core, Linux: the C runtime and KERNEL32 pieces that C++ runtimes need while they load. See rt.hpp.
// Every function keeps the Windows contract it is documented with. Where Windows and glibc differ in a way a mod can see
// (32-bit long, 16-bit wchar_t, UCRT error texts, code pages) the Windows side wins and the difference is stated here.
// Input from a DLL is untrusted: sizes are checked, outputs are bounded, a lone surrogate is U+FFFD (EF BF BD in UTF-8) and
// nothing throws out of a shim.
#include "rt.hpp"

#include <errno.h>
#include <linux/futex.h>
#include <math.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <climits>
#include <cstdio>
#include <mutex>
#include <map>
#include <set>
#include <vector>

#include "shims.hpp"
#include "winabi.hpp"

namespace pe {

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;

namespace {

constexpr u32 ERR_NOT_ENOUGH_MEMORY = 8, ERR_INVALID_HANDLE = 6, ERR_INSUFFICIENT_BUFFER = 122, ERR_INVALID_PARAMETER = 87,
              ERR_NO_UNICODE_TRANSLATION = 1113, ERR_INVALID_FLAGS = 1004;
constexpr int kWinEilseq = 42;  // UCRT's EILSEQ (Linux's is 84)

void err(u32 e) { teb_ensure(); set_last_error(e); }

// ---- UTF helpers -----------------------------------------------------------------------------------------------------
// 1 = one scalar read (cp, k bytes), 0 = a valid prefix that runs out of input, -1 = invalid at p[0].
int utf8_next(const uint8_t* p, size_t n, uint32_t& cp, size_t& k) {
  if (n == 0) return 0;
  uint8_t b = p[0];
  if (b < 0x80) { cp = b; k = 1; return 1; }
  size_t need; uint32_t min, v; uint8_t lo = 0x80, hi = 0xBF;
  if (b >= 0xC2 && b <= 0xDF) { need = 2; v = b & 0x1F; min = 0x80; }
  else if (b >= 0xE0 && b <= 0xEF) { need = 3; v = b & 0x0F; min = 0x800; if (b == 0xE0) lo = 0xA0; if (b == 0xED) hi = 0x9F; }
  else if (b >= 0xF0 && b <= 0xF4) { need = 4; v = b & 0x07; min = 0x10000; if (b == 0xF0) lo = 0x90; if (b == 0xF4) hi = 0x8F; }
  else return -1;
  for (size_t i = 1; i < need; i++) {
    if (i >= n) return 0;
    uint8_t c = p[i];
    if (c < (i == 1 ? lo : 0x80) || c > (i == 1 ? hi : 0xBF)) return -1;
    v = (v << 6) | (c & 0x3F);
  }
  if (v < min) return -1;
  cp = v; k = need; return 1;
}

void put_utf8(std::string& o, uint32_t cp) {
  if (cp < 0x80) o += (char)cp;
  else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
  else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
  else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}

// Same walk as utf16_to_utf8, but says whether a lone surrogate was met.
std::string to8(const u16* s, size_t n, bool* lone) {
  std::string o; o.reserve(n + n / 2);
  for (size_t i = 0; i < n; i++) {
    uint32_t c = s[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00); i++;
    } else if (c >= 0xD800 && c <= 0xDFFF) { c = 0xFFFD; if (lone) *lone = true; }
    put_utf8(o, c);
  }
  return o;
}

std::u16string to16(const char* s, size_t n, bool* bad) {
  std::u16string o; o.reserve(n);
  const uint8_t* p = (const uint8_t*)s;
  for (size_t i = 0; i < n;) {
    uint32_t cp; size_t k;
    if (utf8_next(p + i, n - i, cp, k) != 1) { o += (char16_t)0xFFFD; i++; if (bad) *bad = true; continue; }
    if (cp >= 0x10000) { cp -= 0x10000; o += (char16_t)(0xD800 + (cp >> 10)); o += (char16_t)(0xDC00 + (cp & 0x3FF)); }
    else o += (char16_t)cp;
    i += k;
  }
  return o;
}

// ---- FLS ---------------------------------------------------------------------------------------------------------------
// 128 process-wide slots. A thread's value belongs to the slot generation it was set under, so a freed and re-allocated index
// starts at 0 on every thread. Every thread that set a value is in g_flsThreads (under g_flsMu), so FlsFree reaches all of
// their values: it runs the callback for each non-null one, as Windows does. A thread started by DLL code runs the callbacks
// of its own values as it ends (fls_thread_exit).
constexpr u32 kFls = 128;
struct FlsSlot { bool used; void* cb; u32 gen; };
FlsSlot g_fls[kFls];
std::mutex g_flsMu;
struct FlsVal { u32 gen; void* v; };
struct FlsTls {
  FlsVal v[kFls] = {};
  bool reg = false;
  ~FlsTls();
};
std::set<FlsTls*> g_flsThreads;
FlsTls::~FlsTls() {
  std::lock_guard<std::mutex> g(g_flsMu);
  if (reg) g_flsThreads.erase(this);
}
thread_local FlsTls t_fls;

u32 sh_fls_alloc(void* cb) {
  std::lock_guard<std::mutex> g(g_flsMu);
  for (u32 i = 0; i < kFls; i++) if (!g_fls[i].used) {
    g_fls[i].used = true; g_fls[i].cb = cb; g_fls[i].gen++; return i;
  }
  err(ERR_NOT_ENOUGH_MEMORY); return 0xFFFFFFFFu;
}
void* sh_fls_get(u32 i) {
  std::lock_guard<std::mutex> g(g_flsMu);
  if (i >= kFls || !g_fls[i].used) { err(ERR_INVALID_PARAMETER); return nullptr; }
  err(0);
  return t_fls.v[i].gen == g_fls[i].gen ? t_fls.v[i].v : nullptr;
}
int sh_fls_set(u32 i, void* v) {
  std::lock_guard<std::mutex> g(g_flsMu);
  if (i >= kFls || !g_fls[i].used) { err(ERR_INVALID_PARAMETER); return 0; }
  if (!t_fls.reg) { g_flsThreads.insert(&t_fls); t_fls.reg = true; }
  t_fls.v[i].gen = g_fls[i].gen; t_fls.v[i].v = v; err(0); return 1;
}
int sh_fls_free(u32 i) {
  void* cb;
  std::vector<void*> vals;
  {
    std::lock_guard<std::mutex> g(g_flsMu);
    if (i >= kFls || !g_fls[i].used) { err(ERR_INVALID_PARAMETER); return 0; }
    cb = g_fls[i].cb;
    for (FlsTls* t : g_flsThreads) {
      if (t->v[i].gen == g_fls[i].gen && t->v[i].v) vals.push_back(t->v[i].v);
      t->v[i].v = nullptr;
    }
    g_fls[i].used = false; g_fls[i].cb = nullptr;
  }
  if (cb) for (void* v : vals) win_callv(cb, (u64)v);
  err(0); return 1;
}

// ---- InitOnce ----------------------------------------------------------------------------------------------------------
// The INIT_ONCE word: 0 = not run, 1 = running, 2 | context = done (the context's low two bits must be zero).
long futex_w(std::atomic<u64>* a, int op, u32 val, const timespec* ts) {
  return syscall(SYS_futex, (u32*)a, op | FUTEX_PRIVATE_FLAG, val, ts, nullptr, 0);
}
// The words this thread is running a callback for: a call on one of them from inside its own callback would wait for itself.
struct OnceRunning { std::atomic<u64>* w[16]; int n = 0; };
thread_local OnceRunning t_once;
bool once_mine(std::atomic<u64>* o) { for (int i = 0; i < t_once.n && i < 16; i++) if (t_once.w[i] == o) return true; return false; }
int sh_init_once(std::atomic<u64>* once, void* fn, void* param, void** ctx) {
  if (!once || !fn) { err(ERR_INVALID_PARAMETER); return 0; }
  for (;;) {
    u64 s = once->load(std::memory_order_acquire);
    if ((s & 3) == 2) { if (ctx) *ctx = (void*)(s & ~3ull); return 1; }
    if (s == 0) {
      u64 zero = 0;
      if (!once->compare_exchange_strong(zero, 1)) continue;
      if (t_once.n < 16) t_once.w[t_once.n] = once;
      t_once.n++;
      void* c = nullptr;
      u64 r = win_callv(fn, (u64)once, (u64)param, (u64)&c);
      t_once.n--;
      if ((u32)r == 0 || ((u64)c & 3)) {
        once->store(0, std::memory_order_release); futex_w(once, FUTEX_WAKE, INT_MAX, nullptr);
        if ((u32)r != 0) err(ERR_INVALID_PARAMETER);
        return 0;
      }
      once->store(2 | (u64)c, std::memory_order_release); futex_w(once, FUTEX_WAKE, INT_MAX, nullptr);
      if (ctx) *ctx = c;
      return 1;
    }
    if (s != 1) {   // not 0, 1 or 2|context: the word was never an INIT_ONCE this code made
      NoteToLog("InitOnceExecuteOnce: the INIT_ONCE word holds an unexpected value; refused (ERROR_INVALID_PARAMETER)");
      err(ERR_INVALID_PARAMETER); return 0;
    }
    if (once_mine(once)) {
      NoteToLog("InitOnceExecuteOnce: called from inside its own callback on the same INIT_ONCE; refused (it would wait for itself)");
      err(ERR_INVALID_PARAMETER); return 0;
    }
    futex_w(once, FUTEX_WAIT, 1, nullptr);
  }
}

// ---- time --------------------------------------------------------------------------------------------------------------
// QueryPerformanceFrequency is 10 MHz; the counter is CLOCK_MONOTONIC in 100 ns ticks.
int sh_qpc(long long* v) {
  if (!v) { err(ERR_INVALID_PARAMETER); return 0; }
  timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  *v = (long long)t.tv_sec * 10000000LL + t.tv_nsec / 100; return 1;
}
int sh_qpf(long long* v) { if (!v) { err(ERR_INVALID_PARAMETER); return 0; } *v = 10000000LL; return 1; }
void sh_filetime(u64* ft) {
  if (!ft) return;
  timespec t; clock_gettime(CLOCK_REALTIME, &t);
  *ft = ((u64)t.tv_sec + 11644473600ull) * 10000000ull + (u64)t.tv_nsec / 100;
}
void sh_local_time(u16* st) {
  if (!st) return;
  timespec t; clock_gettime(CLOCK_REALTIME, &t);
  tm l; time_t sec = t.tv_sec; localtime_r(&sec, &l);
  st[0] = (u16)(l.tm_year + 1900); st[1] = (u16)(l.tm_mon + 1); st[2] = (u16)l.tm_wday; st[3] = (u16)l.tm_mday;
  st[4] = (u16)l.tm_hour; st[5] = (u16)l.tm_min; st[6] = (u16)(l.tm_sec > 59 ? 59 : l.tm_sec); st[7] = (u16)(t.tv_nsec / 1000000);
}
u32 sh_tick_count() { timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return (u32)((u64)t.tv_sec * 1000 + t.tv_nsec / 1000000); }

// IsDebuggerPresent: always FALSE. OutputDebugStringA: dropped (no debugger to receive it; a mod's own log is the way out).
int sh_is_debugger() { return 0; }
void sh_output_debug(const char*) {}

// ---- GlobalAlloc family --------------------------------------------------------------------------------------------------
// Moveable memory is not moved: the "handle" is the block's address and GlobalLock gives the same address. Only blocks made
// here are accepted back. A request over 4 GiB fails with ERROR_NOT_ENOUGH_MEMORY.
std::mutex g_gMu;
// block -> the size asked for, and a generation: unique to this allocation, so a later block at a recycled address is told apart
struct GBlock { u64 size; u64 gen; };
u64 g_gGen = 0;
std::map<void*, GBlock>& gset() { static std::map<void*, GBlock> s; return s; }
void* sh_global_alloc(u32 flags, u64 size) {
  if (size > (1ull << 32)) { err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
  void* p = (flags & 0x40) ? calloc(1, size ? size : 1) : malloc(size ? size : 1);
  if (!p) { err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
  try { std::lock_guard<std::mutex> g(g_gMu); gset().emplace(p, GBlock{size, ++g_gGen}); } catch (...) { free(p); err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
  return p;
}
bool g_known(void* p) { std::lock_guard<std::mutex> g(g_gMu); return gset().count(p) != 0; }
void* sh_global_free(void* p) {
  { std::lock_guard<std::mutex> g(g_gMu); if (!gset().erase(p)) { err(ERR_INVALID_HANDLE); return p; } }
  free(p); return nullptr;
}
void* sh_global_lock(void* p) { if (!g_known(p)) { err(ERR_INVALID_HANDLE); return nullptr; } return p; }
int sh_global_unlock(void* p) { if (!g_known(p)) { err(ERR_INVALID_HANDLE); return 0; } err(0); return 0; }
// GlobalSize: the size asked for. A handle that is not a live block of ours is 0 with ERROR_INVALID_HANDLE; a live block of
// size 0 is 0 and the last error is cleared, so the two can be told apart as the documentation says.
u64 sh_global_size(void* p) {
  u64 n;
  if (!global_size(p, n)) { err(ERR_INVALID_HANDLE); return 0; }
  err(0); return n;
}

// ---- code pages ----------------------------------------------------------------------------------------------------------
// CP_UTF8 (65001) and CP_ACP (0, which is UTF-8 here) are supported; every other code page is ERROR_INVALID_PARAMETER.
// Flags follow the documentation: CP_UTF8 takes only MB_ERR_INVALID_CHARS (8) / WC_ERR_INVALID_CHARS (0x80). CP_ACP is a
// non-UTF-8 code page on Windows, so it takes that page's flags: MB_PRECOMPOSED 1 (not with MB_COMPOSITE 2), MB_USEGLYPHCHARS 4
// and MB_ERR_INVALID_CHARS 8; WC_DISCARDNS 0x10, WC_SEPCHARS 0x20, WC_DEFAULTCHAR 0x40, WC_COMPOSITECHECK 0x200 and
// WC_NO_BEST_FIT_CHARS 0x400 (accepted, nothing to do for UTF-8), but never WC_ERR_INVALID_CHARS (0x80). Others are ERROR_INVALID_FLAGS.
bool mb_flags_ok(u32 cp, u32 f) { return cp == 65001 ? (f & ~8u) == 0 : (f & ~0xFu) == 0 && (f & 3) != 3; }
bool wc_flags_ok(u32 cp, u32 f) { return cp == 65001 ? (f & ~0x80u) == 0 : (f & ~(0x10u | 0x20u | 0x40u | 0x200u | 0x400u)) == 0; }
int sh_mb2wc(u32 cp, u32 flags, const char* src, int cb, u16* dst, int cch) {
  if ((cp != 0 && cp != 65001) || !src || cb == 0 || cb < -1 || cch < 0 || (cch > 0 && !dst)) { err(ERR_INVALID_PARAMETER); return 0; }
  if (!mb_flags_ok(cp, flags)) { err(ERR_INVALID_FLAGS); return 0; }
  try {
    size_t n = cb == -1 ? strlen(src) : (size_t)cb; bool bad = false;
    std::u16string w = to16(src, n, &bad);
    if (bad && (flags & 8)) { err(ERR_NO_UNICODE_TRANSLATION); return 0; }
    if (cb == -1) w += (char16_t)0;
    if (w.size() > (size_t)INT_MAX) { err(ERR_INVALID_PARAMETER); return 0; }
    if (cch == 0) return (int)w.size();
    if (w.size() > (size_t)cch) { err(ERR_INSUFFICIENT_BUFFER); return 0; }
    memcpy(dst, w.data(), w.size() * 2); return (int)w.size();
  } catch (...) { err(ERR_NOT_ENOUGH_MEMORY); return 0; }
}
int sh_wc2mb(u32 cp, u32 flags, const u16* src, int cc, char* dst, int cb, const char* def, int* used) {
  if ((cp != 0 && cp != 65001) || !src || cc == 0 || cc < -1 || cb < 0 || (cb > 0 && !dst) || (cp == 65001 && (def || used))) {
    err(ERR_INVALID_PARAMETER); return 0;
  }
  if (!wc_flags_ok(cp, flags)) { err(ERR_INVALID_FLAGS); return 0; }
  try {
    size_t n = 0; if (cc == -1) { while (src[n]) n++; } else n = (size_t)cc;
    bool lone = false; std::string o = to8(src, n, &lone);
    if (lone && cp == 65001 && (flags & 0x80)) { err(ERR_NO_UNICODE_TRANSLATION); return 0; }
    if (cc == -1) o += '\0';
    if (used) *used = 0;
    if (o.size() > (size_t)INT_MAX) { err(ERR_INVALID_PARAMETER); return 0; }
    if (cb == 0) return (int)o.size();
    if (o.size() > (size_t)cb) { err(ERR_INSUFFICIENT_BUFFER); return 0; }
    memcpy(dst, o.data(), o.size()); return (int)o.size();
  } catch (...) { err(ERR_NOT_ENOUGH_MEMORY); return 0; }
}

// ---- CRT: memory, errors, strings ------------------------------------------------------------------------------------------
void* sh_aligned_malloc(u64 size, u64 align) {
  if (align == 0 || (align & (align - 1)) || size > (1ull << 40)) { errno = EINVAL; return nullptr; }
  void* p = nullptr; if (align < sizeof(void*)) align = sizeof(void*);
  if (posix_memalign(&p, align, size ? size : 1) != 0) { errno = ENOMEM; return nullptr; }
  return p;
}
void sh_aligned_free(void* p) { free(p); }
int* sh_errno() { return &errno; }

// UCRT's texts, indexed by the Windows errno numbers (which equal Linux's below 34).
const char* const kErrText[43] = {
  "No error", "Operation not permitted", "No such file or directory", "No such process", "Interrupted function call",
  "Input/output error", "No such device or address", "Arg list too long", "Exec format error", "Bad file descriptor",
  "No child processes", "Resource temporarily unavailable", "Not enough space", "Permission denied", "Bad address",
  "Unknown error", "Device or resource busy", "File exists", "Improper link", "No such device", "Not a directory",
  "Is a directory", "Invalid argument", "Too many open files in system", "Too many open files",
  "Inappropriate I/O control operation", "Unknown error", "File too large", "No space left on device", "Invalid seek",
  "Read-only file system", "Too many links", "Broken pipe", "Numerical argument out of domain", "Result too large",
  "Unknown error", "Resource deadlock avoided", "Unknown error", "Filename too long", "No locks available",
  "Function not implemented", "Directory not empty", "Illegal byte sequence"};
const char* sh_strerror(int e) { return (e >= 0 && e < 43) ? kErrText[e] : "Unknown error"; }

const char* sh_strchr(const char* s, int c) { return strchr(s, c); }
const char* sh_strstr(const char* a, const char* b) { return strstr(a, b); }
char* sh_strncpy(char* d, const char* s, u64 n) { return strncpy(d, s, n); }
u64 sh_strnlen(const char* s, u64 n) { return strnlen(s, n); }
char* sh_strcat(char* d, const char* s) { return strcat(d, s); }
char* sh_strdup(const char* s) { return strdup(s); }
int sh_strnicmp(const char* a, const char* b, u64 n) { return strncasecmp(a, b, n); }
// Windows `long` is 32-bit: the strtol/strtoul family saturates to 32 bits with ERANGE.
int32_t sat32(long long v) {
  if (v > INT32_MAX) { errno = ERANGE; return INT32_MAX; }
  if (v < INT32_MIN) { errno = ERANGE; return INT32_MIN; }
  return (int32_t)v;
}
u32 satu32(unsigned long long v) {
  if (v > UINT32_MAX) {
    if (v >= 0xFFFFFFFF00000001ull) return (u32)v;  // a negative input wraps, as on Windows
    errno = ERANGE; return UINT32_MAX;
  }
  return (u32)v;
}
int sh_atoi(const char* s) { return sat32(strtoll(s, nullptr, 10)); }
double sh_atof(const char* s) { return strtod(s, nullptr); }
int32_t sh_strtol(const char* s, char** e, int b) { return sat32(strtoll(s, e, b)); }
long long sh_strtoll(const char* s, char** e, int b) { return strtoll(s, e, b); }
u32 sh_strtoul(const char* s, char** e, int b) { return satu32(strtoull(s, e, b)); }
unsigned long long sh_strtoull(const char* s, char** e, int b) { return strtoull(s, e, b); }
float sh_strtof(const char* s, char** e) { return strtof(s, e); }

struct QsortCtx { const void* cmp; };
int qsort_cb(const void* a, const void* b, void* c) {
  return (int32_t)win_callv(((QsortCtx*)c)->cmp, (u64)a, (u64)b);
}
void sh_qsort(void* base, u64 n, u64 size, const void* cmp) {
  if (!base || !cmp || n < 2 || size == 0) return;
  QsortCtx c{cmp}; qsort_r(base, n, size, qsort_cb, &c);
}

// ---- locale ---------------------------------------------------------------------------------------------------------------
// The "C" locale in UTF-8 mode: code page 65001, up to 4 bytes per character, decimal point ".".
struct WinLconv { char* p[10]; char c[8]; u16* w[8]; };
u16 g_wdot[2] = {'.', 0}, g_wempty[1] = {0};
char g_dot[] = ".", g_empty[] = "";
WinLconv g_lc = {{g_dot, g_empty, g_empty, g_empty, g_empty, g_empty, g_empty, g_empty, g_empty, g_empty},
                 {127, 127, 127, 127, 127, 127, 127, 127},
                 {g_wdot, g_wempty, g_wempty, g_wempty, g_wempty, g_wempty, g_wempty, g_wempty}};
WinLconv* sh_localeconv() { return &g_lc; }
u32 sh_lc_codepage() { return 65001; }
int sh_mb_cur_max() { return 4; }

// ---- multibyte <-> UTF-16 --------------------------------------------------------------------------------------------------
// mbstate_t is 8 bytes on Windows; its first 4 hold the pending half of a surrogate pair here (high half for wcrtomb, low
// half for mbrtowc). A null state uses a thread-local one.
struct MbState { u32 pending; u32 pad; };
MbState* mbs(void* ps) { static thread_local MbState t; return ps ? (MbState*)ps : &t; }

u64 sh_mbrtowc(u16* pwc, const char* s, u64 n, void* ps) {
  MbState* st = mbs(ps);
  if (!s) { st->pending = 0; return 0; }
  if (st->pending) { if (pwc) *pwc = (u16)st->pending; st->pending = 0; return (u64)-3; }
  if (n == 0) return (u64)-2;
  uint32_t cp; size_t k;
  int r = utf8_next((const uint8_t*)s, n, cp, k);
  if (r == 0) return (u64)-2;
  if (r < 0) { errno = kWinEilseq; return (u64)-1; }
  if (cp >= 0x10000) { cp -= 0x10000; if (pwc) *pwc = (u16)(0xD800 + (cp >> 10)); st->pending = 0xDC00 + (cp & 0x3FF); }
  else if (pwc) *pwc = (u16)cp;
  return cp == 0 && !st->pending ? 0 : k;
}
u64 sh_mbsrtowcs(u16* dst, const char** src, u64 len, void*) {
  if (!src || !*src) return 0;
  const uint8_t* p = (const uint8_t*)*src; u64 out = 0;
  for (;;) {
    uint32_t cp; size_t k;
    int r = utf8_next(p, 4, cp, k);  // the string is NUL-ended, so a prefix that ran out cannot be valid
    if (r != 1) { errno = kWinEilseq; if (dst) *src = (const char*)p; return (u64)-1; }
    u64 units = cp >= 0x10000 ? 2 : 1;
    if (dst && out + units > len) { *src = (const char*)p; return out; }
    if (dst) {
      if (cp >= 0x10000) { uint32_t c = cp - 0x10000; dst[out] = (u16)(0xD800 + (c >> 10)); dst[out + 1] = (u16)(0xDC00 + (c & 0x3FF)); }
      else dst[out] = (u16)cp;
    }
    if (cp == 0) { if (dst) *src = nullptr; return out; }
    out += units; p += k;
  }
}
u64 sh_wcrtomb(char* s, u16 wc, void* ps) {
  MbState* st = mbs(ps);
  if (!s) { st->pending = 0; return 1; }
  uint32_t cp = wc;
  if (st->pending) {
    uint32_t hi = st->pending; st->pending = 0;
    if (wc < 0xDC00 || wc > 0xDFFF) { errno = kWinEilseq; return (u64)-1; }
    cp = 0x10000 + ((hi - 0xD800) << 10) + (wc - 0xDC00);
  } else if (wc >= 0xD800 && wc <= 0xDBFF) { st->pending = wc; return 0; }
  else if (wc >= 0xDC00 && wc <= 0xDFFF) { errno = kWinEilseq; return (u64)-1; }
  std::string o; put_utf8(o, cp); memcpy(s, o.data(), o.size()); return o.size();
}

// ---- wide strings (UTF-16 on uint16_t, never wchar_t) ----------------------------------------------------------------------
u64 sh_wcslen(const u16* s) { u64 n = 0; while (s[n]) n++; return n; }
u64 sh_wcsnlen(const u16* s, u64 m) { u64 n = 0; while (n < m && s[n]) n++; return n; }

// The number parsers copy the ASCII prefix of the text (stopping at the first unit over 127) into a narrow buffer, run the
// narrow parser, and map its end pointer back. The true length is scanned first, so text of any length is consumed whole
// (a stack buffer up to 4096 units, a heap copy beyond). Non-ASCII digits and spaces are not recognised.
template <class F>
auto wide_num(const u16* s, u16** end, F f) -> decltype(f((const char*)nullptr, (char**)nullptr)) {
  size_t n = 0; while (s[n] && s[n] < 128) n++;
  char small[4097]; std::string big; char* buf = small;
  if (n > 4096) { big.assign(n + 1, '\0'); buf = &big[0]; }
  for (size_t i = 0; i < n; i++) buf[i] = (char)s[i];
  buf[n] = 0; char* e = nullptr;
  auto r = f(buf, &e);
  if (end) *end = (u16*)(s + (e - buf));
  return r;
}
int32_t sh_wcstol(const u16* s, u16** e, int b) { return wide_num(s, e, [&](const char* x, char** y) { return sat32(strtoll(x, y, b)); }); }
long long sh_wcstoll(const u16* s, u16** e, int b) { return wide_num(s, e, [&](const char* x, char** y) { return strtoll(x, y, b); }); }
u32 sh_wcstoul(const u16* s, u16** e, int b) { return wide_num(s, e, [&](const char* x, char** y) { return satu32(strtoull(x, y, b)); }); }
unsigned long long sh_wcstoull(const u16* s, u16** e, int b) { return wide_num(s, e, [&](const char* x, char** y) { return strtoull(x, y, b); }); }
double sh_wcstod(const u16* s, u16** e) { return wide_num(s, e, [&](const char* x, char** y) { return strtod(x, y); }); }

// strerror_s(buf, size, errnum): the UCRT text of errnum (the same table as strerror) copied into buf. A null buf or a zero size is
// EINVAL (22); a text that does not fit is ERANGE (34) with buf[0] = 0. Returns the errno value (0 on success), and also sets errno.
int sh_strerror_s(char* buf, u64 size, int e) {
  if (!buf || size == 0) { errno = EINVAL; return EINVAL; }
  const char* t = sh_strerror(e);
  size_t n = strlen(t);
  if (n + 1 > size) { buf[0] = 0; errno = ERANGE; return ERANGE; }
  memcpy(buf, t, n + 1);
  return 0;
}
// __sys_nerr(): a pointer to the count of the UCRT's error texts (43).
int* sh_sys_nerr() { static int n = 43; return &n; }

// wcstombs(dst, src, n): UTF-16 to UTF-8 (the CP_ACP here). A null dst gives the length the text needs. A lone surrogate is -1 with
// EILSEQ. A text that does not fit stops at the last whole character that does, with no NUL (as the C function does); the result is
// the number of bytes written, and a NUL is written (not counted) when there is room.
u64 sh_wcstombs(char* dst, const u16* src, u64 n) {
  if (!src) { errno = EINVAL; return (u64)-1; }
  try {
    size_t len = 0; while (len < (1u << 28) && src[len]) len++;
    bool lone = false; std::string o = to8(src, len, &lone);
    if (lone) { errno = kWinEilseq; return (u64)-1; }
    if (!dst) return o.size();
    u64 w = 0;
    for (size_t i = 0; i < o.size();) {
      size_t k = 1; while (i + k < o.size() && ((uint8_t)o[i + k] & 0xC0) == 0x80) k++;
      if (w + k > n) return w;
      memcpy(dst + w, o.data() + i, k); w += k; i += k;
    }
    if (w < n) dst[w] = 0;
    return w;
  } catch (...) { errno = ENOMEM; return (u64)-1; }
}
float sh_wcstof(const u16* s, u16** e) { return wide_num(s, e, [&](const char* x, char** y) { return strtof(x, y); }); }

// rand_s(unsigned* p): a random value from the system's source. A null p is EINVAL (22), which is also set in errno and returned.
int sh_rand_s(u32* p) {
  if (!p) { errno = EINVAL; return EINVAL; }
  u32 v = 0; size_t got = 0;
  while (got < sizeof v) {
    ssize_t r = getrandom(reinterpret_cast<char*>(&v) + got, sizeof v - got, 0);
    if (r < 0) { if (errno == EINTR) continue; errno = EIO; return EIO; }
    got += (size_t)r;
  }
  *p = v;
  return 0;
}
// _read(fd, buf, n): no descriptor of a mod's own exists (fopen gives FILE*, CreateFile gives handles), so every fd is an invalid
// one: -1 with errno EBADF (9), as the CRT answers a descriptor it never opened (the count is not looked at).
int sh_read(int, void*, u32) {
  NoteToLog("_read: refused (a mod has no file descriptors; use fopen or CreateFile)");
  errno = EBADF;
  return -1;
}

// ---- FormatMessageA / LocalFree ---------------------------------------------------------------------------------------------
// Supported: FORMAT_MESSAGE_FROM_SYSTEM (0x1000) with the English texts of the system errors HSML itself reports (below),
// FORMAT_MESSAGE_IGNORE_INSERTS (0x200, there are no inserts in those texts) and FORMAT_MESSAGE_ALLOCATE_BUFFER (0x100; buf is then
// a char** and the block is freed by LocalFree). A line-width in bits 0-7, FROM_STRING, FROM_HMODULE and FROM_SYSTEM
// without IGNORE_INSERTS and an argument list are not supported: ERROR_CALL_NOT_IMPLEMENTED (120), with a log line. The language is 0, or
// US English (0x409) or neutral (0x400/0x09); another one is ERROR_RESOURCE_LANG_NOT_FOUND (1815). An id without a text is
// ERROR_MR_MID_NOT_FOUND (317). A buffer that is too small is ERROR_INSUFFICIENT_BUFFER (122) and 0. The result is the number of
// characters without the terminating NUL; every text ends with "\r\n", as Windows' do.
struct WinMsg { u32 id; const char* text; };
const WinMsg kWinMsg[] = {
  {0, "The operation completed successfully."}, {2, "The system cannot find the file specified."},
  {3, "The system cannot find the path specified."}, {5, "Access is denied."}, {6, "The handle is invalid."},
  {8, "Not enough memory resources are available to process this command."}, {87, "The parameter is incorrect."},
  {122, "The data area passed to a system call is too small."},
  {123, "The filename, directory name, or volume label syntax is incorrect."}, {126, "The specified module could not be found."},
  {127, "The specified procedure could not be found."}, {183, "Cannot create a file when that file already exists."},
  {299, "Only part of a ReadProcessMemory or WriteProcessMemory request was completed."}, {487, "Attempt to access invalid address."},
  {998, "Invalid access to memory location."}, {1460, "This operation returned because the timeout period expired."},
};
u32 sh_format_message_a(u32 flags, const void*, u32 id, u32 lang, char* buf, u32 size, const void*) {
  if ((flags & 0xFF) || !(flags & 0x1000) || !(flags & 0x200) || (flags & 0x800) || (flags & 0x400)) {
    NoteToLog("FormatMessageA: refused (only FROM_SYSTEM with IGNORE_INSERTS, optionally ALLOCATE_BUFFER, is supported)");
    err(120); return 0;
  }
  if (lang != 0 && lang != 0x409 && lang != 0x400 && lang != 0x09) { err(1815); return 0; }
  const char* t = nullptr;
  for (const WinMsg& m : kWinMsg) if (m.id == id) t = m.text;
  if (!t) { err(317); return 0; }
  std::string o = std::string(t) + "\r\n";
  if (flags & 0x100) {
    if (!buf) { err(ERR_INVALID_PARAMETER); return 0; }
    char* p = static_cast<char*>(sh_global_alloc(0, o.size() + 1));
    if (!p) return 0;
    memcpy(p, o.c_str(), o.size() + 1);
    memcpy(buf, &p, sizeof p);
    return (u32)o.size();
  }
  if (!buf || size < o.size() + 1) { err(ERR_INSUFFICIENT_BUFFER); return 0; }
  memcpy(buf, o.c_str(), o.size() + 1);
  return (u32)o.size();
}
// LocalFree(h): NULL is NULL with no error; a block FormatMessageA (or GlobalAlloc) gave is freed (NULL); anything else is returned
// unchanged with ERROR_INVALID_HANDLE.
void* sh_local_free(void* p) {
  if (!p) return nullptr;
  return sh_global_free(p);
}

// ---- _assert -------------------------------------------------------------------------------------------------------------
// Logs the failed expression, then ends the process the way an unhandled exception does (SIGSEGV, status 139).
[[noreturn]] void sh_assert(const char* msg, const char* file, u32 line) {
  char b[640];
  snprintf(b, sizeof b, "assertion failed in a mod: %.256s (%.200s:%u); the process ends here", msg ? msg : "?", file ? file : "?", line);
  NoteToLog(b);
  signal(SIGSEGV, SIG_DFL); signal(SIGABRT, SIG_DFL);
  sigset_t m; sigemptyset(&m); sigaddset(&m, SIGSEGV); sigprocmask(SIG_UNBLOCK, &m, nullptr);
  raise(SIGSEGV); _exit(139);
}

// ---- __stdio_common_vsscanf --------------------------------------------------------------------------------------------------
// The va_list is an array of 8-byte slots holding the output pointers. The format is read first: assignments are counted
// (`%%` and `%*` do not count), more than 16 is refused with -1 / EINVAL and one log line, and only that many slots are read.
// The format is rewritten for glibc where the sizes differ: Windows `l` on an integer is 32-bit (dropped), `L` on a float is a
// double, I64 is ll, I32 is nothing. Wide conversions (%ls %lc %l[ %S %C) write 16-bit units, so they are refused too.
constexpr int kMaxScan = 16;
bool scan_format(const char* f, std::string& out, int& count, const char** why) {
  count = 0;
  for (; *f; f++) {
    if (*f != '%') { out += *f; continue; }
    f++;
    if (*f == '%') { out += "%%"; continue; }
    std::string spec = "%"; bool star = false;
    if (*f == '*') { star = true; spec += '*'; f++; }
    while (*f >= '0' && *f <= '9') { spec += *f++; if (spec.size() > 12) { *why = "field width too long"; return false; } }
    int lm = 0;  // 1 h, 2 hh, 3 l, 4 ll, 5 L, 6 I64, 7 I32, 8 I, 9 z/j/t
    if (f[0] == 'h' && f[1] == 'h') { lm = 2; f += 2; } else if (*f == 'h') { lm = 1; f++; }
    else if (f[0] == 'l' && f[1] == 'l') { lm = 4; f += 2; } else if (*f == 'l') { lm = 3; f++; }
    else if (*f == 'L') { lm = 5; f++; }
    else if (f[0] == 'I' && f[1] == '6' && f[2] == '4') { lm = 6; f += 3; }
    else if (f[0] == 'I' && f[1] == '3' && f[2] == '2') { lm = 7; f += 3; }
    else if (*f == 'I') { lm = 8; f++; }
    else if (*f == 'z' || *f == 'j' || *f == 't') { lm = 9; spec += *f++; }
    char c = *f;
    if (!c) { *why = "format ends inside a conversion"; return false; }
    bool isInt = strchr("diouxX", c) != nullptr, isFlt = strchr("eEfFgGaA", c) != nullptr;
    if (c == 'S' || c == 'C' || (lm == 3 && (c == 's' || c == 'c' || c == '['))) { *why = "wide-character conversions are not supported"; return false; }
    if (!isInt && !isFlt && !strchr("scp[n", c)) { *why = "unknown conversion"; return false; }
    if (lm == 9 && !isInt && c != 'n') { *why = "bad length modifier"; return false; }
    if ((lm == 3 && isFlt) || lm == 5) { if (isFlt) spec += 'l'; else if (lm == 5) { *why = "bad length modifier"; return false; } }
    else if (lm == 1) spec += 'h'; else if (lm == 2) spec += "hh";
    else if (lm == 4 || lm == 6 || lm == 8) { if (isInt || c == 'n') spec += "ll"; else { *why = "bad length modifier"; return false; } }
    // lm 3 on an integer, lm 7: dropped (32-bit)
    spec += c;
    if (c == '[') {  // the set runs to the first ']' after an optional '^' and an optional leading ']'
      if (f[1] == '^') { spec += '^'; f++; }
      if (f[1] == ']') { spec += ']'; f++; }
      while (f[1] && f[1] != ']') { spec += f[1]; f++; }
      if (!f[1]) { *why = "unterminated set"; return false; }
      spec += ']'; f++;
    }
    out += spec;
    if (!star) { count++; if (count > kMaxScan) { *why = "too many conversions"; return false; } }
  }
  return true;
}
int sh_vsscanf(u64, const char* buf, u64 len, const char* fmt, void*, const char* va) {
  if (!buf || !fmt) { errno = EINVAL; return -1; }
  std::string f; int count = 0; const char* why = "";
  try {
    if (!scan_format(fmt, f, count, &why)) {
      char b[160]; snprintf(b, sizeof b, "vsscanf: refused (%s; at most %d conversions)", why, kMaxScan); NoteToLog(b);
      errno = EINVAL; return -1;
    }
    void* a[kMaxScan] = {};
    for (int i = 0; i < count; i++) memcpy(&a[i], va + 8 * i, 8);
    std::string copy; const char* src = buf;
    if (len != ~0ull) { size_t n = strnlen(buf, len); copy.assign(buf, n); src = copy.c_str(); }
    return sscanf(src, f.c_str(), a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15]);
  } catch (...) { errno = ENOMEM; return -1; }
}

// ---- float / double ----------------------------------------------------------------------------------------------------------
#define F1(n) (const void*)static_cast<float (*)(float)>(::n)
#define F2(n) (const void*)static_cast<float (*)(float, float)>(::n)
#define D1(n) (const void*)static_cast<double (*)(double)>(::n)
#define D2(n) (const void*)static_cast<double (*)(double, double)>(::n)

#define R(c, n, f) {n, reinterpret_cast<const void*>(f), c, nullptr}
#define RF(c, n, f) R(c, n, f)
RtEntry g_rt[] = {
  R(K32, "FlsAlloc", &sh_fls_alloc), R(K32, "FlsGetValue", &sh_fls_get), R(K32, "FlsSetValue", &sh_fls_set), R(K32, "FlsFree", &sh_fls_free),
  R(K32, "InitOnceExecuteOnce", &sh_init_once),
  R(K32, "QueryPerformanceCounter", &sh_qpc), R(K32, "QueryPerformanceFrequency", &sh_qpf),
  R(K32, "GetSystemTimeAsFileTime", &sh_filetime), R(K32, "GetLocalTime", &sh_local_time), R(K32, "GetTickCount", &sh_tick_count),
  R(K32, "IsDebuggerPresent", &sh_is_debugger), R(K32, "OutputDebugStringA", &sh_output_debug),
  R(K32, "GlobalAlloc", &sh_global_alloc), R(K32, "GlobalFree", &sh_global_free), R(K32, "GlobalLock", &sh_global_lock),
  R(K32, "GlobalUnlock", &sh_global_unlock), R(K32, "GlobalSize", &sh_global_size),
  R(K32, "MultiByteToWideChar", &sh_mb2wc), R(K32, "WideCharToMultiByte", &sh_wc2mb),
  R(CRT, "_aligned_malloc", &sh_aligned_malloc), R(CRT, "_aligned_free", &sh_aligned_free), R(CRT, "_assert", &sh_assert),
  R(CRT, "_errno", &sh_errno), R(CRT, "strerror", &sh_strerror),
  R(CRT, "strchr", &sh_strchr), R(CRT, "strstr", &sh_strstr), R(CRT, "strncpy", &sh_strncpy), R(CRT, "strnlen", &sh_strnlen),
  R(CRT, "strcat", &sh_strcat), R(CRT, "_strdup", &sh_strdup), R(CRT, "_strnicmp", &sh_strnicmp), R(CRT, "atoi", &sh_atoi),
  R(CRT, "atof", &sh_atof), R(CRT, "strtol", &sh_strtol), R(CRT, "strtoll", &sh_strtoll), R(CRT, "strtoul", &sh_strtoul),
  R(CRT, "strtoull", &sh_strtoull), R(CRT, "strtof", &sh_strtof), R(CRT, "qsort", &sh_qsort),
  R(CRT, "localeconv", &sh_localeconv), R(CRT, "___lc_codepage_func", &sh_lc_codepage), R(CRT, "___mb_cur_max_func", &sh_mb_cur_max),
  R(CRT, "mbrtowc", &sh_mbrtowc), R(CRT, "mbsrtowcs", &sh_mbsrtowcs), R(CRT, "wcrtomb", &sh_wcrtomb),
  R(CRT, "wcslen", &sh_wcslen), R(CRT, "wcsnlen", &sh_wcsnlen), R(CRT, "wcstol", &sh_wcstol), R(CRT, "wcstoll", &sh_wcstoll),
  R(CRT, "wcstoul", &sh_wcstoul), R(CRT, "wcstoull", &sh_wcstoull), R(CRT, "wcstod", &sh_wcstod),
  R(CRT, "__stdio_common_vsscanf", &sh_vsscanf),
  RF(CRT, "sinf", F1(sinf)), RF(CRT, "cosf", F1(cosf)), RF(CRT, "acosf", F1(acosf)), RF(CRT, "atan2f", F2(atan2f)),
  RF(CRT, "ceilf", F1(ceilf)), RF(CRT, "fmodf", F2(fmodf)), RF(CRT, "logf", F1(logf)), RF(CRT, "powf", F2(powf)),
  RF(CRT, "sqrtf", F1(sqrtf)), RF(CRT, "log", D1(log)), RF(CRT, "pow", D2(pow)),
  RF(CRT, "sin", D1(sin)), RF(CRT, "cos", D1(cos)), RF(CRT, "tan", D1(tan)), RF(CRT, "exp", D1(exp)), RF(CRT, "sqrt", D1(sqrt)),
  RF(CRT, "cbrt", D1(cbrt)), RF(CRT, "ceil", D1(ceil)), RF(CRT, "floor", D1(floor)), RF(CRT, "atan2", D2(atan2)),
  RF(CRT, "fmod", D2(fmod)), RF(CRT, "hypot", D2(hypot)),
  R(CRT, "strerror_s", &sh_strerror_s), R(CRT, "__sys_nerr", &sh_sys_nerr), R(CRT, "wcstombs", &sh_wcstombs),
  R(CRT, "wcstof", &sh_wcstof), R(CRT, "rand_s", &sh_rand_s), R(CRT, "_read", &sh_read),
  R(K32, "FormatMessageA", &sh_format_message_a), R(K32, "LocalFree", &sh_local_free),
};

}  // namespace

bool global_size(const void* p, uint64_t& n) {
  std::lock_guard<std::mutex> g(g_gMu);
  auto it = gset().find(const_cast<void*>(p));
  if (it == gset().end()) return false;
  n = it->second.size; return true;
}
bool global_info(const void* p, uint64_t& n, uint64_t& gen) {
  std::lock_guard<std::mutex> g(g_gMu);
  auto it = gset().find(const_cast<void*>(p));
  if (it == gset().end()) return false;
  n = it->second.size; gen = it->second.gen; return true;
}
bool global_release_gen(void* p, uint64_t gen) {
  { std::lock_guard<std::mutex> g(g_gMu);
    auto it = gset().find(p);
    if (it == gset().end() || it->second.gen != gen) return false;
    gset().erase(it); }
  free(p); return true;
}
void* global_new(uint64_t n) { return sh_global_alloc(0, n); }
bool global_release(void* p) {
  { std::lock_guard<std::mutex> g(g_gMu); if (!gset().erase(p)) return false; }
  free(p); return true;
}

void fls_thread_exit() {
  // The callbacks may set values again: a few rounds, as Windows does (it gives up after 4).
  for (int round = 0; round < 4; round++) {
    struct Call { void* cb; void* v; };
    std::vector<Call> calls;
    {
      std::lock_guard<std::mutex> g(g_flsMu);
      for (u32 i = 0; i < kFls; i++) {
        if (t_fls.v[i].gen == g_fls[i].gen && g_fls[i].used && t_fls.v[i].v && g_fls[i].cb) calls.push_back({g_fls[i].cb, t_fls.v[i].v});
        t_fls.v[i].v = nullptr;
      }
    }
    if (calls.empty()) break;
    for (auto& c : calls) win_callv(c.cb, (u64)c.v);
  }
}

RtEntry* rt_table(size_t& n) { n = sizeof g_rt / sizeof g_rt[0]; return g_rt; }
std::string utf16_to_utf8(const u16* s, size_t n) { return to8(s, n, nullptr); }
std::u16string utf8_to_utf16(const char* s, size_t n) { return to16(s, n, nullptr); }

}  // namespace pe

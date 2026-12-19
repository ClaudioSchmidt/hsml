// HSML core, Linux: the import table (shims.hpp). The Windows functions the surveyed DLL mods import, as SysV functions
// behind Win64 thunks: the UCRT sets (memory, strings, printf, the onexit table), KERNEL32 (sync, TLS, memory, file
// mappings, time, WriteProcessMemory into this process, last error) and bcrypt's BCryptHash (SHA-256 only). The names of
// the DLLs are matched case-insensitively and the UCRT's "api-ms-win-crt-*" sets as one family. The file calls (CRT stdio,
// CreateFile, ReadFile, the Find calls, attributes) are in files.cpp, confined to the game and mod folders. Each function keeps the Windows contract the mods rely on (return values, SetLastError); an import that is not in
// the table refuses the DLL by name (pe.cpp).
#include "shims.hpp"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <linux/futex.h>
#include <sched.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "clip.hpp"
#include "files.hpp"
#include "funcsyms.hpp"
#include "pe.hpp"
#include "rt.hpp"
#include "sha256.hpp"
#include "threads.hpp"
#include "tls.hpp"
#include "unwind.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

typedef uint64_t u64;
typedef uint32_t u32;

constexpr u32 ERR_ACCESS_DENIED = 5, ERR_INVALID_HANDLE = 6, ERR_INVALID_PARAMETER = 87,
              ERR_INVALID_NAME = 123, ERR_MOD_NOT_FOUND = 126, ERR_ALREADY_EXISTS = 183, ERR_PARTIAL_COPY = 299,
              ERR_NOACCESS = 998, ERR_INVALID_ADDRESS = 487, ERR_NOT_ENOUGH_MEMORY = 8, ERR_PROC_NOT_FOUND = 127,
              ERR_TIMEOUT = 1460;

// ---- Windows printf over a Win64 va_list (an array of 8-byte slots) ----

struct VaReader {
  const char* p;
  u64 next() { u64 v; memcpy(&v, p, 8); p += 8; return v; }
  double next_double() { u64 v = next(); double d; memcpy(&d, &v, 8); return d; }
};

// A wide string argument (UTF-16, NUL-terminated or cut by the precision) as UTF-8. Reads at most kMaxWideArg units, so a
// string without a terminator cannot run away; the result is cut there.
constexpr size_t kMaxWideArg = 1u << 20;
std::string wide_arg(const uint16_t* w, int prec) {
  if (!w) return "(null)";
  size_t n = 0, cap = prec >= 0 ? (size_t)prec : kMaxWideArg;
  if (cap > kMaxWideArg) cap = kMaxWideArg;
  while (n < cap && w[n]) n++;
  return utf16_to_utf8(w, n);
}

// wide: the wprintf family, where a plain %s / %c is wide and %S / %C narrow (the other way round in the narrow family).
std::string format_win(const char* fmt, const char* va, bool wide = false) {
  VaReader ap{va};
  std::string out;
  for (const char* f = fmt; *f;) {
    if (*f != '%') { out += *f++; continue; }
    const char* start = f++;
    if (*f == '%') { out += '%'; f++; continue; }
    std::string flags;
    while (*f && strchr("-+ #0", *f)) flags += *f++;
    // Width and precision are capped (kMaxField): a format of a mod must not make this allocate gigabytes. The digits
    // are read in a wider type that stops growing at the cap, so no input overflows it.
    constexpr long long kMaxField = 4096;
    long long width = -1, prec = -1;
    if (*f == '*') {
      long long w = (int32_t)ap.next(); f++;   // (as long long, so that INT_MIN has an absolute value)
      if (w < 0) { flags += '-'; w = -w; }
      width = w > kMaxField ? kMaxField : w;
    } else if (*f >= '0' && *f <= '9') {
      width = 0;
      while (*f >= '0' && *f <= '9') { if (width < kMaxField) width = width * 10 + (*f - '0'); f++; }
      if (width > kMaxField) width = kMaxField;
    }
    if (*f == '.') {
      f++;
      prec = 0;
      if (*f == '*') {
        long long q = (int32_t)ap.next(); f++;
        prec = q < 0 ? -1 : q > kMaxField ? kMaxField : q;   // (a negative precision counts as none)
      } else {
        while (*f >= '0' && *f <= '9') { if (prec < kMaxField) prec = prec * 10 + (*f - '0'); f++; }
        if (prec > kMaxField) prec = kMaxField;
      }
    }
    std::string len;
    for (;;) {
      if (!strncmp(f, "hh", 2)) { len = "hh"; f += 2; }
      else if (!strncmp(f, "ll", 2)) { len = "ll"; f += 2; }
      else if (!strncmp(f, "I64", 3)) { len = "ll"; f += 3; }
      else if (!strncmp(f, "I32", 3)) { len = ""; f += 3; }
      else if (*f == 'h') { len = "h"; f++; }
      else if (*f == 'l') { len = "l"; f++; }
      else if (*f == 'w') { len = "w"; f++; }
      else if (*f == 'z' || *f == 't' || *f == 'j') { len = "ll"; f++; }
      else if (*f == 'L') { len = "L"; f++; }
      else if (*f == 'I' ) { len = "ll"; f++; }  // %Id: pointer-sized
      else break;
    }
    char conv = *f;
    if (!conv) { out.append(start); break; }
    f++;
    std::string spec = "%" + flags;
    if (width >= 0) spec += std::to_string(width);
    if (prec >= 0) spec += "." + std::to_string(prec);
    auto emit = [&](const std::string& s2, auto val) {
      int n = snprintf(nullptr, 0, s2.c_str(), val);
      if (n < 0) return;
      std::vector<char> b((size_t)n + 1);
      snprintf(b.data(), b.size(), s2.c_str(), val);
      out.append(b.data(), (size_t)n);
    };
    switch (conv) {
      case 'd': case 'i': {
        u64 raw = ap.next();
        if (len == "ll") emit(spec + "lld", (long long)raw);
        else if (len == "h") emit(spec + "hd", (int)(int16_t)raw);
        else if (len == "hh") emit(spec + "hhd", (int)(int8_t)raw);
        else emit(spec + "d", (int)(int32_t)raw);
        break;
      }
      case 'u': case 'x': case 'X': case 'o': {
        u64 raw = ap.next();
        std::string c(1, conv);
        if (len == "ll") emit(spec + "ll" + c, (unsigned long long)raw);
        else if (len == "h") emit(spec + "h" + c, (unsigned)(uint16_t)raw);
        else if (len == "hh") emit(spec + "hh" + c, (unsigned)(uint8_t)raw);
        else emit(spec + c, (unsigned)(uint32_t)raw);
        break;
      }
      case 'c': case 'C': case 's': case 'S': {
        bool upper = conv == 'C' || conv == 'S', isc = conv == 'c' || conv == 'C';
        bool wideArg = len == "l" || len == "w" ? true : len == "h" ? false : (wide != upper);
        std::string wspec = "%" + flags + (width >= 0 ? std::to_string(width) : "") + "s";
        if (isc) {
          u64 raw = ap.next();
          if (wideArg) {
            uint16_t u = (uint16_t)raw;
            emit(wspec, utf16_to_utf8(&u, 1).c_str());
          } else emit(spec + "c", (int)(uint8_t)raw);
        } else if (wideArg) {
          emit(wspec, wide_arg((const uint16_t*)ap.next(), prec).c_str());
        } else {
          const char* s = (const char*)ap.next();
          emit(spec + "s", s ? s : "(null)");
        }
        break;
      }
      case 'p': {
        u64 raw = ap.next();
        // Windows prints pointers as 16 upper-case hex digits
        emit("%016llX", (unsigned long long)raw);
        break;
      }
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        emit(spec + conv, ap.next_double());
        break;
      case 'n':
        out += "(%n refused)";
        ap.next();
        break;
      default:
        out.append(start, (size_t)(f - start));
        break;
    }
  }
  return out;
}

// No exception may leave a shim: it would unwind through a Win64 thunk into DLL code. An allocation failure (or any
// other exception) in the formatting is -1.
u64 sh_vfprintf(u64, FILE* stream, const char* fmt, u64, const char* va) {
  u64 caller = take_caller();   // (first, before the formatting runs anything)
  if (!stream || !fmt) return (u64)-1;
  std::string s;
  try { s = format_win(fmt, va); } catch (...) { return (u64)-1; }
  return sh_stream_write(stream, s.data(), s.size(), caller) ? (u64)s.size() : (u64)-1;
}

// __stdio_common_vfwprintf: the format is UTF-16; the output goes to the stream as UTF-8 (the host's streams are byte streams) and
// the result is the number of UTF-16 units the Windows call would have written. A format with a lone surrogate gets U+FFFD.
u64 sh_vfwprintf(u64, FILE* stream, const uint16_t* fmt, u64, const char* va) {
  u64 caller = take_caller();
  if (!stream || !fmt) return (u64)-1;
  size_t n = 0;
  while (n <= kMaxWideArg && fmt[n]) n++;
  if (n > kMaxWideArg) return (u64)-1;
  std::string s;
  size_t units;
  try {
    std::string f8 = utf16_to_utf8(fmt, n);
    s = format_win(f8.c_str(), va, true);
    units = utf8_to_utf16(s.data(), s.size()).size();
  } catch (...) { return (u64)-1; }
  return sh_stream_write(stream, s.data(), s.size(), caller) ? (u64)units : (u64)-1;
}

// The bounded write of the sprintf family, in units of C (char or UTF-16): the options a CRT header passes are bit 0 =
// _CRT_INTERNAL_PRINTF_LEGACY_VSPRINTF_NULL_TERMINATION (what _vsnprintf passes), bit 1 = _CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR
// (vsnprintf). Behaviour as documented for _vsnprintf / vsnprintf (Microsoft Learn, "vsnprintf, _vsnprintf ...": "Behavior summary") and as
// Wine's ucrtbase tests pin it for all three modes (legacy bit first, as Wine's implementation tests it).
template <class C>
static u64 sprintf_out(u64 options, C* buf, u64 count, const std::basic_string<C>& s) {
  if (count == (u64)-1) {  // unbounded _vsprintf
    if (!buf) return (u64)-1;
    memcpy(buf, s.c_str(), (s.size() + 1) * sizeof(C));
    return s.size();
  }
  bool legacy = options & 1, standard = options & 2;
  if (!buf) return count == 0 ? s.size() : (u64)-1;  // no buffer and count 0: the length needed, in every mode
  if (count == 0) return standard && !legacy ? s.size() : (legacy && s.empty() ? 0 : (u64)-1);
  if (s.size() < count) {
    memcpy(buf, s.c_str(), (s.size() + 1) * sizeof(C));
    return s.size();
  }
  if (legacy) {  // _vsnprintf: count characters and no NUL (also when it fits exactly: the result is count); -1 when cut
    memcpy(buf, s.data(), count * sizeof(C));
    return s.size() == count ? count : (u64)-1;
  }
  memcpy(buf, s.data(), (count - 1) * sizeof(C));
  buf[count - 1] = 0;
  return standard ? s.size() : (u64)-2;  // neither bit: always terminated, and -2 when cut (the _vsprintf_s family's truncation)
}

u64 sh_vsprintf(u64 options, char* buf, u64 count, const char* fmt, u64, const char* va) {
  if (!fmt) return (u64)-1;
  std::string s;
  try { s = format_win(fmt, va); } catch (...) { return (u64)-1; }
  return sprintf_out<char>(options, buf, count, s);
}

// __stdio_common_vswprintf: the same, with a UTF-16 format and buffer; counts are in UTF-16 units. A format with a lone surrogate
// gets U+FFFD (as in __stdio_common_vfwprintf).
u64 sh_vswprintf(u64 options, uint16_t* buf, u64 count, const uint16_t* fmt, u64, const char* va) {
  if (!fmt) return (u64)-1;
  size_t n = 0;
  while (n <= kMaxWideArg && fmt[n]) n++;
  if (n > kMaxWideArg) return (u64)-1;
  std::u16string w;
  try {
    std::string f8 = utf16_to_utf8(fmt, n);
    std::string o = format_win(f8.c_str(), va, true);
    w = utf8_to_utf16(o.data(), o.size());
  } catch (...) { return (u64)-1; }
  return sprintf_out<char16_t>(options, reinterpret_cast<char16_t*>(buf), count, w);
}

FILE* sh_iob_func(u32 n) { return n == 0 ? stdin : n == 1 ? stdout : n == 2 ? stderr : nullptr; }

int sh_stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
void sh_abort() { abort(); }

u64 sh_initterm(void** b, void** e) {
  for (; b < e; b++)
    if (*b) win_call(*b, nullptr, 0);
  return 0;
}
u64 sh_initterm_e(void** b, void** e) {
  for (; b < e; b++)
    if (*b) {
      u32 r = (u32)win_call(*b, nullptr, 0);
      if (r) return r;
    }
  return 0;
}

// ---- futex helpers ----
long futex(std::atomic<u32>* a, int op, u32 val) {
  return syscall(SYS_futex, (u32*)a, op | FUTEX_PRIVATE_FLAG, val, nullptr, nullptr, 0);
}

// ---- SRW locks: word 0 = state (0 free, 0x80000000 exclusive, else readers), word 1 = waiters ----
struct Srw { std::atomic<u32> state; std::atomic<u32> waiters; };
constexpr u32 kExcl = 0x80000000u;

void sh_srw_init(Srw* l) { l->state = 0; l->waiters = 0; }
bool srw_try_x(Srw* l) { u32 e = 0; return l->state.compare_exchange_strong(e, kExcl); }
bool srw_try_s(Srw* l) {
  u32 s = l->state.load();
  while (!(s & kExcl)) {
    if (l->state.compare_exchange_weak(s, s + 1)) return true;
  }
  return false;
}
template <typename Try>
void srw_acquire(Srw* l, Try t) {
  while (!t(l)) {
    u32 s = l->state.load();
    l->waiters.fetch_add(1);
    futex(&l->state, FUTEX_WAIT, s);
    l->waiters.fetch_sub(1);
  }
}
void srw_wake(Srw* l) { if (l->waiters.load() > 0) futex(&l->state, FUTEX_WAKE, INT_MAX); }
void sh_srw_acq_x(Srw* l) { srw_acquire(l, srw_try_x); }
void sh_srw_acq_s(Srw* l) { srw_acquire(l, srw_try_s); }
u32 sh_srw_try_x(Srw* l) { return srw_try_x(l); }
u32 sh_srw_try_s(Srw* l) { return srw_try_s(l); }
void sh_srw_rel_x(Srw* l) { l->state.store(0); srw_wake(l); }
void sh_srw_rel_s(Srw* l) { if (l->state.fetch_sub(1) == 1) srw_wake(l); }

// ---- CRITICAL_SECTION (40 bytes): lock word at +8 (0 free, 1 locked, 2 contended), recursion +12, owner +16 ----
struct Cs { u64 debug; std::atomic<u32> lock; u32 recursion; std::atomic<u64> owner; u64 sem; u64 spin; };
static_assert(sizeof(Cs) == 40, "CRITICAL_SECTION");
u64 my_tid() { static thread_local u64 t = (u64)syscall(SYS_gettid); return t; }

void sh_cs_init(Cs* c) { memset((void*)c, 0, sizeof *c); }
u32 sh_cs_init_ex(Cs* c, u32, u32) { sh_cs_init(c); return 1; }
u32 cs_try(Cs* c) {
  u64 me = my_tid();
  if (c->owner.load() == me) { c->recursion++; return 1; }
  u32 e = 0;
  if (!c->lock.compare_exchange_strong(e, 1)) return 0;
  c->owner.store(me);
  c->recursion = 1;
  return 1;
}
void sh_cs_enter(Cs* c) {
  if (cs_try(c)) return;
  for (;;) {
    u32 prev = c->lock.exchange(2);
    if (prev == 0) break;
    futex(&c->lock, FUTEX_WAIT, 2);
  }
  c->owner.store(my_tid());
  c->recursion = 1;
}
void sh_cs_leave(Cs* c) {
  if (c->owner.load() != my_tid()) return;
  if (--c->recursion) return;
  c->owner.store(0);
  if (c->lock.exchange(0) == 2) futex(&c->lock, FUTEX_WAKE, 1);
}
void sh_cs_delete(Cs* c) { sh_cs_init(c); }

// ---- TLS ----
// Which indexes are allocated, and which were ever handed out. A freed index is not handed out again (a stale
// TlsGetValue of it would otherwise read another DLL's slot; 64 slots are far more than the surveyed mods take), but
// it is no longer valid: Free, Get and Set of an index that is not allocated fail with ERROR_INVALID_PARAMETER.
std::mutex g_tlsMu;
bool g_tlsUsed[kTebTlsSlotCount], g_tlsLive[kTebTlsSlotCount];
bool tls_valid(u32 i) {
  std::lock_guard<std::mutex> g(g_tlsMu);
  return i < kTebTlsSlotCount && g_tlsLive[i];
}
u32 sh_tls_alloc() {
  std::lock_guard<std::mutex> g(g_tlsMu);
  for (u32 i = 0; i < kTebTlsSlotCount; i++)
    if (!g_tlsUsed[i]) { g_tlsUsed[i] = g_tlsLive[i] = true; return i; }
  set_last_error(ERR_NOT_ENOUGH_MEMORY);
  return 0xFFFFFFFFu;
}
u32 sh_tls_free(u32 i) {
  std::lock_guard<std::mutex> g(g_tlsMu);
  if (i >= kTebTlsSlotCount || !g_tlsLive[i]) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  g_tlsLive[i] = false;
  return 1;
}
u64 sh_tls_get(u32 i) {
  if (!tls_valid(i) || !teb_ensure()) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  u64 v;
  memcpy(&v, teb_current() + kTebTlsSlots + 8 * i, 8);
  set_last_error(0);
  return v;
}
u32 sh_tls_set(u32 i, u64 v) {
  if (!tls_valid(i) || !teb_ensure()) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  memcpy(teb_current() + kTebTlsSlots + 8 * i, &v, 8);
  return 1;
}

// ---- memory ----
constexpr u32 MEM_COMMIT = 0x1000, MEM_RESERVE = 0x2000, MEM_DECOMMIT = 0x4000, MEM_RELEASE = 0x8000,
              MEM_FREE = 0x10000, MEM_PRIVATE = 0x20000, MEM_MAPPED = 0x40000, MEM_IMAGE = 0x1000000;
constexpr u64 kPage = 4096, kGran = 0x10000;

int prot_from_win(u32 p, bool* ok) {
  *ok = true;
  switch (p & 0xff) {
    case 0x01: return PROT_NONE;
    case 0x02: return PROT_READ;
    case 0x04: case 0x08: return PROT_READ | PROT_WRITE;
    case 0x10: return PROT_EXEC;
    case 0x20: return PROT_READ | PROT_EXEC;
    case 0x40: case 0x80: return PROT_READ | PROT_WRITE | PROT_EXEC;
  }
  *ok = false;
  return 0;
}
u32 prot_to_win(const char* perms) {
  bool r = perms[0] == 'r', w = perms[1] == 'w', x = perms[2] == 'x';
  if (x) return w ? 0x40 : r ? 0x20 : 0x10;
  if (w) return 0x04;
  return r ? 0x02 : 0x01;
}

struct MapRegion { u64 lo, hi; char perms[5]; bool file; };
std::vector<MapRegion> read_maps() {
  std::vector<MapRegion> v;
  FILE* f = fopen("/proc/self/maps", "r");
  if (!f) return v;
  char line[1024];
  while (fgets(line, sizeof line, f)) {
    MapRegion r{};
    unsigned long long lo, hi, off, ino;
    char perms[8], dev[16];
    int n = 0;
    if (sscanf(line, "%llx-%llx %7s %llx %15s %llu %n", &lo, &hi, perms, &off, dev, &ino, &n) < 6) continue;
    r.lo = lo; r.hi = hi;
    memcpy(r.perms, perms, 4); r.perms[4] = 0;
    r.file = n > 0 && line[n] == '/';
    v.push_back(r);
  }
  fclose(f);
  return v;
}

std::mutex g_vmu;
std::map<u64, u64> g_allocs;  // base -> size of what VirtualAlloc made

u64 sh_virtual_alloc(u64 addr, u64 size, u32 type, u32 protect) {
  teb_ensure();
  if (!size || size > (1ull << 40) || addr > ~0ull - size || !(type & (MEM_RESERVE | MEM_COMMIT))) {
    set_last_error(ERR_INVALID_PARAMETER);
    return 0;
  }
  bool ok;
  int prot = prot_from_win(protect, &ok);
  if (!ok) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  u64 len = (size + kPage - 1) & ~(kPage - 1);
  if (!(type & MEM_RESERVE)) {  // commit inside what is reserved
    u64 lo = addr & ~(kPage - 1);
    u64 hi = (addr + size + kPage - 1) & ~(kPage - 1);
    if (!addr || mprotect((void*)lo, hi - lo, prot) != 0) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
    return addr;
  }
  int mprot = (type & MEM_COMMIT) ? prot : PROT_NONE;
  int flags = MAP_PRIVATE | MAP_ANONYMOUS | ((type & MEM_COMMIT) ? 0 : MAP_NORESERVE);
  void* m;
  if (addr) {
    u64 base = addr & ~(kGran - 1);
    len = (addr + size - base + kPage - 1) & ~(kPage - 1);
    m = mmap((void*)base, len, mprot, flags | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != MAP_FAILED && (u64)m != base) { munmap(m, len); m = MAP_FAILED; errno = EEXIST; }
    if (m == MAP_FAILED) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
  } else {
    // 64 KB aligned like Windows: over-map and trim
    u64 total = len + kGran;
    m = mmap(nullptr, total, mprot, flags, -1, 0);
    if (m == MAP_FAILED) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
    u64 raw = (u64)m, al = (raw + kGran - 1) & ~(kGran - 1);
    if (al > raw) munmap((void*)raw, al - raw);
    u64 end = raw + total, mine = al + len;
    if (end > mine) munmap((void*)mine, end - mine);
    m = (void*)al;
  }
  std::lock_guard<std::mutex> g(g_vmu);
  g_allocs[(u64)m] = len;
  return (u64)m;
}

u32 sh_virtual_free(u64 addr, u64 size, u32 type) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_vmu);
  if (type == MEM_RELEASE) {
    auto it = g_allocs.find(addr);
    if (size != 0 || it == g_allocs.end()) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
    munmap((void*)addr, it->second);
    g_allocs.erase(it);
    return 1;
  }
  if (type == MEM_DECOMMIT) {
    // only inside something VirtualAlloc made
    if (size > ~0ull - addr - kPage) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
    u64 lo = addr & ~(kPage - 1), hi = (addr + size + kPage - 1) & ~(kPage - 1);
    for (auto& a : g_allocs)
      if (lo >= a.first && hi <= a.first + a.second && size) {
        void* m = mmap((void*)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
        return m != MAP_FAILED;
      }
  }
  set_last_error(ERR_INVALID_ADDRESS);
  return 0;
}

u32 sh_virtual_protect(u64 addr, u64 size, u32 newp, u32* oldp) {
  teb_ensure();
  if (!oldp) { set_last_error(ERR_NOACCESS); return 0; }
  bool ok;
  int prot = prot_from_win(newp, &ok);
  if (!ok || !size || size > ~0ull - addr - kPage) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  u64 lo = addr & ~(kPage - 1), hi = (addr + size + kPage - 1) & ~(kPage - 1);
  if (hi < lo) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  // the whole range must be mapped; the old protection is that of the first page
  u64 at = lo;
  u32 old = 0;
  bool first = true;
  for (auto& r : read_maps()) {
    if (r.hi <= at) continue;
    if (r.lo > at) break;
    if (first) { old = prot_to_win(r.perms); first = false; }
    at = r.hi;
    if (at >= hi) break;
  }
  if (first || at < hi) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
  if (mprotect((void*)lo, hi - lo, prot) != 0) { set_last_error(ERR_ACCESS_DENIED); return 0; }
  *oldp = old;
  return 1;
}

u64 sh_virtual_query(u64 addr, uint8_t* mbi, u64 len) {
  teb_ensure();
  if (!mbi || len < 0x30) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  if (addr >= 0x7FFFFFFF0000ull) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  u64 page = addr & ~(kPage - 1);
  auto maps = read_maps();
  u64 base = page, alloc = 0, size = 0;
  u32 state = MEM_FREE, prot = 0x01, allocProt = 0, type = 0;
  bool found = false;
  u64 nextStart = 0x7FFFFFFF0000ull;
  for (auto& r : maps) {
    if (page >= r.lo && page < r.hi) {
      found = true;
      alloc = r.lo;
      size = r.hi - page;
      prot = prot_to_win(r.perms);
      allocProt = prot;
      state = MEM_COMMIT;
      type = r.file ? (r.perms[2] == 'x' ? MEM_IMAGE : MEM_MAPPED) : MEM_PRIVATE;
      std::lock_guard<std::mutex> g(g_vmu);
      for (auto& a : g_allocs)
        if (page >= a.first && page < a.first + a.second) {
          alloc = a.first;
          if (r.perms[0] == '-' && r.perms[1] == '-' && r.perms[2] == '-') state = MEM_RESERVE;
        }
      break;
    }
    if (r.lo > page && r.lo < nextStart) nextStart = r.lo;
  }
  if (!found) size = nextStart > page ? nextStart - page : 0;
  memset(mbi, 0, 0x30);
  memcpy(mbi + 0x00, &base, 8);
  memcpy(mbi + 0x08, &alloc, 8);
  memcpy(mbi + 0x10, &allocProt, 4);
  memcpy(mbi + 0x18, &size, 8);
  memcpy(mbi + 0x20, &state, 4);
  memcpy(mbi + 0x24, &prot, 4);
  memcpy(mbi + 0x28, &type, 4);
  return 0x30;
}

void sh_get_system_info(uint8_t* si) {
  memset(si, 0, 0x30);
  uint16_t arch = 9;                       // PROCESSOR_ARCHITECTURE_AMD64
  u32 pg = 4096, nproc = (u32)sysconf(_SC_NPROCESSORS_ONLN), type = 8664, gran = 0x10000;
  u64 minA = 0x10000, maxA = 0x7FFFFFFEFFFFull, mask = nproc >= 64 ? ~0ull : (1ull << nproc) - 1;
  memcpy(si + 0, &arch, 2);
  memcpy(si + 4, &pg, 4);
  memcpy(si + 8, &minA, 8);
  memcpy(si + 0x10, &maxA, 8);
  memcpy(si + 0x18, &mask, 8);
  memcpy(si + 0x20, &nproc, 4);
  memcpy(si + 0x24, &type, 4);
  memcpy(si + 0x28, &gran, 4);
}

// ---- file mappings (named: POSIX shared memory) ----
// A named mapping is a block of POSIX shared memory (shm_open), so a native .so mod that opens "/<name>" and a DLL mod that calls
// CreateFileMappingA(INVALID_HANDLE_VALUE, ..., "Local\\<name>") meet in one block, as two modules of one game do on Windows (the Hyrule HUD
// Suite runtimes agree on HUD placement that way). Unnamed mappings stay a private memfd.
// The name: a leading "Local\" or "Global\" (exactly, case as written) is dropped, no prefix is the same as "Local\", and the shm name is
// "/" + the rest: Local\X, Global\X and X are one block, /X. It is refused with ERROR_INVALID_NAME (123), and nothing is made, when the rest
// is empty, is "." or "..", holds a "/" or a "\", or "/" + rest is longer than NAME_MAX (255). A name is never rewritten into another one.
// A refused name is logged once (a hostile mod cannot flood the log: 32 distinct names, then silence). Mode 0600.
// Create: a name this process holds already is shared as it is (ERROR_ALREADY_EXISTS 183, ERROR_ACCESS_DENIED 5 when the new size is bigger).
// Otherwise shm_open(O_CREAT|O_EXCL) and ftruncate make the block (we created it); if the name exists (a native mod made it, or another
// process) it is opened instead (183), and a block smaller than asked, or not ours (another owner, not a regular file), is ERROR_ACCESS_DENIED.
// A name that disappears between the two opens is tried again, 3 times, then ERROR_NOT_ENOUGH_MEMORY (8) as any other failure.
// refs counts the handles and the views of it. The last one to go frees the mapping and, when we created the block, unlinks the name
// (a later create makes a new zeroed block, no 183); a block we only opened is never unlinked, since its owner still means it. An
// unlink that fails is ignored. While any handle or view is open the name shares the same memory.
// Two things this does not guard against, both for the same user only (mode 0600; another user cannot reach the names): the last release
// unlinks by name, so if another process unlinked and recreated the name while we held our block, we remove the newer block's name; and a
// DLL can name any /dev/shm entry of the same user (e.g. "sem.x", or another program's block), which it then opens or, when it is a
// regular file of ours and big enough, maps. The loader never unlinks a block it did not create.
// A block smaller than asked is looked at again for up to 50 ms (its creator may be between create and ftruncate) before it is refused.
// Left over: a block from an earlier run that crashed (a fixed name, as the Hyrule HUD Suite uses with the pid) is opened with its old contents
// and 183, where Windows would give a fresh one. Accepted: only the creator's last release removes a name, and a crash has none.
// Each handle, each mapping (its descriptor) and each view holds one slot of the cap that files.cpp keeps for file handles and CRT
// streams (slot_reserve / slot_release: 1024 together), so a loop of CreateFileMapping cannot use up descriptors or memory
// without end. A full cap is ERROR_NOT_ENOUGH_MEMORY (8), as a descriptor that cannot be made already is; a new unnamed mapping
// with its handle takes two slots, and each view one more. The slots go back at CloseHandle, UnmapViewOfFile and the last release.
struct Mapping { int fd; u64 size; u64 refs; std::string name; bool created; };   // name: the shm name ("/X"), empty when unnamed
struct View { u64 len; Mapping* m; };
std::mutex g_fmu;
std::map<std::string, Mapping*> g_named;   // shm name -> the mapping this process holds for it
std::set<void*> g_handles;       // valid file-mapping handles
std::map<u64, View> g_views;     // view address -> length and its mapping
std::set<std::string> g_badNames;   // refused names already logged (g_fmu held)
void release(Mapping* m) {   // (g_fmu held)
  if (--m->refs != 0) return;
  if (!m->name.empty()) {
    g_named.erase(m->name);   // the name goes with the last handle and view
    if (m->created) shm_unlink(m->name.c_str());   // only a block we made; a failure is ignored
  }
  close(m->fd); delete m;
  slot_release();   // (the mapping's own slot)
}

// The shm name for a mapping name, or an empty string when the name is refused (ERROR_INVALID_NAME). (g_fmu held: the once-log)
std::string shm_name_of(const std::string& nm) {
  std::string rest = nm;
  if (rest.compare(0, 6, "Local\\") == 0) rest.erase(0, 6);
  else if (rest.compare(0, 7, "Global\\") == 0) rest.erase(0, 7);
  if (!rest.empty() && rest != "." && rest != ".." && rest.find_first_of("/\\") == std::string::npos && rest.size() + 1 <= 255)
    return "/" + rest;
  if (g_badNames.size() < 32 && g_badNames.insert(nm).second) {
    std::string shown;
    for (size_t i = 0; i < nm.size() && i < 64; i++) shown += (nm[i] >= 0x20 && nm[i] < 0x7f) ? nm[i] : '?';
    if (nm.size() > 64) shown += "...";
    NoteToLog(("CreateFileMappingA: the name \"" + shown + "\" is refused (an empty or dot name, a / or \\ in it, or longer than 255 characters)").c_str());
  }
  return "";
}

// Make or open the block "name" (a shm name) for a mapping of at least `size` bytes. Returns the descriptor, or -1 with `err` set;
// `created` tells whether we made it, `actual` is its size.
int shm_get(const std::string& name, u64 size, bool& created, u64& actual, u32& err) {
  for (int attempt = 0; attempt < 3; attempt++) {
    int fd = shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
      if (ftruncate(fd, (off_t)size) != 0) { close(fd); shm_unlink(name.c_str()); err = ERR_NOT_ENOUGH_MEMORY; return -1; }
      created = true; actual = size;
      return fd;
    }
    if (errno != EEXIST) { err = ERR_NOT_ENOUGH_MEMORY; return -1; }
    fd = shm_open(name.c_str(), O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) {
      if (errno == ENOENT) continue;   // it went away between the two opens
      err = ERR_NOT_ENOUGH_MEMORY; return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); err = ERR_NOT_ENOUGH_MEMORY; return -1; }
    if (!S_ISREG(st.st_mode) || st.st_uid != geteuid()) { close(fd); err = ERR_ACCESS_DENIED; return -1; }
    // Smaller than asked: its creator may be between shm_open(O_CREAT) and ftruncate (a native mod does both, one after the other), so look
    // again for up to 50 ms (50 x 1 ms) before taking it for a block that is too small. g_fmu is held meanwhile; the bound is small and
    // only another mapping call of a mod is held up by it, once, in the rare case of that race.
    for (int wait = 0; wait < 50 && (u64)st.st_size < size; wait++) {
      usleep(1000);
      if (fstat(fd, &st) != 0) { close(fd); err = ERR_NOT_ENOUGH_MEMORY; return -1; }
    }
    if ((u64)st.st_size < size) { close(fd); err = ERR_ACCESS_DENIED; return -1; }
    created = false; actual = (u64)st.st_size > (1ull << 32) ? (1ull << 32) : (u64)st.st_size;
    return fd;
  }
  err = ERR_NOT_ENOUGH_MEMORY;
  return -1;
}

u64 sh_create_file_mapping(u64 hFile, void*, u32 protect, u32 hi, u32 lo, const char* name) {
  teb_ensure();
  if (hFile != (u64)-1 || (protect & 0xff) != 4) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  u64 size = ((u64)hi << 32) | lo;
  if (!size || size > (1ull << 32)) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  std::lock_guard<std::mutex> g(g_fmu);
  Mapping* m = nullptr;
  bool existed = false;
  std::string nm;
  if (name && *name) {
    nm = shm_name_of(name);
    if (nm.empty()) { set_last_error(ERR_INVALID_NAME); return 0; }
    auto it = g_named.find(nm);
    if (it != g_named.end()) { m = it->second; existed = true; }
  }
  if (m && m->size < size) { set_last_error(ERR_ACCESS_DENIED); return 0; }
  if (!slot_reserve()) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }   // (the handle's slot)
  if (!m) {
    int fd = -1; bool created = false; u64 actual = size; u32 err = ERR_NOT_ENOUGH_MEMORY;
    if (slot_reserve()) {   // (the mapping's slot)
      if (nm.empty()) {
        fd = memfd_create("hsml-map", MFD_CLOEXEC);
        if (fd >= 0 && ftruncate(fd, (off_t)size) != 0) { close(fd); fd = -1; }
      } else {
        fd = shm_get(nm, size, created, actual, err);
        existed = fd >= 0 && !created;
      }
      if (fd < 0) slot_release();
    }
    if (fd < 0) {
      slot_release();   // (the handle's)
      set_last_error(err);
      return 0;
    }
    m = new Mapping{fd, actual, 0, nm, created};
    if (!nm.empty()) g_named[nm] = m;
  }
  m->refs++;
  // a handle is a heap pointer to the mapping pointer
  Mapping** h = new Mapping*(m);
  g_handles.insert(h);
  set_last_error(existed ? ERR_ALREADY_EXISTS : 0);
  return (u64)h;
}

u64 sh_map_view(void* h, u32 access, u32 offHi, u32 offLo, u64 bytes) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_fmu);
  if (!g_handles.count(h)) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  Mapping* m = *(Mapping**)h;
  u64 off = ((u64)offHi << 32) | offLo;
  if (off % kGran || off >= m->size) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  if (!bytes) bytes = m->size - off;
  if (off + bytes > m->size) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  int prot = PROT_READ | ((access & 2) ? PROT_WRITE : 0);
  if (!slot_reserve()) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }   // (the view's slot)
  void* v = mmap(nullptr, bytes, prot, MAP_SHARED, m->fd, (off_t)off);
  if (v == MAP_FAILED) { slot_release(); set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
  m->refs++;
  g_views[(u64)v] = View{bytes, m};
  return (u64)v;
}

u32 sh_unmap_view(u64 addr) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_fmu);
  auto it = g_views.find(addr);
  if (it == g_views.end()) { set_last_error(ERR_INVALID_ADDRESS); return 0; }
  munmap((void*)addr, it->second.len);
  Mapping* m = it->second.m;
  g_views.erase(it);
  release(m);
  slot_release();   // (the view's)
  return 1;
}

u32 sh_close_handle(void* h) {
  u64 caller = take_caller();   // (first)
  teb_ensure();
  { u32 ok; if (file_close_handle(h, ok, caller)) return ok; }   // a file of files.cpp
  { u32 ok; if (thr_close_handle(h, ok)) return ok; }            // a thread, event, semaphore or process of threads.cpp
  std::lock_guard<std::mutex> g(g_fmu);
  auto it = g_handles.find(h);
  if (it == g_handles.end()) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  g_handles.erase(it);
  Mapping* m = *(Mapping**)h;
  delete (Mapping**)h;
  release(m);
  slot_release();   // (the handle's)
  return 1;
}

// ---- misc KERNEL32 ----
void sh_sleep(u32 ms) {
  timespec ts{(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}
u64 sh_get_current_process() { return (u64)-1; }
u32 sh_get_current_process_id() { return (u32)getpid(); }
u32 sh_get_last_error() { return get_last_error(); }
u32 sh_flush_icache(u64, void*, u64) { return 1; }

// The system DLLs a mod may ask for by name: an opaque handle, good for GetProcAddress (which then searches the shim table of
// that family) and for nothing else. The address of a static byte per family is the handle.
char g_sysHandle[3];   // (CRT, K32, BCR only: USER32 and SHELL32 are not answered to GetModuleHandle)
bool ieq_ext(const char* a, const char* b) { return strcasecmp(a, b) == 0; }
// The family of a module name, with or without ".dll"; -1: not a system DLL we answer for.
int sys_family(std::string n) {
  if (n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".dll") == 0) n.resize(n.size() - 4);
  if (ieq_ext(n.c_str(), "kernel32") || ieq_ext(n.c_str(), "kernelbase")) return K32;
  if (ieq_ext(n.c_str(), "ucrtbase") || ieq_ext(n.c_str(), "msvcrt") ||
      (n.size() > 15 && strncasecmp(n.c_str(), "api-ms-win-crt-", 15) == 0)) return CRT;
  if (ieq_ext(n.c_str(), "bcrypt")) return BCR;
  return -1;
}
u64 module_handle(const std::string& n) {
  if (n.size() > 4096) { set_last_error(ERR_MOD_NOT_FOUND); return 0; }
  uint64_t base;
  if (ModuleByName(n.c_str(), base)) return base;
  int fam = sys_family(n);
  if (fam >= 0) return (u64)&g_sysHandle[fam];
  set_last_error(ERR_MOD_NOT_FOUND);
  return 0;
}
u64 sh_get_module_handle_w(const uint16_t* name) {
  teb_ensure();
  if (!name) {
    // The game's main module: there is no Windows exe, so answer with the stand-in header (fake_main_image).
    // Mods that read it to verify the game build then refuse themselves instead of faulting.
    return fake_main_image();
  }
  size_t n = 0;
  while (n <= 4096 && name[n]) n++;
  if (n > 4096) { set_last_error(ERR_MOD_NOT_FOUND); return 0; }
  try { return module_handle(utf16_to_utf8(name, n)); } catch (...) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
}
u64 sh_get_module_handle_a(const char* name) {
  teb_ensure();
  if (!name) return fake_main_image();
  try { return module_handle(std::string(name, strnlen(name, 4097))); } catch (...) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
}

// GetModuleHandleExW(flags, name_or_address, out): flags 4 (FROM_ADDRESS) looks the module up by an address inside its image; else
// by name, as GetModuleHandleW. HSML keeps no reference counts (a module lives until HSML unloads it), so PIN (1) and
// UNCHANGED_REFCOUNT (2) are accepted and change nothing. Failure zeroes *out and sets the last error (ERROR_MOD_NOT_FOUND;
// ERROR_INVALID_PARAMETER for a null out or unknown flag bits).
u32 sh_get_module_handle_ex_w(u32 flags, const void* what, u64* out) {
  teb_ensure();
  if (!out || (flags & ~7u) || ((flags & 1) && (flags & 2))) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  *out = 0;
  if (flags & 4) {
    char path[4096]; uint64_t base = 0;
    if (!ModuleOf(what, path, sizeof path, &base)) { set_last_error(ERR_MOD_NOT_FOUND); return 0; }
    *out = base;
    return 1;
  }
  u64 h = sh_get_module_handle_w(static_cast<const uint16_t*>(what));
  if (!h) return 0;
  *out = h;
  return 1;
}
// DisableThreadLibraryCalls(h): TRUE; the DLL gets no more DllMain thread notifications (its TLS callbacks still run). An image
// HSML does not know is FALSE with ERROR_INVALID_HANDLE.
u32 sh_disable_thread_library_calls(u64 h) {
  teb_ensure();
  if (tls_disable_thread_calls(h)) return 1;
  if (h != fake_main_image() && ModuleLoaded(h)) return 1;   // (a module that has no thread notifications to turn off)
  set_last_error(ERR_INVALID_HANDLE);
  return 0;
}
// FreeLibrary(h): TRUE for a module HSML knows (a loaded DLL, or a system handle). HSML owns the lifetimes, so nothing is
// unloaded (as with a pinned module); anything else is FALSE with ERROR_INVALID_HANDLE.
u32 sh_free_library(u64 h) {
  teb_ensure();
  for (int fam = 0; fam < 3; fam++) if (h == (u64)&g_sysHandle[fam]) return 1;
  if (h != fake_main_image() && ModuleLoaded(h)) return 1;
  set_last_error(ERR_INVALID_HANDLE);
  return 0;
}
// GetActiveProcessorCount(group): group 0 or ALL_PROCESSOR_GROUPS (0xFFFF) is the number of online processors; another group has
// none (0, ERROR_INVALID_PARAMETER).
u32 sh_get_active_processor_count(uint16_t group) {
  if (group != 0 && group != 0xFFFF) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  long n = sysconf(_SC_NPROCESSORS_ONLN);
  return n < 1 ? 1 : (u32)n;
}

struct Entry;
const void* find_system_fn(int fam, const char* name);
// GetProcAddress: a loaded DLL's export table, or the shim of a system DLL handle. An ordinal (a value below 64 KiB), the main
// image and a name that is not there are ERROR_PROC_NOT_FOUND; a handle that is none of ours is ERROR_MOD_NOT_FOUND.
u64 sh_get_proc_address(u64 mod, const char* name) {
  teb_ensure();
  if (!name || (u64)name < 0x10000) { set_last_error(ERR_PROC_NOT_FOUND); return 0; }
  size_t n = strnlen(name, 513);
  if (n > 512) { set_last_error(ERR_PROC_NOT_FOUND); return 0; }
  for (int fam = 0; fam < 3; fam++)
    if (mod == (u64)&g_sysHandle[fam]) {
      // The unwind entry points are bound for imports by unwind_raw (not in the tables): hand out the same addresses here.
      const void* t = fam == 1 ? unwind_raw(name) : nullptr;
      if (!t) t = find_system_fn(fam, name);
      if (!t) { set_last_error(ERR_PROC_NOT_FOUND); return 0; }
      return (u64)t;
    }
  if (mod == fake_main_image()) { set_last_error(ERR_PROC_NOT_FOUND); return 0; }
  if (!ModuleLoaded(mod)) { set_last_error(ERR_MOD_NOT_FOUND); return 0; }
  uint64_t addr;
  if (!ModuleExport(mod, name, addr)) { set_last_error(ERR_PROC_NOT_FOUND); return 0; }
  return addr;
}

// ---- condition variables (CONDITION_VARIABLE: a sequence number in the first word) over SRW locks ----
long futex_timed(std::atomic<u32>* a, u32 val, const timespec* rel) {
  return syscall(SYS_futex, (u32*)a, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, val, rel, nullptr, 0);
}
void sh_cv_init_unused() {}
u32 sh_sleep_cv_srw(std::atomic<u32>* cv, Srw* lock, u32 ms, u32 flags) {
  teb_ensure();
  if (!cv || !lock) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  bool shared = flags & 1;   // CONDITION_VARIABLE_LOCKMODE_SHARED
  u32 seq = cv->load();
  if (shared) sh_srw_rel_s(lock); else sh_srw_rel_x(lock);
  bool timedOut = false;
  timespec dl{}, now{};
  if (ms != 0xFFFFFFFFu) {
    clock_gettime(CLOCK_MONOTONIC, &dl);
    dl.tv_sec += ms / 1000; dl.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
  }
  while (cv->load() == seq) {   // (a wake changes the sequence; a spurious return just waits again)
    if (ms == 0xFFFFFFFFu) { futex_timed(cv, seq, nullptr); continue; }
    clock_gettime(CLOCK_MONOTONIC, &now);
    long long left = ((long long)dl.tv_sec - now.tv_sec) * 1000000000LL + (dl.tv_nsec - now.tv_nsec);
    if (left <= 0) { timedOut = true; break; }
    timespec rel{(time_t)(left / 1000000000LL), (long)(left % 1000000000LL)};
    futex_timed(cv, seq, &rel);
  }
  if (shared) sh_srw_acq_s(lock); else sh_srw_acq_x(lock);
  if (timedOut) { set_last_error(ERR_TIMEOUT); return 0; }
  return 1;
}
void sh_wake_cv(std::atomic<u32>* cv) { if (!cv) return; cv->fetch_add(1); futex(cv, FUTEX_WAKE, 1); }
void sh_wake_all_cv(std::atomic<u32>* cv) { if (!cv) return; cv->fetch_add(1); futex(cv, FUTEX_WAKE, INT_MAX); }
u32 sh_switch_to_thread() { sched_yield(); return 1; }

u32 sh_read_process_memory(u64 proc, u64 addr, void* buf, u64 n, u64* got) {
  teb_ensure();
  if (got) *got = 0;
  if (proc != (u64)-1) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (!n) return 1;
  if (n > (u64)SSIZE_MAX || addr > ~0ull - n) { set_last_error(ERR_NOACCESS); return 0; }
  iovec l{buf, (size_t)n}, r{(void*)addr, (size_t)n};
  ssize_t k = process_vm_readv(getpid(), &l, 1, &r, 1, 0);
  if (k < 0) { set_last_error(ERR_NOACCESS); return 0; }
  if (got) *got = (u64)k;
  if ((u64)k != n) { set_last_error(ERR_PARTIAL_COPY); return 0; }
  return 1;
}

u64 sh_get_tick_count64() {
  timespec ts;
  clock_gettime(CLOCK_BOOTTIME, &ts);
  return (u64)ts.tv_sec * 1000 + (u64)ts.tv_nsec / 1000000;
}

// Own process only. process_vm_writev honours page protections, so a write into
// code or read-only data falls back to /proc/self/mem, which does not.
u32 sh_write_process_memory(u64 proc, u64 addr, const void* buf, u64 n, u64* written) {
  teb_ensure();
  if (written) *written = 0;
  if (proc != (u64)-1) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (!n) return 1;
  if (n > (u64)SSIZE_MAX || addr > ~0ull - n) { set_last_error(ERR_NOACCESS); return 0; }
  u64 done = 0;
  iovec l{const_cast<void*>(buf), (size_t)n}, r{(void*)addr, (size_t)n};
  ssize_t k = process_vm_writev(getpid(), &l, 1, &r, 1, 0);
  if (k > 0) done = (u64)k;
  if (done < n) {
    int fd = open("/proc/self/mem", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
      ssize_t w = pwrite64(fd, (const uint8_t*)buf + done, (size_t)(n - done), (off64_t)(addr + done));
      if (w > 0) done += (u64)w;
      close(fd);
    }
  }
  if (done) __builtin___clear_cache((char*)addr, (char*)addr + done);
  if (written) *written = done;
  if (done == n) return 1;
  set_last_error(done ? ERR_PARTIAL_COPY : ERR_NOACCESS);
  return 0;
}

// ---- onexit tables (the UCRT's _onexit_table_t is {first, last, end}) ----
struct OnexitTable { void** first; void** last; void** end; };
std::mutex g_onexit_mu;

u32 sh_initialize_onexit_table(OnexitTable* t) {
  if (!t) return (u32)-1;
  t->first = t->last = t->end = nullptr;
  return 0;
}

u32 sh_register_onexit_function(OnexitTable* t, void* fn) {
  if (!t) return (u32)-1;
  std::lock_guard<std::mutex> g(g_onexit_mu);
  if (t->last == t->end) {
    size_t n = (size_t)(t->last - t->first);
    if (n > (SIZE_MAX / 2) / sizeof(void*)) return (u32)-1;   // (a table the DLL has damaged: no overflow in the growth)
    size_t cap = n ? n * 2 : 16;
    void** p = static_cast<void**>(realloc(t->first, cap * sizeof(void*)));
    if (!p) return (u32)-1;
    t->first = p;
    t->last = p + n;
    t->end = p + cap;
  }
  *t->last++ = fn;
  return 0;
}

u32 sh_execute_onexit_table(OnexitTable* t) {
  if (!t) return (u32)-1;
  void** first;
  void** last;
  {
    std::lock_guard<std::mutex> g(g_onexit_mu);
    first = t->first;
    last = t->last;
    t->first = t->last = t->end = nullptr;  // an entry that registers another sees an empty table
  }
  while (last > first) {
    void* fn = *--last;
    if (fn) win_call(fn, nullptr, 0);
  }
  free(first);
  return 0;
}

void sh_exit(int code) { _exit(code); }
// ---- RtlLookupFunctionEntry: the host function of the game ELF that contains an address ----
// The sized STT_FUNC symbols of /proc/self/exe, read once (the file is untrusted input: funcsyms.cpp range-checks it).
// ImageBase is the exe's load bias, so Begin/End are RVAs of the function; the RVAs must fit 32 bits, as on Windows.
struct HostFuncs {
  FuncSyms syms;
  uint64_t bias = 0;
  bool ok = false;
};
const HostFuncs& host_funcs() {
  static HostFuncs h;
  static std::once_flag once;
  std::call_once(once, [] {
    dl_iterate_phdr(
        [](dl_phdr_info* i, size_t, void* d) {
          *static_cast<uint64_t*>(d) = i->dlpi_addr;   // the first entry is the main program
          return 1;
        },
        &h.bias);
    std::string err;
    h.ok = h.syms.LoadFile("/proc/self/exe", err);
    // Said once (this runs once): every lookup answers "no function" from now on, and the log says why.
    if (!h.ok) NoteToLog(("RtlLookupFunctionEntry: the game's symbol table cannot be read (" + err + "), so every lookup answers no function").c_str());
  });
  return h;
}

u64 sh_rtl_lookup_function_entry(u64 pc, u64* imageBase, void*) {
  {  // an address inside a loaded DLL answers from that DLL's .pdata (unwind.cpp); everything else is the game ELF's
    u64 rf = 0;
    if (unwind_lookup(pc, imageBase, &rf)) return rf;
  }
  struct Rf { uint32_t begin, end, unwind; };   // RUNTIME_FUNCTION
  static std::mutex rfMu;
  static std::map<uint32_t, Rf> rfs;   // one entry per function, never erased (nodes keep their address), at most one per symbol
  const HostFuncs& h = host_funcs();
  uint64_t b = 0, sz = 0;
  if (h.ok && pc >= h.bias && h.syms.Find(pc - h.bias, b, sz) && b <= 0xffffffffull && sz <= 0xffffffffull - b) {
    if (imageBase) *imageBase = h.bias;
    // UnwindData 0 is a placeholder: the unwinder (unwind.cpp) never walks a
    // frame outside the DLL images, so nothing reads it. As on Windows the entry
    // is stable: a caller may keep the pointers of several lookups.
    std::lock_guard<std::mutex> g(rfMu);
    Rf& r = rfs[(uint32_t)b];
    r = Rf{(uint32_t)b, (uint32_t)(b + sz), 0};
    return (u64)&r;
  }
  if (imageBase) *imageBase = 0;
  return 0;
}

// ---- bcrypt ----
u32 sh_bcrypt_hash(u64 alg, const void* secret, u32 secretLen, const uint8_t* in, u32 inLen, uint8_t* out, u32 outLen) {
  if (alg != 0x41) {  // only BCRYPT_SHA256_ALG_HANDLE is a pseudo handle we know
    bool known = alg == 0x21 || alg == 0x31 || alg == 0x51 || alg == 0x61 || alg == 0x11 || alg == 0x81 || alg == 0x91;
    return known ? 0xC00000BBu : 0xC0000008u;  // STATUS_NOT_SUPPORTED / STATUS_INVALID_HANDLE
  }
  if (secret || secretLen) return 0xC00000BBu;  // HMAC: not supported
  if (!out || outLen != 32 || (!in && inLen)) return 0xC000000Du;  // STATUS_INVALID_PARAMETER
  sha256(in, inLen, out);
  return 0;
}

u32 sh_set_last_error(u32 e) { set_last_error(e); return 0; }   // (void on Windows: rax is not read)

// ---- table ----
struct Entry { const char* name; const void* fn; Cls cls; void* thunk; };
#define E(c, n, f) {n, reinterpret_cast<const void*>(f), c, nullptr}

Entry g_table[] = {
    E(CRT, "getenv", static_cast<char* (*)(const char*)>(&getenv)),
    E(CRT, "calloc", static_cast<void* (*)(size_t, size_t)>(&calloc)),
    E(CRT, "free", static_cast<void (*)(void*)>(&free)),
    E(CRT, "malloc", static_cast<void* (*)(size_t)>(&malloc)),
    E(CRT, "realloc", static_cast<void* (*)(void*, size_t)>(&realloc)),
    E(CRT, "memchr", static_cast<void* (*)(void*, int, size_t)>(&memchr)),
    E(CRT, "memcmp", static_cast<int (*)(const void*, const void*, size_t)>(&memcmp)),
    E(CRT, "memcpy", static_cast<void* (*)(void*, const void*, size_t)>(&memcpy)),
    E(CRT, "memmove", static_cast<void* (*)(void*, const void*, size_t)>(&memmove)),
    E(CRT, "memset", static_cast<void* (*)(void*, int, size_t)>(&memset)),
    E(CRT, "strrchr", static_cast<char* (*)(char*, int)>(&strrchr)),
    E(CRT, "strcmp", static_cast<int (*)(const char*, const char*)>(&strcmp)),
    E(CRT, "strncmp", static_cast<int (*)(const char*, const char*, size_t)>(&strncmp)),
    E(CRT, "strcspn", static_cast<size_t (*)(const char*, const char*)>(&strcspn)),
    E(CRT, "_initialize_onexit_table", &sh_initialize_onexit_table),
    E(CRT, "_register_onexit_function", &sh_register_onexit_function),
    E(CRT, "_execute_onexit_table", &sh_execute_onexit_table),
    E(CRT, "_exit", &sh_exit),
    E(CRT, "fopen", &sh_fopen),
    E(CRT, "_fseeki64", &sh_fseeki64),
    E(CRT, "_ftelli64", &sh_ftelli64),
    E(CRT, "fclose", &sh_fclose),
    E(CRT, "fread", &sh_fread),
    E(CRT, "fwrite", &sh_fwrite),
    E(CRT, "fgets", &sh_fgets),
    E(CRT, "strlen", static_cast<size_t (*)(const char*)>(&strlen)),
    E(CRT, "_stricmp", &sh_stricmp),
    E(CRT, "abort", &sh_abort),
    E(CRT, "_initterm", &sh_initterm),
    E(CRT, "_initterm_e", &sh_initterm_e),
    E(CRT, "__acrt_iob_func", &sh_iob_func),
    E(CRT, "__stdio_common_vfprintf", &sh_vfprintf),
    E(CRT, "__stdio_common_vsprintf", &sh_vsprintf),
    E(CRT, "__stdio_common_vswprintf", &sh_vswprintf),
    E(K32, "InitializeSRWLock", &sh_srw_init),
    E(K32, "AcquireSRWLockExclusive", &sh_srw_acq_x),
    E(K32, "ReleaseSRWLockExclusive", &sh_srw_rel_x),
    E(K32, "TryAcquireSRWLockExclusive", &sh_srw_try_x),
    E(K32, "AcquireSRWLockShared", &sh_srw_acq_s),
    E(K32, "ReleaseSRWLockShared", &sh_srw_rel_s),
    E(K32, "TryAcquireSRWLockShared", &sh_srw_try_s),
    E(K32, "InitializeCriticalSection", &sh_cs_init),
    E(K32, "InitializeCriticalSectionEx", &sh_cs_init_ex),
    E(K32, "EnterCriticalSection", &sh_cs_enter),
    E(K32, "LeaveCriticalSection", &sh_cs_leave),
    E(K32, "TryEnterCriticalSection", &cs_try),
    E(K32, "DeleteCriticalSection", &sh_cs_delete),
    E(K32, "TlsAlloc", &sh_tls_alloc),
    E(K32, "TlsFree", &sh_tls_free),
    E(K32, "TlsGetValue", &sh_tls_get),
    E(K32, "TlsSetValue", &sh_tls_set),
    E(K32, "VirtualAlloc", &sh_virtual_alloc),
    E(K32, "VirtualFree", &sh_virtual_free),
    E(K32, "VirtualProtect", &sh_virtual_protect),
    E(K32, "VirtualQuery", &sh_virtual_query),
    E(K32, "GetSystemInfo", &sh_get_system_info),
    E(K32, "CreateFileMappingA", &sh_create_file_mapping),
    E(K32, "MapViewOfFile", &sh_map_view),
    E(K32, "UnmapViewOfFile", &sh_unmap_view),
    E(K32, "CloseHandle", &sh_close_handle),
    E(K32, "CreateFileW", &sh_create_file_w),
    E(K32, "CreateFileA", &sh_create_file_a),
    E(K32, "ReadFile", &sh_read_file),
    E(K32, "WriteFile", &sh_write_file),
    E(K32, "FindFirstFileW", &sh_find_first_file_w),
    E(K32, "FindFirstFileA", &sh_find_first_file_a),
    E(K32, "FindNextFileW", &sh_find_next_file_w),
    E(K32, "FindNextFileA", &sh_find_next_file_a),
    E(K32, "FindClose", &sh_find_close),
    E(K32, "GetFileAttributesW", &sh_get_file_attributes_w),
    E(K32, "GetFileAttributesA", &sh_get_file_attributes_a),
    E(K32, "Sleep", &sh_sleep),
    E(K32, "GetCurrentProcess", &sh_get_current_process),
    E(K32, "GetCurrentProcessId", &sh_get_current_process_id),
    E(K32, "GetLastError", &sh_get_last_error),
    E(K32, "SetLastError", &sh_set_last_error),
    E(K32, "FlushInstructionCache", &sh_flush_icache),
    E(K32, "GetModuleHandleW", &sh_get_module_handle_w),
    E(K32, "GetModuleHandleA", &sh_get_module_handle_a),
    E(K32, "GetModuleHandleExW", &sh_get_module_handle_ex_w),
    E(K32, "FreeLibrary", &sh_free_library),
    E(K32, "DisableThreadLibraryCalls", &sh_disable_thread_library_calls),
    E(K32, "GetActiveProcessorCount", &sh_get_active_processor_count),
    E(K32, "GetProcAddress", &sh_get_proc_address),
    E(K32, "SleepConditionVariableSRW", &sh_sleep_cv_srw),
    E(K32, "WakeConditionVariable", &sh_wake_cv),
    E(K32, "WakeAllConditionVariable", &sh_wake_all_cv),
    E(K32, "SwitchToThread", &sh_switch_to_thread),
    E(CRT, "__stdio_common_vfwprintf", &sh_vfwprintf),
    E(CRT, "fflush", &sh_fflush),
    E(CRT, "fputc", &sh_fputc),
    E(CRT, "fputs", &sh_fputs),
    E(CRT, "fseek", &sh_fseek),
    E(CRT, "ftell", &sh_ftell),
    E(CRT, "_lock_file", &sh_lock_file),
    E(CRT, "_unlock_file", &sh_unlock_file),
    E(CRT, "_wfopen", &sh_wfopen),
    E(CRT, "fputwc", &sh_fputwc),
    E(K32, "ReadProcessMemory", &sh_read_process_memory),
    E(K32, "WriteProcessMemory", &sh_write_process_memory),
    E(K32, "GetTickCount64", &sh_get_tick_count64),
    E(K32, "RtlLookupFunctionEntry", &sh_rtl_lookup_function_entry),
    E(K32, "RtlVirtualUnwind", &sh_rtl_virtual_unwind),
    E(K32, "RtlPcToFileHeader", &sh_rtl_pc_to_file_header),
    E(BCR, "BCryptHash", &sh_bcrypt_hash),
};

// A thunk for a table row (made on first use; the caller holds g_thunkMu).
std::mutex g_thunkMu;
void* thunk_of(const void* fn, void*& slot) {
  if (!slot) slot = make_win_thunk(fn);
  return slot;
}
void* resolve_named(Cls cls, const std::string& name, bool& bridgeFail) {
  std::lock_guard<std::mutex> g(g_thunkMu);
  void* r = nullptr; bool found = false;
  for (Entry& e : g_table)
    if (e.cls == cls && name == e.name) { r = thunk_of(e.fn, e.thunk); found = true; break; }
  if (!found) {
    size_t n; RtEntry* t = rt_table(n);
    for (size_t i = 0; i < n; i++)
      if (t[i].cls == cls && name == t[i].name) { r = thunk_of(t[i].fn, t[i].thunk); found = true; break; }
  }
  if (!found) {
    size_t n; RtEntry* t = thr_table(n);
    for (size_t i = 0; i < n; i++)
      if (t[i].cls == cls && name == t[i].name) { r = thunk_of(t[i].fn, t[i].thunk); found = true; break; }
  }
  if (!found) {
    size_t n; RtEntry* t = clip_table(n);
    for (size_t i = 0; i < n; i++)
      if (t[i].cls == cls && name == t[i].name) { r = thunk_of(t[i].fn, t[i].thunk); found = true; break; }
  }
  if (found && !r) bridgeFail = true;
  return r;
}
const void* find_system_fn(int fam, const char* name) {
  bool fail = false;
  return resolve_named((Cls)fam, name, fail);
}

}  // namespace

void* Resolve(const Import& imp, bool& bridgeFail) {
  bridgeFail = false;
  if (imp.byOrdinal) return nullptr;
  const std::string& dll = imp.dll;
  Cls cls;
  if (dll.size() > 15 && strncasecmp(dll.c_str(), "api-ms-win-crt-", 15) == 0) cls = CRT;
  else if (strcasecmp(dll.c_str(), "KERNEL32.dll") == 0) cls = K32;
  else if (strcasecmp(dll.c_str(), "bcrypt.dll") == 0) cls = BCR;
  else if (strcasecmp(dll.c_str(), "USER32.dll") == 0) cls = USR;
  else if (strcasecmp(dll.c_str(), "SHELL32.dll") == 0) cls = SHL;
  else return nullptr;
  if (cls == K32)   // the four that run on the Windows stack and need their own entry code (unwind.cpp)
    if (void* r = unwind_raw(imp.name.c_str())) return r;
  if (cls == CRT)   // setjmp and longjmp keep rsi, rdi and xmm6-15 as the caller left them (unwind.cpp)
    if (void* r = setjmp_raw(imp.name.c_str())) return r;
  return resolve_named(cls, imp.name, bridgeFail);
}

}  // namespace pe

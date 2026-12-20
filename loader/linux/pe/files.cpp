// HSML core, Linux: the file calls (files.hpp). Handles are made-up numbers (never reused), not descriptors: the DLL
// cannot learn or guess a descriptor of the game, and a handle that is closed, or never was one of ours, is refused with
// ERROR_INVALID_HANDLE instead of touching another descriptor.
#include "files.hpp"

#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "pe.hpp"
#include "rt.hpp"
#include "shims.hpp"
#include "winabi.hpp"
#include "winfs.hpp"

namespace pe {
namespace {

typedef uint64_t u64;
typedef uint32_t u32;

constexpr u64 kInvalidHandle = ~0ull;
constexpr u32 kInvalidAttributes = 0xFFFFFFFFu;
constexpr u32 ERR_FILE_NOT_FOUND = 2, ERR_PATH_NOT_FOUND = 3, ERR_TOO_MANY_OPEN = 4, ERR_ACCESS_DENIED = 5,
              ERR_INVALID_HANDLE = 6, ERR_FILE_EXISTS = 80, ERR_INVALID_PARAMETER = 87, ERR_DISK_FULL = 112,
              ERR_INVALID_NAME = 123, ERR_NO_MORE_FILES = 18, ERR_ALREADY_EXISTS = 183, ERR_NAME_TOO_LONG = 206,
              ERR_NOACCESS = 998, ERR_NOT_ENOUGH_MEMORY = 8;
constexpr size_t kMaxHandles = 1024, kMaxFound = 65536, kMaxWide = 32768;
constexpr size_t kMaxFoundTotal = 1u << 20;   // the entries all open Find handles may hold together (each keeps its snapshot)

#ifdef HSML_PE_TEST
// Test build only (build.sh test-pe compiles it in; the shipped core never has it): switches read from the environment that
// make the races and the limits of this file reproducible. Each is inert without its variable.
//   HSML_PE_TEST_SWAP_TARGET=<path>  just before open() of a file named swap*, that path becomes a symlink to <path>
//   HSML_PE_TEST_FIND_BUDGET=<n>     the total entry budget of the Find handles
//   HSML_PE_TEST_CLOSE_IN_READ=1     ReadFile of exactly 99 bytes has its handle closed by CloseHandle in the middle of the call
void test_before_open(const std::string& host) {
  const char* t = getenv("HSML_PE_TEST_SWAP_TARGET");
  size_t k = host.rfind('/');
  if (!t || k == std::string::npos || host.compare(k + 1, 4, "swap") != 0) return;
  // swapnew*: the link dangles (a file that is not there yet), so an open that creates would create it out there
  std::string to = host.compare(k + 1, 7, "swapnew") == 0 ? std::string(t) + ".created" : std::string(t);
  if (unlink(host.c_str()) != 0) rmdir(host.c_str());   // (a file, or an empty folder)
  if (symlink(to.c_str(), host.c_str()) != 0) {}
}
size_t find_budget() { const char* e = getenv("HSML_PE_TEST_FIND_BUDGET"); return e ? (size_t)strtoul(e, nullptr, 10) : kMaxFoundTotal; }
bool test_close_in_read(u32 n) { return n == 99 && getenv("HSML_PE_TEST_CLOSE_IN_READ"); }
#else
inline void test_before_open(const std::string&) {}
inline size_t find_budget() { return kMaxFoundTotal; }
inline bool test_close_in_read(u32) { return false; }
#endif

// ---- logging: a refusal is said in hsml.log (a mod probing the file system should be visible), the first few times ----
void say_refusal(const char* api, const std::string& path, const char* why) {
  static std::mutex mu;
  static int n = 0;
  std::lock_guard<std::mutex> g(mu);
  if (n > 16) return;
  std::string shown;
  for (unsigned char c : path) { if (shown.size() >= 160) { shown += "..."; break; } shown += (c >= 0x20 && c < 0x7f) ? (char)c : '?'; }
  std::string line = std::string(api) + " refused \"" + shown + "\": " + why;
  if (++n > 16) line = "further refused file accesses are not logged";
  NoteToLog(line.c_str());
}

// ---- UTF-16 <-> UTF-8 ----
// A NUL-ended wide string to UTF-8. 0: ok; 1: too long (no NUL in kMaxWide units); 2: not valid UTF-16 (a lone surrogate).
int wide_to_utf8(const uint16_t* w, std::string& out) {
  out.clear();
  for (size_t i = 0; w[i]; i++) {
    if (i >= kMaxWide) return 1;
    u32 c = w[i];
    if (c >= 0xD800 && c < 0xDC00) {
      if (!w[i + 1] || w[i + 1] < 0xDC00 || w[i + 1] > 0xDFFF) return 2;
      c = 0x10000 + ((c - 0xD800) << 10) + (w[i + 1] - 0xDC00);
      i++;
    } else if (c >= 0xDC00 && c < 0xE000) return 2;
    if (c < 0x80) out += (char)c;
    else if (c < 0x800) { out += (char)(0xC0 | c >> 6); out += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += (char)(0xE0 | c >> 12); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
    else { out += (char)(0xF0 | c >> 18); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
  }
  return 0;
}
// UTF-8 to UTF-16, strictly (no overlong forms, no surrogates, nothing above U+10FFFF). False: not valid UTF-8.
bool utf8_to_wide(const std::string& s, std::vector<uint16_t>& out) {
  out.clear();
  for (size_t i = 0; i < s.size();) {
    unsigned char b = s[i];
    u32 c; size_t n;
    if (b < 0x80) { c = b; n = 1; }
    else if (b >= 0xC2 && b < 0xE0) { c = b & 0x1F; n = 2; }
    else if (b >= 0xE0 && b < 0xF0) { c = b & 0x0F; n = 3; }
    else if (b >= 0xF0 && b < 0xF5) { c = b & 0x07; n = 4; }
    else return false;
    if (i + n > s.size()) return false;
    for (size_t k = 1; k < n; k++) { unsigned char t = s[i + k]; if ((t & 0xC0) != 0x80) return false; c = c << 6 | (t & 0x3F); }
    if ((n == 3 && c < 0x800) || (n == 4 && c < 0x10000) || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return false;
    i += n;
    if (c >= 0x10000) { c -= 0x10000; out.push_back((uint16_t)(0xD800 + (c >> 10))); out.push_back((uint16_t)(0xDC00 + (c & 0x3FF))); }
    else out.push_back((uint16_t)c);
  }
  return true;
}

// ---- handles ----
struct Found { std::string name; u32 attr; u64 ctime, atime, mtime, size; };
std::atomic<size_t> g_findEntries{0};   // the entries of all open Find handles
// What a handle stands for. Shared: a call in progress (ReadFile, WriteFile) holds a reference while it uses the descriptor,
// so a CloseHandle meanwhile only removes the handle, and the descriptor closes with the last user (its number is not
// handed to anything else before that).
struct Obj {
  int fd = -1;                 // a file
  bool find = false;           // a Find handle: the snapshot and the next entry to give
  std::vector<Found> list;
  size_t next = 0;
  size_t counted = 0;          // what it holds of g_findEntries
  u64 owner = 0;               // the module (base) of the DLL that opened it; 0: not known (see module_id)
  Obj() = default;
  Obj(const Obj&) = delete;
  Obj& operator=(const Obj&) = delete;
  ~Obj() { if (fd >= 0) close(fd); g_findEntries -= counted; }
};
typedef std::shared_ptr<Obj> ObjP;
std::mutex g_mu;
// g_mu is taken only through MuLock, which notes on the thread that it holds it. A fault inside a shim while g_mu is held (a mod
// that hands fread a bad buffer: the copy into it faults in libc) is caught by the DllMain crash guard when it happens in DllMain,
// and its jump back skips MuLock's destructor: the thread is left owning g_mu. files_forget_owner, which the refused load calls
// next on that thread, sees the note and releases it, so neither that call nor any later file call waits for it forever.
thread_local bool t_holdsMu = false;
struct MuLock {
  MuLock() { g_mu.lock(); t_holdsMu = true; }
  ~MuLock() { t_holdsMu = false; g_mu.unlock(); }
  MuLock(const MuLock&) = delete;
  MuLock& operator=(const MuLock&) = delete;
};
std::map<u64, ObjP> g_objs;
size_t g_extraSlots = 0;       // slots held by file mappings (shims.cpp): the same cap
std::map<FILE*, u64> g_streams;   // the CRT streams fopen gave out, each with the module that opened it (0: not known): they count
std::map<FILE*, uint16_t> g_pendingHigh;   // fputwc: a high surrogate waiting for its pair, per stream (under g_mu)
                               // against the same cap as the handles (a mod that leaks them would otherwise use up the game's descriptors)
u64 g_nextHandle = 0x1000;     // (a heap pointer is never this small: no clash with the file mapping handles)

// Who a call is from: the base of the loaded DLL that holds the return address `caller` (take_caller; 0: unknown, or in no DLL).
// A base names one module for as long as it owns anything: an accepted module stays mapped for good, and a module whose load is
// refused (DllMain FALSE or crashing, no TEB) is unmapped only after files_forget_owner has closed and dropped everything it
// opened, so the next DLL that gets the same base inherits nothing. Lock-free (ModuleOf), so it is safe to call with g_mu held.
u64 module_id(u64 caller) {
  char path[8];
  u64 base = 0;
  if (!caller || !ModuleOf(reinterpret_cast<const void*>(caller), path, sizeof path, &base)) return 0;
  return base;
}
// A stream or handle belongs to the mod that opened it: another mod that got hold of the value (the values are guessable, or
// passed by a shared API) is refused. Only when BOTH sides are known: an owner or a caller that cannot be told is let through.
bool foreign(u64 owner, u64 who) { return owner != 0 && who != 0 && owner != who; }

// Writes only in the mod folder of the DLL that made the call. `caller` is the return address take_caller() gave (0: unknown).
bool write_allowed(const std::string& host, u64 caller) {
  std::string root;
  return caller && ModuleRootOf(caller, root) && fs_within(host, root);
}

// Takes the object in (it is dropped, and its descriptor closed, when no handle is made); 0 with the error set.
u64 new_handle(const ObjP& o, u64 caller) {
  MuLock g;
  if (g_objs.size() + g_streams.size() + g_extraSlots >= kMaxHandles) { set_last_error(ERR_TOO_MANY_OPEN); return 0; }
  if (o->find) {
    if (g_findEntries.load() + o->list.size() > find_budget()) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
    o->counted = o->list.size();
    g_findEntries += o->counted;
  }
  o->owner = module_id(caller);
  u64 h = g_nextHandle; g_nextHandle += 8;
  g_objs.emplace(h, o);
  return h;
}
// The file behind a handle (nullptr: not a file handle of ours, or one another mod opened: `api` says that refusal), kept alive
// for the caller.
ObjP file_of(void* h, const char* api, u64 caller) {
  u64 who = module_id(caller);
  MuLock g;
  auto it = g_objs.find((u64)h);
  if (it == g_objs.end() || it->second->find) return nullptr;
  if (foreign(it->second->owner, who)) { say_refusal(api, "handle", "opened by another mod"); return nullptr; }
  return it->second;
}

u32 win_error_of(int e, const std::string& host) {
  switch (e) {
    case ENOENT: case ENOTDIR: {
      size_t k = host.rfind('/');
      if (k != std::string::npos && k > 0) {   // (the folder is looked at through the confined open too, never by path)
        int d = fs_open(host.substr(0, k), O_PATH | O_DIRECTORY | O_CLOEXEC, 0);
        if (d < 0) return ERR_PATH_NOT_FOUND;
        close(d);
      }
      return e == ENOTDIR ? ERR_PATH_NOT_FOUND : ERR_FILE_NOT_FOUND;
    }
    case EEXIST: return ERR_FILE_EXISTS;
    case EMFILE: case ENFILE: return ERR_TOO_MANY_OPEN;
    case ENOSPC: case EDQUOT: return ERR_DISK_FULL;
    case ENAMETOOLONG: return ERR_NAME_TOO_LONG;
    case EFAULT: return ERR_NOACCESS;
    case EBADF: return ERR_ACCESS_DENIED;
    default: return ERR_ACCESS_DENIED;   // EACCES, EPERM, EISDIR, ELOOP, EROFS ...
  }
}

// Maps (and logs a refusal); false with the error set.
bool map_path(const char* api, const std::string& win, std::string& host) {
  uint32_t err = 0; const char* why = "";
  if (fs_map(win, host, err, &why)) return true;
  say_refusal(api, win, why);
  set_last_error(err);
  return false;
}

// ---- Windows file times and attributes ----
u64 filetime(const struct timespec& t) {
  constexpr long long kEpochDiff = 11644473600LL;
  if (t.tv_sec < -kEpochDiff) return 0;
  return (u64)(t.tv_sec + kEpochDiff) * 10000000ull + (u64)t.tv_nsec / 100;
}
u32 attributes_of(const struct stat& st) {
  if (S_ISLNK(st.st_mode)) return 0x400;                                   // REPARSE_POINT: never followed, never sized from its target
  if (S_ISDIR(st.st_mode)) return 0x10;
  return (st.st_mode & S_IWUSR) ? 0x20 : 0x21;                             // ARCHIVE, and READONLY without the owner's write bit
}
Found found_of(const std::string& name, const struct stat& st) {
  return Found{name, attributes_of(st), filetime(st.st_ctim), filetime(st.st_atim), filetime(st.st_mtim),
               S_ISREG(st.st_mode) ? (u64)st.st_size : (S_ISLNK(st.st_mode) ? 0 : 0)};
}

// A Windows wildcard match (* ? ; without regard to case; "*.*" is "*"): the two-pointer form, linear in the name for
// each star, so a hostile pattern cannot make it exponential.
bool wild(const std::string& pat0, const std::string& name) {
  std::string pat = pat0;
  if (pat == "*.*") pat = "*";
  size_t p = 0, n = 0, star = std::string::npos, mark = 0;
  auto eq = [](char a, char b) { return tolower((unsigned char)a) == tolower((unsigned char)b); };
  while (n < name.size()) {
    if (p < pat.size() && (pat[p] == '?' || eq(pat[p], name[n]))) { p++; n++; }
    else if (p < pat.size() && pat[p] == '*') { star = p++; mark = n; }
    else if (star != std::string::npos) { p = star + 1; n = ++mark; }
    else return false;
  }
  while (p < pat.size() && pat[p] == '*') p++;
  return p == pat.size();
}

// ---- CreateFile ----
constexpr u32 kGenericRead = 0x80000000u, kGenericWrite = 0x40000000u, kGenericAll = 0x10000000u,
              kWriteBits = 0x2 | 0x4 | 0x40000000u | 0x10000000u,   // FILE_WRITE_DATA, FILE_APPEND_DATA, GENERIC_WRITE, GENERIC_ALL
              kReadBits = 0x1 | 0x80000000u | 0x10000000u;
constexpr u32 kFlagOverlapped = 0x40000000u, kFlagDeleteOnClose = 0x04000000u;

u64 create_file(const char* api, const std::string& win, u32 access, u32 disp, u32 flags, u64 caller) {
  teb_ensure();
  if (flags & (kFlagOverlapped | kFlagDeleteOnClose)) { set_last_error(ERR_INVALID_PARAMETER); return kInvalidHandle; }
  bool wr = access & kWriteBits, rd = (access & kReadBits) || !wr;
  if (disp < 1 || disp > 5 || (disp == 5 && !wr)) { set_last_error(ERR_INVALID_PARAMETER); return kInvalidHandle; }
  (void)kGenericRead; (void)kGenericWrite; (void)kGenericAll;
  std::string host;
  if (!map_path(api, win, host)) return kInvalidHandle;
  if ((wr || disp != 3) && !write_allowed(host, caller)) {   // a write access, or a disposition that may create or cut a file
    say_refusal(api, win, "a write outside the calling mod's own folder");
    set_last_error(ERR_ACCESS_DENIED);
    return kInvalidHandle;
  }
  // (O_NONBLOCK: opening a FIFO must not wait for its other end; the type is checked on the descriptor, then it is cleared)
  int of = O_CLOEXEC | O_NONBLOCK | O_NOCTTY | (wr ? (rd ? O_RDWR : O_WRONLY) : O_RDONLY);
  if (access & 0x4 && !(access & (0x2 | 0x40000000u | 0x10000000u))) of |= O_APPEND;   // FILE_APPEND_DATA without write data
  // (never O_TRUNC in open(): the descriptor is checked first, and only then is a file cut)
  test_before_open(host);
  // (confined: a symlink swapped in after the mapping cannot lead out, not even to create a file). OPEN_ALWAYS and
  // CREATE_ALWAYS first try without O_CREAT: that tells ERROR_ALREADY_EXISTS from the open itself, with no path lookup of
  // its own; only a missing file is then made.
  bool existed = false;
  int fd;
  if (disp == 2 || disp == 4) {
    fd = fs_open(host, of, 0644);
    if (fd >= 0) existed = true;
    else if (errno == ENOENT) fd = fs_open(host, of | O_CREAT, 0644);
  } else {
    fd = fs_open(host, disp == 1 ? (of | O_CREAT | O_EXCL) : of, 0644);
  }
  if (fd < 0) { set_last_error(win_error_of(errno, host)); return kInvalidHandle; }
  if (!fs_fd_inside(fd)) {   // a symlink swapped in between the mapping and the open
    close(fd);
    say_refusal(api, win, "the opened file is outside the game and mod folders");
    set_last_error(ERR_ACCESS_DENIED);
    return kInvalidHandle;
  }
  struct stat fs;
  if (fstat(fd, &fs) != 0 || !S_ISREG(fs.st_mode)) {   // a directory, a device, a FIFO: not a file this shim serves
    close(fd);
    say_refusal(api, win, "not a regular file");
    set_last_error(ERR_ACCESS_DENIED);
    return kInvalidHandle;
  }
  { int fl = fcntl(fd, F_GETFL); if (fl >= 0) fcntl(fd, F_SETFL, fl & ~O_NONBLOCK); }
  if ((disp == 2 || disp == 5) && wr && ftruncate(fd, 0) != 0) { u32 e = win_error_of(errno, host); close(fd); set_last_error(e); return kInvalidHandle; }
  ObjP o = std::make_shared<Obj>(); o->fd = fd;
  u64 h = new_handle(o, caller);
  if (!h) return kInvalidHandle;   // (the error is set; o closes the descriptor)
  set_last_error((disp == 2 || disp == 4) && existed ? ERR_ALREADY_EXISTS : 0);
  return h;
}

// Fills WIN32_FIND_DATAW (wide) or WIN32_FIND_DATAA from an entry; false when its name does not fit (260 characters) or is not UTF-8.
bool fill_find(void* data, bool wide, const Found& f) {
  uint8_t* d = static_cast<uint8_t*>(data);
  uint16_t w[262]; size_t wn = 0;
  if (wide) {
    std::vector<uint16_t> v;
    if (!utf8_to_wide(f.name, v) || v.size() > 259) return false;
    wn = v.size(); memcpy(w, v.data(), wn * 2);
  } else if (f.name.size() > 259) return false;
  memset(d, 0, wide ? 592 : 320);
  u32 lo = (u32)f.size, hi = (u32)(f.size >> 32);
  memcpy(d + 0, &f.attr, 4);
  memcpy(d + 4, &f.ctime, 8); memcpy(d + 12, &f.atime, 8); memcpy(d + 20, &f.mtime, 8);
  memcpy(d + 28, &hi, 4); memcpy(d + 32, &lo, 4);
  if (wide) memcpy(d + 44, w, wn * 2);
  else memcpy(d + 44, f.name.data(), f.name.size());
  return true;
}

u64 find_first(const char* api, const std::string& pattern, void* data, bool wide, u64 caller) {
  teb_ensure();
  if (!data) { set_last_error(ERR_INVALID_PARAMETER); return kInvalidHandle; }
  std::string pat = pattern;
  for (auto& c : pat) if (c == '\\') c = '/';
  size_t k = pat.rfind('/');
  std::string dirPart = k == std::string::npos ? std::string(".") : (k == 0 ? std::string("/") : pat.substr(0, k));
  std::string namePart = k == std::string::npos ? pat : pat.substr(k + 1);
  if (namePart.empty()) { set_last_error(ERR_PATH_NOT_FOUND); return kInvalidHandle; }
  if (dirPart.find_first_of("*?") != std::string::npos) { set_last_error(ERR_INVALID_NAME); return kInvalidHandle; }
  if (namePart.find_first_of("<>\"|:") != std::string::npos) { set_last_error(ERR_INVALID_NAME); return kInvalidHandle; }
  std::string host;
  if (!map_path(api, dirPart, host)) return kInvalidHandle;
  test_before_open(host);
  int dfd = fs_open(host, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);   // (confined; the stream is made from the descriptor, no second lookup)
  if (dfd < 0) { set_last_error(win_error_of(errno == ENOTDIR ? ENOENT : errno, host + "/x")); return kInvalidHandle; }
  if (!fs_fd_inside(dfd)) {
    close(dfd);
    say_refusal(api, pattern, "the opened folder is outside the game and mod folders");
    set_last_error(ERR_ACCESS_DENIED);
    return kInvalidHandle;
  }
  DIR* d = fdopendir(dfd);
  if (!d) { close(dfd); set_last_error(ERR_ACCESS_DENIED); return kInvalidHandle; }
  ObjP o = std::make_shared<Obj>(); o->find = true;
  while (dirent* e = readdir(d)) {
    if (o->list.size() >= kMaxFound) break;
    if (!wild(namePart, e->d_name)) continue;
    struct stat st;
    if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;   // (lstat: a link's target outside is never described)
    o->list.push_back(found_of(e->d_name, st));
  }
  closedir(d);
  // the first entry whose name fits the structure; the handle keeps the rest
  while (o->next < o->list.size() && !fill_find(data, wide, o->list[o->next])) o->next++;
  if (o->next >= o->list.size()) { set_last_error(ERR_FILE_NOT_FOUND); return kInvalidHandle; }
  o->next++;
  u64 h = new_handle(o, caller);
  if (!h) return kInvalidHandle;
  set_last_error(0);
  return h;
}

u32 find_next(const char* api, void* h, void* data, bool wide, u64 caller) {
  u64 who = module_id(caller);
  teb_ensure();
  if (!data) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  MuLock g;
  auto it = g_objs.find((u64)h);
  if (it == g_objs.end() || !it->second->find) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (foreign(it->second->owner, who)) { say_refusal(api, "find handle", "opened by another mod"); set_last_error(ERR_INVALID_HANDLE); return 0; }
  Obj& o = *it->second;
  while (o.next < o.list.size()) {
    if (fill_find(data, wide, o.list[o.next++])) { set_last_error(0); return 1; }
  }
  set_last_error(ERR_NO_MORE_FILES);
  return 0;
}

u32 get_attributes(const char* api, const std::string& win) {
  teb_ensure();
  std::string host;
  if (!map_path(api, win, host)) return kInvalidAttributes;
  test_before_open(host);
  int fd = fs_open(host, O_PATH | O_CLOEXEC, 0);   // (confined; the attributes are read from the descriptor, not from the path)
  if (fd < 0) { set_last_error(win_error_of(errno, host)); return kInvalidAttributes; }
  struct stat st;
  bool inside = fs_fd_inside(fd), got = inside && fstat(fd, &st) == 0;
  close(fd);
  if (!got) {
    if (!inside) say_refusal(api, win, "the opened file is outside the game and mod folders");
    set_last_error(ERR_ACCESS_DENIED);
    return kInvalidAttributes;
  }
  set_last_error(0);
  return attributes_of(st);
}

// A wide name to UTF-8 for an API; false with the error set.
bool wide_name(const uint16_t* name, std::string& out) {
  if (!name) { set_last_error(ERR_INVALID_PARAMETER); return false; }
  int r = wide_to_utf8(name, out);
  if (r == 1) { set_last_error(ERR_NAME_TOO_LONG); return false; }
  if (r == 2) { set_last_error(ERR_INVALID_NAME); return false; }
  return true;
}
// An ANSI name (taken as UTF-8) up to the limit.
bool ansi_name(const char* name, std::string& out) {
  if (!name) { set_last_error(ERR_INVALID_PARAMETER); return false; }
  size_t n = strnlen(name, kMaxWide + 1);
  if (n > kMaxWide) { set_last_error(ERR_NAME_TOO_LONG); return false; }
  out.assign(name, n);
  return true;
}

}  // namespace

// ---- the CRT ----

static FILE* open_stream(const char* api, const char* path, const char* mode, u64 caller) {
  if (!path || !mode) { errno = EINVAL; return nullptr; }
  // the mode: r, w or a first; then '+', and 'b' / 't' (no difference on Linux) in any order; nothing else is taken
  char first = mode[0];
  if (first != 'r' && first != 'w' && first != 'a') { errno = EINVAL; return nullptr; }
  bool plus = false;
  for (const char* m = mode + 1; *m; m++) {
    if (*m == '+') plus = true;
    else if (*m != 'b' && *m != 't') { errno = EINVAL; return nullptr; }
  }
  { MuLock g; if (g_objs.size() + g_streams.size() + g_extraSlots >= kMaxHandles) { errno = EMFILE; return nullptr; } }
  std::string host, win(path, strnlen(path, kMaxWide + 1));
  uint32_t err = 0; const char* why = "";
  if (win.size() > kMaxWide) { errno = ENAMETOOLONG; return nullptr; }
  if (!fs_map(win, host, err, &why)) {
    say_refusal(api, win, why);
    errno = err == 123 || err == 3 ? ENOENT : (err == 206 ? ENAMETOOLONG : EACCES);
    return nullptr;
  }
  if ((first != 'r' || plus) && !write_allowed(host, caller)) {
    say_refusal(api, win, "a write outside the calling mod's own folder");
    errno = EACCES;
    return nullptr;
  }
  int of = O_CLOEXEC | O_NONBLOCK | O_NOCTTY | (plus ? O_RDWR : (first == 'r' ? O_RDONLY : O_WRONLY));
  if (first == 'w') of |= O_CREAT;
  if (first == 'a') of |= O_CREAT | O_APPEND;
  test_before_open(host);
  int fd = fs_open(host, of, 0644);   // (confined, see fs_open; O_NONBLOCK: a FIFO is not waited for; it is refused below as not a regular file)
  if (fd < 0) return nullptr;   // (errno from open)
  if (!fs_fd_inside(fd)) { close(fd); say_refusal(api, win, "the opened file is outside the game and mod folders"); errno = EACCES; return nullptr; }
  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { close(fd); say_refusal(api, win, "not a regular file"); errno = EACCES; return nullptr; }
  { int fl = fcntl(fd, F_GETFL); if (fl >= 0) fcntl(fd, F_SETFL, fl & ~O_NONBLOCK); }
  if (first == 'w' && ftruncate(fd, 0) != 0) { int e = errno; close(fd); errno = e; return nullptr; }
  FILE* f = fdopen(fd, first == 'r' ? (plus ? "r+" : "r") : first == 'w' ? (plus ? "w+" : "w") : (plus ? "a+" : "a"));
  if (!f) { int e = errno; close(fd); errno = e; return nullptr; }
  { // (the check above and this insert are not one step: a thread that raced past it is turned back here)
    MuLock g;
    if (g_objs.size() + g_streams.size() + g_extraSlots >= kMaxHandles) { fclose(f); errno = EMFILE; return nullptr; }
    g_streams.emplace(f, module_id(caller));
  }
  return f;
}
FILE* sh_fopen(const char* path, const char* mode) {
  u64 caller = take_caller();   // (first: before anything can run other code or change %gs)
  return open_stream("fopen", path, mode, caller);
}
// _wfopen: the path and the mode are UTF-16; the same mapper, confinement and ownership as fopen (a lone surrogate is U+FFFD, so
// it is refused as a name that cannot exist). A path or mode that is not terminated within the cap is refused with EINVAL.
FILE* sh_wfopen(const uint16_t* path, const uint16_t* mode) {
  u64 caller = take_caller();
  if (!path || !mode) { errno = EINVAL; return nullptr; }
  size_t pn = 0, mn = 0;
  while (pn <= kMaxWide && path[pn]) pn++;
  while (mn <= 16 && mode[mn]) mn++;
  if (pn > kMaxWide || mn > 16) { errno = pn > kMaxWide ? ENAMETOOLONG : EINVAL; return nullptr; }
  std::string p8, m8;
  try { p8 = utf16_to_utf8(path, pn); m8 = utf16_to_utf8(mode, mn); } catch (...) { errno = ENOMEM; return nullptr; }
  return open_stream("_wfopen", p8.c_str(), m8.c_str(), caller);
}
// The entry of f for this caller, or end() with errno EBADF (a foreign stream is also said in hsml.log). g_mu must be held.
static std::map<FILE*, u64>::iterator stream_of(FILE* f, const char* api, u64 who) {
  auto it = g_streams.find(f);
  if (it == g_streams.end()) { errno = EBADF; return g_streams.end(); }
  if (foreign(it->second, who)) { say_refusal(api, "stream", "opened by another mod"); errno = EBADF; return g_streams.end(); }
  return it;
}
// A FILE* is used only if fopen gave it out, fclose has not taken it back, and the mod using it is the one that opened it: a stale
// or made-up pointer (a double fclose, a read after fclose, a pointer into the host) and a stream of another mod are EBADF, never
// handed to libc. The host's own stdin, stdout and stderr are not ours either. The owner is the DLL of the return address
// fopen came in with, the user the DLL of the call's own (take_caller): refused only when both are known and differ (a caller
// that cannot be told is let through, as for the write check above).
// g_mu is held across the libc call, so a concurrent fclose cannot free a stream that another thread is reading (the calls on a
// regular file are short, and none of them takes another lock: no lock order to keep; module_id is lock-free).
int sh_fclose(FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  auto it = stream_of(f, "fclose", who);
  if (it == g_streams.end()) return -1;   // (a refused fclose leaves the stream open and ours)
  g_streams.erase(it);
  g_pendingHigh.erase(f);
  return fclose(f);
}
size_t sh_fread(void* buf, size_t size, size_t n, FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "fread", who) == g_streams.end()) return 0;
  return fread(buf, size, n, f);
}
// fwrite(buf, size, n, f): the same ownership rule as fread, plus the host's stdout and stderr. Returns the items written.
size_t sh_fwrite(const void* buf, size_t size, size_t n, FILE* f) {
  u64 who = module_id(take_caller());
  if (!buf || !f) { errno = EINVAL; return 0; }
  if (f == stdout || f == stderr) return fwrite(buf, size, n, f);
  MuLock g;
  if (stream_of(f, "fwrite", who) == g_streams.end()) return 0;
  return fwrite(buf, size, n, f);
}
char* sh_fgets(char* buf, int n, FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "fgets", who) == g_streams.end()) return nullptr;
  return fgets(buf, n, f);
}
int sh_fseeki64(FILE* f, int64_t off, int whence) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "_fseeki64", who) == g_streams.end()) return -1;
  return fseeko(f, (off_t)off, whence);
}
int64_t sh_ftelli64(FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "_ftelli64", who) == g_streams.end()) return -1;
  return (int64_t)ftello(f);
}
// The write of the printf family: to a stream of ours, or to the host's stdout or stderr (which __acrt_iob_func hands out).
// `caller` is the return address the printf shim got (take_caller).
bool sh_stream_write(FILE* f, const void* p, size_t n, u64 caller) {
  if (f == stdout || f == stderr) return fwrite(p, 1, n, f) == n;
  u64 who = module_id(caller);
  MuLock g;
  if (stream_of(f, "fwrite", who) == g_streams.end()) return false;
  return fwrite(p, 1, n, f) == n;
}

// fflush, fputc, fputs, fseek, ftell, _lock_file and _unlock_file, on the streams fopen gave out (the same ownership rule as
// fread) and, for the writing ones, the host's stdout and stderr. A refused stream is -1 (fputs: -1, fputc: -1) with EBADF.
// fflush(NULL) flushes the host's two streams and the DLL's own, never another mod's.
static bool host_out(FILE* f) { return f == stdout || f == stderr; }
int sh_fflush(FILE* f) {
  u64 who = module_id(take_caller());
  if (!f) {
    MuLock g;
    int r = fflush(stdout) | fflush(stderr);
    for (auto& kv : g_streams) if (!foreign(kv.second, who)) r |= fflush(kv.first);
    return r ? -1 : 0;
  }
  if (host_out(f)) return fflush(f) ? -1 : 0;
  MuLock g;
  if (stream_of(f, "fflush", who) == g_streams.end()) return -1;
  return fflush(f) ? -1 : 0;
}
int sh_fputc(int c, FILE* f) {
  u64 who = module_id(take_caller());
  if (host_out(f)) return fputc((unsigned char)c, f) == EOF ? -1 : (int)(unsigned char)c;
  MuLock g;
  if (stream_of(f, "fputc", who) == g_streams.end()) return -1;
  return fputc((unsigned char)c, f) == EOF ? -1 : (int)(unsigned char)c;
}
int sh_fputs(const char* s, FILE* f) {
  u64 who = module_id(take_caller());
  if (!s) { errno = EINVAL; return -1; }
  if (host_out(f)) return fputs(s, f) == EOF ? -1 : 0;
  MuLock g;
  if (stream_of(f, "fputs", who) == g_streams.end()) return -1;
  return fputs(s, f) == EOF ? -1 : 0;
}
// fseek / ftell take the 32-bit long of Windows (an int in this register): ftell is -1 past 2 GiB - 1 (EOVERFLOW).
int sh_fseek(FILE* f, int32_t off, int32_t whence) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "fseek", who) == g_streams.end()) return -1;
  if (whence < 0 || whence > 2) { errno = EINVAL; return -1; }
  return fseeko(f, (off_t)off, whence);
}
int32_t sh_ftell(FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (stream_of(f, "ftell", who) == g_streams.end()) return -1;
  off_t r = ftello(f);
  if (r < 0) return -1;
  if (r > 0x7fffffff) { errno = EOVERFLOW; return -1; }
  return (int32_t)r;
}
// _lock_file / _unlock_file: libc's own per-stream lock, for a stream of ours (a refused one does nothing).
void sh_lock_file(FILE* f) {
  u64 who = module_id(take_caller());
  { MuLock g; if (!host_out(f) && stream_of(f, "_lock_file", who) == g_streams.end()) return; }
  flockfile(f);
}
void sh_unlock_file(FILE* f) {
  u64 who = module_id(take_caller());
  { MuLock g; if (!host_out(f) && stream_of(f, "_unlock_file", who) == g_streams.end()) return; }
  funlockfile(f);
}
// fputwc: one UTF-16 unit as UTF-8. A high surrogate is held on the stream until the next unit (a low one completes the pair,
// anything else turns the held one into U+FFFD); a lone low surrogate is U+FFFD. Returns the unit, or 0xFFFF (WEOF) on failure.
// (A held high surrogate is lost with the stream's fclose.)
uint32_t sh_fputwc(uint16_t wc, FILE* f) {
  u64 who = module_id(take_caller());
  MuLock g;
  if (!host_out(f) && stream_of(f, "fputwc", who) == g_streams.end()) return 0xFFFF;
  uint16_t units[3]; size_t n = 0;
  auto held = g_pendingHigh.find(f);
  if (held != g_pendingHigh.end()) {
    units[n++] = held->second;
    g_pendingHigh.erase(held);
  }
  if (wc >= 0xD800 && wc <= 0xDBFF) {
    if (n) { units[0] = 0xFFFD; units[1] = 0; n = 1; }  // (the held one was alone)
    try { if (n) { std::string o = utf16_to_utf8(units, n); if (fwrite(o.data(), 1, o.size(), f) != o.size()) return 0xFFFF; } g_pendingHigh[f] = wc; }
    catch (...) { errno = ENOMEM; return 0xFFFF; }
    return wc;
  }
  units[n++] = wc;
  try {
    std::string o = utf16_to_utf8(units, n);
    if (fwrite(o.data(), 1, o.size(), f) != o.size()) return 0xFFFF;
  } catch (...) { errno = ENOMEM; return 0xFFFF; }
  return wc;
}

// ---- KERNEL32 ----

u64 sh_create_file_w(const uint16_t* name, u32 access, u32, void*, u32 disp, u32 flags, void*) {
  u64 caller = take_caller();   // (first, see sh_fopen)
  teb_ensure();
  std::string n;
  if (!wide_name(name, n)) return kInvalidHandle;
  return create_file("CreateFileW", n, access, disp, flags, caller);
}
u64 sh_create_file_a(const char* name, u32 access, u32, void*, u32 disp, u32 flags, void*) {
  u64 caller = take_caller();
  teb_ensure();
  std::string n;
  if (!ansi_name(name, n)) return kInvalidHandle;
  return create_file("CreateFileA", n, access, disp, flags, caller);
}

u32 sh_read_file(void* h, void* buf, u32 n, u32* got, void* overlapped) {
  u64 caller = take_caller();   // (first, see sh_fopen)
  teb_ensure();
  if (got) *got = 0;
  if (overlapped) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  ObjP o = file_of(h, "ReadFile", caller);   // (kept for the whole call: a CloseHandle meanwhile cannot close the descriptor under it)
  if (!o) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  int fd = o->fd;
  if (test_close_in_read(n)) { u32 ok; file_close_handle(h, ok, 0); }
  if (n && !buf) { set_last_error(ERR_NOACCESS); return 0; }
  u32 total = 0;
  while (total < n) {
    ssize_t k = read(fd, static_cast<char*>(buf) + total, n - total);
    if (k < 0) { if (errno == EINTR) continue; set_last_error(win_error_of(errno, "/")); if (got) *got = total; return 0; }
    if (k == 0) break;   // end of file: success with what was read
    total += (u32)k;
  }
  if (got) *got = total;
  set_last_error(0);
  return 1;
}

u32 sh_write_file(void* h, const void* buf, u32 n, u32* put, void* overlapped) {
  u64 caller = take_caller();
  teb_ensure();
  if (put) *put = 0;
  if (overlapped) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  ObjP o = file_of(h, "WriteFile", caller);   // (kept for the whole call, as in ReadFile)
  if (!o) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  int fd = o->fd;
  if (n && !buf) { set_last_error(ERR_NOACCESS); return 0; }
  u32 total = 0;
  while (total < n) {
    ssize_t k = write(fd, static_cast<const char*>(buf) + total, n - total);
    if (k < 0) { if (errno == EINTR) continue; set_last_error(win_error_of(errno, "/")); if (put) *put = total; return 0; }
    total += (u32)k;
  }
  if (put) *put = total;
  set_last_error(0);
  return 1;
}

u64 sh_find_first_file_w(const uint16_t* pattern, void* data) {
  u64 caller = take_caller();
  teb_ensure();
  std::string n;
  if (!wide_name(pattern, n)) return kInvalidHandle;
  return find_first("FindFirstFileW", n, data, true, caller);
}
u64 sh_find_first_file_a(const char* pattern, void* data) {
  u64 caller = take_caller();
  teb_ensure();
  std::string n;
  if (!ansi_name(pattern, n)) return kInvalidHandle;
  return find_first("FindFirstFileA", n, data, false, caller);
}
u32 sh_find_next_file_w(void* h, void* data) { u64 caller = take_caller(); return find_next("FindNextFileW", h, data, true, caller); }
u32 sh_find_next_file_a(void* h, void* data) { u64 caller = take_caller(); return find_next("FindNextFileA", h, data, false, caller); }

u32 sh_find_close(void* h) {
  u64 who = module_id(take_caller());
  teb_ensure();
  MuLock g;
  auto it = g_objs.find((u64)h);
  if (it == g_objs.end() || !it->second->find) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (foreign(it->second->owner, who)) { say_refusal("FindClose", "find handle", "opened by another mod"); set_last_error(ERR_INVALID_HANDLE); return 0; }   // (not closed, not forgotten)
  g_objs.erase(it);
  set_last_error(0);
  return 1;
}

u32 sh_get_file_attributes_w(const uint16_t* name) {
  teb_ensure();
  std::string n;
  if (!wide_name(name, n)) return kInvalidAttributes;
  return get_attributes("GetFileAttributesW", n);
}
u32 sh_get_file_attributes_a(const char* name) {
  teb_ensure();
  std::string n;
  if (!ansi_name(name, n)) return kInvalidAttributes;
  return get_attributes("GetFileAttributesA", n);
}

bool slot_reserve() {
  MuLock g;
  if (g_objs.size() + g_streams.size() + g_extraSlots >= kMaxHandles) return false;
  g_extraSlots++;
  return true;
}
void slot_release() {
  MuLock g;
  if (g_extraSlots) g_extraSlots--;
}

bool file_close_handle(void* h, u32& ok, u64 caller) {
  u64 who = module_id(caller);
  MuLock g;
  auto it = g_objs.find((u64)h);
  if (it == g_objs.end()) return false;
  if (foreign(it->second->owner, who)) {   // (not closed, not forgotten: the owner still has it)
    say_refusal("CloseHandle", "handle", "opened by another mod");
    set_last_error(ERR_INVALID_HANDLE); ok = 0; return true;
  }
  if (it->second->find) { set_last_error(ERR_INVALID_HANDLE); ok = 0; return true; }   // (a Find handle is closed by FindClose)
  g_objs.erase(it);   // (the descriptor closes with the last reference: see Obj)
  set_last_error(0);
  ok = 1;
  return true;
}

std::string files_forget_owner(u64 base) {
  size_t streams = 0, handles = 0;
  // Only the DllMain crash guard's jump can leave this thread holding g_mu here (the file shims never load a DLL, so no shim
  // frame is below this call): that frame is gone, so the lock is released for it. The tables are whole: what can fault under
  // g_mu is the libc call or the copy into the mod's buffer, and no shim leaves a table half changed around either. A stream
  // whose own lock libc left held by this thread still closes (glibc's stream locks are recursive per thread).
  const bool stuck = t_holdsMu;
  if (stuck) { t_holdsMu = false; g_mu.unlock(); }
  if (base) {
    MuLock g;
    for (auto it = g_streams.begin(); it != g_streams.end();) {
      if (it->second == base) { g_pendingHigh.erase(it->first); fclose(it->first); it = g_streams.erase(it); streams++; } else ++it;
    }
    for (auto it = g_objs.begin(); it != g_objs.end();) {
      if (it->second->owner == base) { it = g_objs.erase(it); handles++; } else ++it;   // (a call in progress keeps its reference: the descriptor closes with it)
    }
  }
  std::string note;
  if (streams || handles) {
    char b[160];
    snprintf(b, sizeof b, "; it had left %zu stream(s) and %zu file or Find handle(s) open: closed", streams, handles);
    note = b;
  }
  if (stuck) note += "; a file call of it faulted with the file table locked: released";
  return note;
}

}  // namespace pe

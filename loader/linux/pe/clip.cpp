// HSML core, Linux: the clipboard and ShellExecuteW (clip.hpp). The store is two text slots (CF_TEXT and CF_UNICODETEXT) of
// handles this file owns; the other slot is made from the first on demand, so a mod that sets one and reads the other works.
#include "clip.hpp"

#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "pe.hpp"
#include "shims.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

typedef uint32_t u32;
typedef uint64_t u64;

constexpr u32 ERR_ACCESS_DENIED = 5, ERR_INVALID_HANDLE = 6, ERR_NOT_ENOUGH_MEMORY = 8, ERR_NOT_SUPPORTED = 50,
              ERR_CLIPBOARD_NOT_OPEN = 1418;
constexpr u32 CF_TEXT = 1, CF_UNICODETEXT = 13;
// The most text one SetClipboardData takes, in bytes before the terminator: what a mod hands over is its own business, what
// this process keeps for it is not unlimited.
constexpr u64 kMaxText = 16ull * 1024 * 1024;

void err(u32 e) { teb_ensure(); set_last_error(e); }
u32 self_tid() { return (u32)syscall(SYS_gettid); }

struct Slot {
  void* h = nullptr;    // the store's handle (a block global_new made); nullptr: nothing in this format
  u64 len = 0;          // the text in the block, in bytes, without the terminator
  bool derived = false; // made from the other format, not set by a mod
};

std::mutex g_mu;
u32 g_owner = 0;             // the thread that has the clipboard open (0: nobody)
bool g_emptied = false;      // that opener has called EmptyClipboard
Slot g_text, g_uni;
std::vector<void*> g_retired;   // handles of replaced data: still valid until the next EmptyClipboard

bool owner_alive_locked() {
  if (!g_owner) return false;
  // (a thread that ended without our exit hook running, such as one killed from outside, is found by asking the kernel)
  if (syscall(SYS_tgkill, (long)getpid(), (long)g_owner, 0) != 0) { g_owner = 0; g_emptied = false; return false; }
  return true;
}
bool mine_locked() { return g_owner != 0 && g_owner == self_tid(); }

void retire_locked(Slot& s) {
  if (!s.h) return;
  try { g_retired.push_back(s.h); } catch (...) { global_release(s.h); }
  s = Slot();
}
void forget_all_locked() {
  for (void* h : g_retired) global_release(h);
  g_retired.clear();
  if (g_text.h) global_release(g_text.h);
  if (g_uni.h) global_release(g_uni.h);
  g_text = Slot(); g_uni = Slot();
}

// A store block holding n bytes and a terminator of tw bytes (1 or 2).
void* make_block(const void* data, u64 n, size_t tw) {
  void* h = global_new(n + tw);
  if (!h) return nullptr;
  if (n) memcpy(h, data, n);
  memset((char*)h + n, 0, tw);
  return h;
}

int sh_open_clipboard(void*) {
  std::lock_guard<std::mutex> g(g_mu);
  if (g_owner && g_owner != self_tid() && owner_alive_locked()) { err(ERR_ACCESS_DENIED); return 0; }
  g_owner = self_tid();
  g_emptied = false;
  err(0);
  return 1;
}
int sh_close_clipboard() {
  std::lock_guard<std::mutex> g(g_mu);
  if (!mine_locked()) { err(ERR_CLIPBOARD_NOT_OPEN); return 0; }
  g_owner = 0; g_emptied = false;
  err(0);
  return 1;
}
int sh_empty_clipboard() {
  std::lock_guard<std::mutex> g(g_mu);
  if (!mine_locked()) { err(ERR_CLIPBOARD_NOT_OPEN); return 0; }
  forget_all_locked();
  g_emptied = true;
  err(0);
  return 1;
}

// SetClipboardData: the text in the caller's block is copied (up to its first terminator, or the block's size), the caller's
// block is freed (the system owns the data from here, as on Windows), and the handle returned is the store's own, valid until
// the next EmptyClipboard. Any refusal leaves the caller's block alone, still the caller's.
void* sh_set_clipboard_data(u32 fmt, void* h) {
  std::lock_guard<std::mutex> g(g_mu);
  if (!mine_locked() || !g_emptied) { err(ERR_CLIPBOARD_NOT_OPEN); return nullptr; }
  if ((fmt != CF_TEXT && fmt != CF_UNICODETEXT) || !h) { err(ERR_NOT_SUPPORTED); return nullptr; }
  u64 size = 0;
  if (!global_size(h, size)) { err(ERR_INVALID_HANDLE); return nullptr; }
  const size_t tw = fmt == CF_TEXT ? 1 : 2;
  u64 len = 0;   // bytes before the first terminator, never past the block
  if (tw == 1) {
    const char* p = (const char*)h;
    while (len < size && p[len]) len++;
  } else {
    const char* p = (const char*)h;
    while (len + 1 < size && (p[len] || p[len + 1])) len += 2;
  }
  if (len > kMaxText) { err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
  void* nh = make_block(h, len, tw);
  if (!nh) { err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
  Slot& s = fmt == CF_TEXT ? g_text : g_uni;
  Slot& other = fmt == CF_TEXT ? g_uni : g_text;
  retire_locked(s);
  if (other.derived) retire_locked(other);   // what was made from the old text is made again from the new
  s.h = nh; s.len = len; s.derived = false;
  global_release(h);
  err(0);
  return nh;
}

void* sh_get_clipboard_data(u32 fmt) {
  std::lock_guard<std::mutex> g(g_mu);
  if (!mine_locked()) { err(ERR_CLIPBOARD_NOT_OPEN); return nullptr; }
  if (fmt != CF_TEXT && fmt != CF_UNICODETEXT) { err(0); return nullptr; }
  Slot& s = fmt == CF_TEXT ? g_text : g_uni;
  Slot& other = fmt == CF_TEXT ? g_uni : g_text;
  if (!s.h && other.h) {   // made from the other format
    void* nh = nullptr; u64 n = 0;
    try {
      if (fmt == CF_UNICODETEXT) {
        std::u16string w = utf8_to_utf16((const char*)other.h, (size_t)other.len);
        n = (u64)w.size() * 2; nh = make_block(w.data(), n, 2);
      } else {
        std::string u = utf16_to_utf8((const uint16_t*)other.h, (size_t)(other.len / 2));
        n = u.size(); nh = make_block(u.data(), n, 1);
      }
    } catch (...) { nh = nullptr; }
    if (!nh) { err(ERR_NOT_ENOUGH_MEMORY); return nullptr; }
    s.h = nh; s.len = n; s.derived = true;
  }
  err(0);
  return s.h;
}

// ShellExecuteW: nothing is opened. SE_ERR_ACCESSDENIED (5) for any arguments, none of which is read; one log line per mod.
std::mutex g_noteMu;
std::set<u64> g_noted;
void* sh_shell_execute_w(void*, const void*, const void*, const void*, const void*, int) {
  u64 caller = take_caller();
  char path[512] = "";
  u64 base = 0;
  if (!caller || !ModuleOf((const void*)caller, path, sizeof path, &base)) { path[0] = 0; base = 0; }
  bool first;
  { std::lock_guard<std::mutex> g(g_noteMu); first = g_noted.insert(base).second; }
  if (first) {
    const char* b = strrchr(path, '/');
    b = b ? b + 1 : path;
    std::string line = std::string(*b ? b : "a caller outside the loaded DLLs") +
                       ": ShellExecuteW is not supported (refused with SE_ERR_ACCESSDENIED)";
    NoteToLog(line.c_str());
  }
  err(ERR_ACCESS_DENIED);
  return (void*)(uintptr_t)5;
}

RtEntry g_clip[] = {
#define R(c, n, f) {n, reinterpret_cast<const void*>(f), c, nullptr}
  R(USR, "OpenClipboard", &sh_open_clipboard), R(USR, "CloseClipboard", &sh_close_clipboard),
  R(USR, "EmptyClipboard", &sh_empty_clipboard), R(USR, "SetClipboardData", &sh_set_clipboard_data),
  R(USR, "GetClipboardData", &sh_get_clipboard_data), R(SHL, "ShellExecuteW", &sh_shell_execute_w),
#undef R
};

}  // namespace

RtEntry* clip_table(size_t& n) { n = sizeof g_clip / sizeof g_clip[0]; return g_clip; }

void clip_thread_exit(uint32_t tid) {
  std::lock_guard<std::mutex> g(g_mu);
  if (g_owner == tid) { g_owner = 0; g_emptied = false; }
}

}  // namespace pe

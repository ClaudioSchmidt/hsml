// HSML core, Linux: threads started by DLL code and the handles they wait on (threads.hpp).
#include "threads.hpp"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "clip.hpp"
#include "rt.hpp"
#include "shims.hpp"
#include "tls.hpp"
#include "unwind.hpp"
#include "pe.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

typedef uint32_t u32;
typedef uint64_t u64;

constexpr u32 ERR_ACCESS_DENIED = 5, ERR_INVALID_HANDLE = 6, ERR_NOT_ENOUGH_MEMORY = 8,
              ERR_INVALID_PARAMETER = 87, ERR_ALREADY_EXISTS = 183, ERR_TOO_MANY_POSTS = 298, ERR_PATH_NOT_FOUND = 3,
              ERR_FILENAME_EXCED_RANGE = 206, ERR_NOACCESS = 998;
constexpr u32 WAIT_OBJECT_0 = 0, WAIT_TIMEOUT = 258, WAIT_FAILED = 0xFFFFFFFFu, INFINITE_MS = 0xFFFFFFFFu, STILL_ACTIVE = 259;
constexpr u32 CREATE_SUSPENDED = 4, STACK_SIZE_PARAM_IS_A_RESERVATION = 0x10000;
constexpr u32 DUPLICATE_CLOSE_SOURCE = 1, DUPLICATE_SAME_ACCESS = 2;
constexpr u64 kPseudoProcess = (u64)-1, kPseudoThread = (u64)-2;
constexpr unsigned kMaxWait = 64;                 // MAXIMUM_WAIT_OBJECTS
constexpr size_t kMaxHandles = 4096;
constexpr size_t kStackFloor = 64 * 1024, kStackDefault = 1024 * 1024;
constexpr size_t kMaxName = 259;

void err(u32 e) { teb_ensure(); set_last_error(e); }

enum Kind { THREAD, EVENT, SEM, PROCESS };

struct Obj {
  Kind kind;
  int refs = 0;                 // the handles (and, for a running thread, the thread itself); under g_mu
  std::string name;             // named events and semaphores: in g_names while the object lives
  // THREAD
  bool done = false, started = false;
  bool foreign = false;         // a thread this loader did not start (g_foreign): no reference of its own
  u32 exitCode = STILL_ACTIVE;
  u32 tid = 0;
  int priority = 0;
  int suspend = 0;              // the suspend count: 1 for a thread created with CREATE_SUSPENDED until ResumeThread; under g_mu
  // EVENT
  bool manual = false, signaled = false;
  // SEM
  long count = 0, max = 0;
};

// One mutex and one condition variable for every object: a wait is rare and short next to the work around it, and a single
// lock makes "wait for all" atomic without an ordering rule.
// (Both are leaked on purpose: a parked thread of a never-resumed CREATE_SUSPENDED handle still waits on g_cv at exit, and
// glibc's pthread_cond_destroy would block the exit for as long as it waits.)
std::mutex& g_mu = *new std::mutex;
std::condition_variable& g_cv = *new std::condition_variable;
struct HEnt { Obj* o; u32 flags; };
std::map<u64, HEnt> g_handles;
std::map<std::string, Obj*> g_names;
std::map<u32, Obj*> g_foreign;   // by thread id: the objects of threads this loader did not start, under g_mu
// Handle values never repeat, and never meet files.cpp's (0x1000 up): a stale handle must not name a new object.
u64 g_next = 0x20000000;
Obj g_process{PROCESS};                // the one process object (OpenProcess handles); never freed

thread_local Obj* t_self = nullptr;    // a started thread's own object (a thread we did not start has one in g_foreign)
thread_local jmp_buf* t_jb = nullptr;  // where ExitThread of a started thread goes
thread_local u32 t_exit = 0;

u32 gettid_() { return (u32)syscall(SYS_gettid); }

void unref_locked(Obj* o) {
  if (o == &g_process) return;
  if (--o->refs > 0) return;
  if (o->foreign) { auto f = g_foreign.find(o->tid); if (f != g_foreign.end() && f->second == o) g_foreign.erase(f); }
  if (!o->name.empty()) {
    auto it = g_names.find(o->name);
    if (it != g_names.end() && it->second == o) g_names.erase(it);
  }
  delete o;
}

// A handle for o (its reference is taken here). 0: the table is full.
u64 add_handle_locked(Obj* o, u32 flags) {
  if (g_handles.size() >= kMaxHandles) return 0;
  u64 h = g_next; g_next += 8;
  g_handles[h] = HEnt{o, flags};
  o->refs++;
  return h;
}

Obj* self_locked() {
  if (t_self) return t_self;
  // A thread we did not start (the game's own, say). It is a running thread whose end we never see, so a wait on it with
  // no timeout rightly never returns and one with a timeout gives WAIT_TIMEOUT. The object has no reference of its own: it
  // lives as long as a handle (or a wait) names it and goes with the last one, then the next call makes a new one.
  u32 tid = gettid_();
  auto it = g_foreign.find(tid);
  if (it != g_foreign.end()) return it->second;
  Obj* o = new Obj{THREAD};
  o->tid = tid; o->started = true; o->foreign = true;
  g_foreign[tid] = o;
  return o;
}

// The object a handle names, the pseudo handles included; nullptr when it is none of ours. Under g_mu.
Obj* lookup_locked(u64 h) {
  if (h == kPseudoThread) return self_locked();
  if (h == kPseudoProcess) return &g_process;
  auto it = g_handles.find(h);
  return it == g_handles.end() ? nullptr : it->second.o;
}

bool is_ours(u64 h) {
  if (h == kPseudoThread) return true;
  std::lock_guard<std::mutex> g(g_mu);
  return g_handles.count(h) != 0;
}

// ---- one log line per mod and refusal --------------------------------------------------------------------------------
std::set<u64> g_noted;   // module bases, under g_mu: one line per mod, naming the first refused call
void note_once(u64 caller, const char* what, u32 code) {
  char path[512] = "";
  u64 base = 0;
  if (!caller || !ModuleOf((const void*)caller, path, sizeof path, &base)) { path[0] = 0; base = 0; }
  {
    std::lock_guard<std::mutex> g(g_mu);
    if (!g_noted.insert(base).second) return;
  }
  const char* b = strrchr(path, '/');
  b = b ? b + 1 : path;
  std::string line = std::string(*b ? b : "a caller outside the loaded DLLs") + ": " + what + " is not supported (refused with " +
                     (code == ERR_ACCESS_DENIED ? "ERROR_ACCESS_DENIED" : "ERROR_NOT_SUPPORTED") + ")";
  NoteToLog(line.c_str());
}

// ---- threads ---------------------------------------------------------------------------------------------------------
struct Start { Obj* t; u64 fn, arg; };

// One step of the thread's end, in which ExitThread/_endthreadex (from an Fls destructor or a detach callback) ends the
// callback's work only: it longjmps back here and the step runs again (what it already did is marked done, so it goes on with
// the rest), up to a few times. The first exit code stands. Nothing here ever reaches the raw SYS_exit path.
void end_step(void (*f)()) {
  for (int round = 0; round < 4; round++) {
    jmp_buf jb;
    if (setjmp(jb) == 0) {
      t_jb = &jb;
      f();
      t_jb = nullptr;
      return;
    }
    t_jb = nullptr;
  }
}

void thread_end(Obj* t, u32 code) {
  end_step(fls_thread_exit);       // 1. Fls callbacks
  end_step(tls_thread_detach);     // 2. DLL_THREAD_DETACH of the DLLs this thread was attached to
  end_step(unwind_thread_exit);    // 3. the SEH dispatch records (the TEB follows with the thread's other thread-local state)
  clip_thread_exit(gettid_());      // 4. the clipboard, if this thread had it open
  std::lock_guard<std::mutex> g(g_mu);
  t->exitCode = code;
  t->done = true;
  t_self = nullptr;
  g_cv.notify_all();
  unref_locked(t);         // (the thread's own reference)
}

void* thread_main(void* p) {
  Start* s = static_cast<Start*>(p);
  Obj* t = s->t;
  u64 fn = s->fn, arg = s->arg;
  delete s;
  {
    std::unique_lock<std::mutex> g(g_mu);
    t->tid = gettid_();
    t->started = true;
    t_self = t;
    g_cv.notify_all();   // (the creator waits for the id, so a thread id it reads is the real one)
    // A thread created suspended (winpthreads does this for every std::thread) runs no DLL code, not even the TLS attach
    // callbacks, until ResumeThread brings its count to 0. If nobody ever resumes it (its handle may even be closed) it stays
    // here, as on Windows: it costs that one thread's stack and object, and the process's exit ends it.
    g_cv.wait(g, [&] { return t->suspend == 0; });
  }
  jmp_buf jb;
  u32 code = 0;
  if (!teb_ensure()) {   // the fake TEB, the static TLS blocks and DLL_THREAD_ATTACH: before any DLL code
    NoteToLog("a thread started by a DLL could not be set up (no fake TEB), so its routine did not run");
  } else if (setjmp(jb) == 0) {
    t_jb = &jb;
    code = (u32)win_callv(reinterpret_cast<const void*>(fn), arg);
  } else {
    code = t_exit;       // ExitThread / _endthreadex
  }
  t_jb = nullptr;
  thread_end(t, code);
  return nullptr;
}

// 0: not started (last error set).
u64 start_thread(u64 caller, u64 stackSize, u64 fn, u64 arg, u32 flags, u32* tidOut) {
  if (!fn) { err(ERR_INVALID_PARAMETER); return 0; }
  size_t stack = stackSize ? (size_t)stackSize : kStackDefault;
  if (stack < kStackFloor) stack = kStackFloor;
  if (stack > ((size_t)1 << 32)) stack = (size_t)1 << 32;
  stack = (stack + 4095) & ~(size_t)4095;
  Obj* t = new Obj{THREAD};
  u64 h;
  {
    std::lock_guard<std::mutex> g(g_mu);
    t->refs = 1;   // the thread's own
    if (flags & CREATE_SUSPENDED) t->suspend = 1;
    h = add_handle_locked(t, 0);
    if (!h) { delete t; err(ERR_NOT_ENOUGH_MEMORY); return 0; }
  }
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  bool ok = pthread_attr_setstacksize(&at, stack) == 0;
  Start* s = new Start{t, fn, arg};
  pthread_t th;
  ok = ok && pthread_create(&th, &at, thread_main, s) == 0;
  pthread_attr_destroy(&at);
  if (!ok) {
    delete s;
    std::lock_guard<std::mutex> g(g_mu);
    g_handles.erase(h);
    t->refs -= 2;   // (the handle's and the thread's)
    delete t;
    err(ERR_NOT_ENOUGH_MEMORY);
    return 0;
  }
  {
    std::unique_lock<std::mutex> g(g_mu);
    g_cv.wait(g, [&] { return t->started; });
    if (tidOut) *tidOut = t->tid;
  }
  return h;
}

u64 sh_create_thread(u64 sa, u64 stack, u64 fn, u64 arg, u32 flags, u32* tid) {
  u64 caller = take_caller();
  teb_ensure();
  (void)sa;
  (void)STACK_SIZE_PARAM_IS_A_RESERVATION;   // ignored: every size is taken as the stack reserve, flag or not (there is no commit size here)
  u32 id = 0;
  u64 h = start_thread(caller, stack, fn, arg, flags, &id);
  if (h && tid) *tid = id;
  return h;
}
// _beginthreadex: stack_size is an unsigned, the routine returns unsigned, a failure gives 0 (and errno, not the last error).
u64 sh_beginthreadex(u64 sa, u32 stack, u64 fn, u64 arg, u32 flags, u32* tid) {
  return sh_create_thread(sa, stack, fn, arg, flags, tid);
}

[[noreturn]] void leave_thread(u32 code) {
  teb_ensure();
  if (t_jb) { t_exit = code; longjmp(*t_jb, 1); }
  syscall(SYS_exit, (long)code);   // a thread this loader did not start: just this thread goes
  for (;;) pause();
}
void sh_exit_thread(u32 code) { leave_thread(code); }
void sh_endthreadex(u32 code) { leave_thread(code); }

u64 sh_get_current_thread() { return kPseudoThread; }
u32 sh_get_current_thread_id() { return gettid_(); }
u32 sh_get_thread_id(u64 h) {
  std::lock_guard<std::mutex> g(g_mu);
  Obj* o = lookup_locked(h);
  if (!o || o->kind != THREAD) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  return o->tid;
}
u32 sh_get_exit_code_thread(u64 h, u32* code) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  Obj* o = lookup_locked(h);
  if (!o || o->kind != THREAD) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (code) *code = o->done ? o->exitCode : STILL_ACTIVE;
  return 1;
}

// Priorities are recorded per thread and change nothing in the OS.
bool prio_ok(int p) {
  switch (p) { case -15: case -2: case -1: case 0: case 1: case 2: case 15: case 0x10000: case 0x20000: return true; }
  return false;
}
u32 sh_set_thread_priority(u64 h, u32 p) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  Obj* o = lookup_locked(h);
  if (!o || o->kind != THREAD) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (!prio_ok((int)p)) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  if ((int)p < 0x10000) o->priority = (int)p;
  return 1;
}
u32 sh_get_thread_priority(u64 h) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  Obj* o = lookup_locked(h);
  if (!o || o->kind != THREAD) { set_last_error(ERR_INVALID_HANDLE); return 0x7FFFFFFFu; }
  return (u32)o->priority;
}

// Behaviour 8: no thread of the process is stopped or has its registers read or written.
u32 sh_suspend_thread(u64) { u64 c = take_caller(); note_once(c, "SuspendThread", ERR_ACCESS_DENIED); err(ERR_ACCESS_DENIED); return 0xFFFFFFFFu; }
// ResumeThread: the previous suspend count (1 for a thread created suspended, 0 for any other); at 0 the thread runs.
u32 sh_resume_thread(u64 h) {
  take_caller();
  teb_ensure();
  u32 prev;
  {
    std::lock_guard<std::mutex> g(g_mu);
    Obj* o = lookup_locked(h);
    if (!o || o->kind != THREAD) { set_last_error(ERR_INVALID_HANDLE); return 0xFFFFFFFFu; }
    prev = (u32)o->suspend;
    if (o->suspend > 0) { o->suspend--; g_cv.notify_all(); }
  }
  return prev;
}
u32 sh_get_thread_context(u64, void*) { u64 c = take_caller(); note_once(c, "GetThreadContext", ERR_ACCESS_DENIED); err(ERR_ACCESS_DENIED); return 0; }
u32 sh_set_thread_context(u64, const void*) { u64 c = take_caller(); note_once(c, "SetThreadContext", ERR_ACCESS_DENIED); err(ERR_ACCESS_DENIED); return 0; }

// ---- events and semaphores -------------------------------------------------------------------------------------------
// The name from DLL memory, read without trusting the pointer (a bad one is ERROR_NOACCESS, not a crash).
bool read_name(const char* p, std::string& out) {
  char buf[kMaxName + 2];
  iovec l{buf, sizeof buf}, r{const_cast<char*>(p), sizeof buf};
  ssize_t k = process_vm_readv(getpid(), &l, 1, &r, 1, 0);
  if (k <= 0) { err(ERR_NOACCESS); return false; }
  void* z = memchr(buf, 0, (size_t)k);
  if (!z) {
    err(k < (ssize_t)sizeof buf ? ERR_NOACCESS : ERR_FILENAME_EXCED_RANGE);
    return false;
  }
  out.assign(buf, (char*)z - buf);
  if (out.size() > kMaxName) { err(ERR_FILENAME_EXCED_RANGE); return false; }
  // after an optional Local\ or Global\ prefix a name has no backslash
  std::string rest = out;
  if (strncasecmp(rest.c_str(), "Local\\", 6) == 0 || strncasecmp(rest.c_str(), "Global\\", 7) == 0) rest = rest.substr(rest.find('\\') + 1);
  if (rest.find('\\') != std::string::npos) { err(ERR_PATH_NOT_FOUND); return false; }
  return true;
}

// Makes (or opens, for a name in use) an object of kind k; init sets a new one up. 0 with the last error set on failure.
// A name in use by an object of the same kind gives a new handle to it and ERROR_ALREADY_EXISTS; of another kind, ERROR_INVALID_HANDLE.
// Names are process-local: there is no other process here to share them with.
template <typename F>
u64 make_named(Kind k, const char* name, F init) {
  teb_ensure();
  std::string nm;
  if (name && !read_name(name, nm)) return 0;
  u32 last = 0;
  u64 h;
  {
    std::lock_guard<std::mutex> g(g_mu);
    Obj* o = nullptr;
    if (!nm.empty()) {
      auto it = g_names.find(nm);
      if (it != g_names.end()) {
        if (it->second->kind != k) { last = ERR_INVALID_HANDLE; h = 0; goto out; }
        o = it->second; last = ERR_ALREADY_EXISTS;
      }
    }
    if (!o) {
      o = new Obj{k};
      init(*o);
      o->name = nm;
      h = add_handle_locked(o, 0);
      if (!h) { delete o; last = ERR_NOT_ENOUGH_MEMORY; goto out; }
      if (!nm.empty()) g_names[nm] = o;
    } else {
      h = add_handle_locked(o, 0);
      if (!h) { last = ERR_NOT_ENOUGH_MEMORY; goto out; }
    }
  }
out:
  set_last_error(last);
  return h;
}

u64 sh_create_event(u64, u32 manual, u32 initial, const char* name) {
  return make_named(EVENT, name, [&](Obj& o) { o.manual = (manual & 0xFFFFFFFFu) != 0; o.signaled = initial != 0; });
}
u64 sh_create_semaphore(u64, int32_t initial, int32_t max, const char* name) {
  if (max <= 0 || initial < 0 || initial > max) { err(ERR_INVALID_PARAMETER); return 0; }
  return make_named(SEM, name, [&](Obj& o) { o.count = initial; o.max = max; });
}
u32 event_op(u64 h, int op) {   // 0 reset, 1 set
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  auto it = g_handles.find(h);
  if (it == g_handles.end() || it->second.o->kind != EVENT) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  it->second.o->signaled = op == 1;
  if (op == 1) g_cv.notify_all();
  return 1;
}
u32 sh_set_event(u64 h) { return event_op(h, 1); }
u32 sh_reset_event(u64 h) { return event_op(h, 0); }
u32 sh_release_semaphore(u64 h, int32_t rel, int32_t* prev) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  auto it = g_handles.find(h);
  if (it == g_handles.end() || it->second.o->kind != SEM) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  Obj* o = it->second.o;
  if (rel <= 0) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  if (o->count + rel > o->max) { set_last_error(ERR_TOO_MANY_POSTS); return 0; }
  if (prev) *prev = (int32_t)o->count;
  o->count += rel;
  g_cv.notify_all();
  return 1;
}

// ---- waits -----------------------------------------------------------------------------------------------------------
bool ready(const Obj* o) {
  switch (o->kind) {
    case THREAD: return o->done;
    case EVENT: return o->signaled;
    case SEM: return o->count > 0;
    default: return false;   // the process object never ends here
  }
}
void consume(Obj* o) {
  if (o->kind == EVENT && !o->manual) o->signaled = false;
  else if (o->kind == SEM) o->count--;
}

u32 wait_many(u32 n, const u64* hs, bool all, u32 ms) {
  teb_ensure();
  if (n == 0 || n > kMaxWait || !hs) { set_last_error(ERR_INVALID_PARAMETER); return WAIT_FAILED; }
  std::unique_lock<std::mutex> g(g_mu);
  std::vector<Obj*> os(n);
  for (u32 i = 0; i < n; i++) {
    Obj* o = lookup_locked(hs[i]);
    if (!o) { set_last_error(ERR_INVALID_HANDLE); return WAIT_FAILED; }
    os[i] = o;
  }
  if (all) for (u32 i = 0; i < n; i++) for (u32 j = i + 1; j < n; j++)
    if (os[i] == os[j]) { set_last_error(ERR_INVALID_PARAMETER); return WAIT_FAILED; }
  for (Obj* o : os) o->refs++;   // a handle closed meanwhile must not free what is waited on
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms == INFINITE_MS ? 0 : ms);
  u32 result = WAIT_TIMEOUT;
  for (;;) {
    if (all) {
      bool every = true;
      for (Obj* o : os) if (!ready(o)) { every = false; break; }
      if (every) { for (Obj* o : os) consume(o); result = WAIT_OBJECT_0; break; }
    } else {
      bool hit = false;
      for (u32 i = 0; i < n; i++) if (ready(os[i])) { consume(os[i]); result = WAIT_OBJECT_0 + i; hit = true; break; }
      if (hit) break;
    }
    if (ms == 0) break;
    if (ms == INFINITE_MS) g_cv.wait(g);
    else if (g_cv.wait_until(g, deadline) == std::cv_status::timeout) {
      // (one more look: the state may have changed as the time ran out)
      bool hit = false;
      if (all) {
        bool every = true;
        for (Obj* o : os) if (!ready(o)) { every = false; break; }
        if (every) { for (Obj* o : os) consume(o); result = WAIT_OBJECT_0; hit = true; }
      } else {
        for (u32 i = 0; i < n; i++) if (ready(os[i])) { consume(os[i]); result = WAIT_OBJECT_0 + i; hit = true; break; }
      }
      if (!hit) result = WAIT_TIMEOUT;
      break;
    }
  }
  for (Obj* o : os) unref_locked(o);
  if (result != WAIT_TIMEOUT) g_cv.notify_all();   // (an auto-reset consumed here may let another waiter see a different state)
  return result;
}

u32 sh_wait_single(u64 h, u32 ms) { return wait_many(1, &h, false, ms); }
u32 sh_wait_single_ex(u64 h, u32 ms, u32 /*alertable: no APCs here, so a wait is never alertable*/) { return wait_many(1, &h, false, ms); }
u32 sh_wait_multiple(u32 n, const u64* hs, u32 all, u32 ms) { return wait_many(n, hs, all != 0, ms); }
u32 sh_wait_multiple_ex(u32 n, const u64* hs, u32 all, u32 ms, u32) { return wait_many(n, hs, all != 0, ms); }

// ---- handles and the process -----------------------------------------------------------------------------------------
bool own_process_handle(u64 h) {
  if (h == kPseudoProcess) return true;
  std::lock_guard<std::mutex> g(g_mu);
  auto it = g_handles.find(h);
  return it != g_handles.end() && it->second.o == &g_process;
}

u32 sh_duplicate_handle(u64 srcProc, u64 src, u64 dstProc, u64* dst, u32 /*access*/, u32 inherit, u32 options) {
  teb_ensure();
  // Same process only: the only process handles that exist are the pseudo handle and OpenProcess's, both for this process.
  if (!own_process_handle(srcProc) || !own_process_handle(dstProc)) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (!dst && !(options & DUPLICATE_CLOSE_SOURCE)) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  std::lock_guard<std::mutex> g(g_mu);
  Obj* o = lookup_locked(src);
  if (!o) { set_last_error(ERR_INVALID_HANDLE); return 0; }   // (a file or mapping handle is not duplicated here)
  u64 h = 0;
  if (dst) {
    h = add_handle_locked(o, inherit ? 1u : 0u);
    if (!h) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
  }
  if ((options & DUPLICATE_CLOSE_SOURCE) && g_handles.count(src)) {
    Obj* so = g_handles[src].o;
    g_handles.erase(src);
    unref_locked(so);
  }
  if (dst) *dst = h;
  (void)DUPLICATE_SAME_ACCESS;   // (access rights are not tracked: every handle has them all)
  return 1;
}

u32 sh_get_handle_information(u64 h, u32* flags) {
  teb_ensure();
  std::lock_guard<std::mutex> g(g_mu);
  if (h == kPseudoThread || h == kPseudoProcess) { if (flags) *flags = 0; return 1; }
  auto it = g_handles.find(h);
  if (it == g_handles.end()) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (flags) *flags = it->second.flags;
  return 1;
}

u64 sh_open_process(u32, u32 inherit, u32 pid) {
  teb_ensure();
  if (pid != (u32)getpid()) { set_last_error(ERR_ACCESS_DENIED); return 0; }   // another process: not reachable from here
  std::lock_guard<std::mutex> g(g_mu);
  u64 h = add_handle_locked(&g_process, inherit ? 1u : 0u);
  if (!h) { set_last_error(ERR_NOT_ENOUGH_MEMORY); return 0; }
  return h;
}

constexpr unsigned kMaskBits = 64;
u64 cpu_bits(const cpu_set_t& s) {
  u64 m = 0;
  for (unsigned i = 0; i < kMaskBits; i++) if (CPU_ISSET(i, &s)) m |= (u64)1 << i;
  return m;
}
u64 system_mask() {
  long n = sysconf(_SC_NPROCESSORS_ONLN);
  if (n < 1) n = 1;
  if (n >= (long)kMaskBits) return ~(u64)0;
  return ((u64)1 << n) - 1;
}
u32 sh_get_process_affinity_mask(u64 proc, u64* pm, u64* sm) {
  teb_ensure();
  if (!own_process_handle(proc)) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (!pm || !sm) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  cpu_set_t s;
  CPU_ZERO(&s);
  if (sched_getaffinity(getpid(), sizeof s, &s) != 0) { set_last_error(ERR_ACCESS_DENIED); return 0; }   // (the main thread's: the process's)
  *pm = cpu_bits(s);
  *sm = system_mask();
  return 1;
}
u32 sh_set_process_affinity_mask(u64 proc, u64 mask) {
  teb_ensure();
  if (!own_process_handle(proc)) { set_last_error(ERR_INVALID_HANDLE); return 0; }
  if (mask == 0 || (mask & ~system_mask())) { set_last_error(ERR_INVALID_PARAMETER); return 0; }
  cpu_set_t s;
  CPU_ZERO(&s);
  for (unsigned i = 0; i < kMaskBits; i++) if (mask & ((u64)1 << i)) CPU_SET(i, &s);
  // every thread of the process takes it (as Windows applies it to every thread)
  std::vector<pid_t> tids;
  if (DIR* d = opendir("/proc/self/task")) {
    while (dirent* e = readdir(d)) if (e->d_name[0] >= '0' && e->d_name[0] <= '9') tids.push_back((pid_t)atoi(e->d_name));
    closedir(d);
  }
  if (tids.empty()) tids.push_back(getpid());
  for (pid_t t : tids) {
    if (sched_setaffinity(t, sizeof s, &s) != 0 && errno != ESRCH) {
      set_last_error(errno == EPERM ? ERR_ACCESS_DENIED : ERR_INVALID_PARAMETER);
      return 0;
    }
  }
  return 1;
}

#define R(c, n, f) { n, (const void*)(f), c, nullptr }
RtEntry g_thr[] = {
  R(K32, "CreateThread", &sh_create_thread), R(CRT, "_beginthreadex", &sh_beginthreadex),
  R(K32, "ExitThread", &sh_exit_thread), R(CRT, "_endthreadex", &sh_endthreadex),
  R(K32, "GetCurrentThread", &sh_get_current_thread), R(K32, "GetCurrentThreadId", &sh_get_current_thread_id),
  R(K32, "GetThreadId", &sh_get_thread_id), R(K32, "GetExitCodeThread", &sh_get_exit_code_thread),
  R(K32, "GetThreadPriority", &sh_get_thread_priority), R(K32, "SetThreadPriority", &sh_set_thread_priority),
  R(K32, "SuspendThread", &sh_suspend_thread), R(K32, "ResumeThread", &sh_resume_thread),
  R(K32, "GetThreadContext", &sh_get_thread_context), R(K32, "SetThreadContext", &sh_set_thread_context),
  R(K32, "CreateEventA", &sh_create_event), R(K32, "SetEvent", &sh_set_event), R(K32, "ResetEvent", &sh_reset_event),
  R(K32, "CreateSemaphoreA", &sh_create_semaphore), R(K32, "ReleaseSemaphore", &sh_release_semaphore),
  R(K32, "WaitForSingleObject", &sh_wait_single), R(K32, "WaitForSingleObjectEx", &sh_wait_single_ex),
  R(K32, "WaitForMultipleObjects", &sh_wait_multiple), R(K32, "WaitForMultipleObjectsEx", &sh_wait_multiple_ex),
  R(K32, "DuplicateHandle", &sh_duplicate_handle), R(K32, "GetHandleInformation", &sh_get_handle_information),
  R(K32, "OpenProcess", &sh_open_process),
  R(K32, "GetProcessAffinityMask", &sh_get_process_affinity_mask), R(K32, "SetProcessAffinityMask", &sh_set_process_affinity_mask),
};
#undef R

}  // namespace

RtEntry* thr_table(size_t& n) { n = sizeof g_thr / sizeof g_thr[0]; return g_thr; }

bool thr_close_handle(void* hv, uint32_t& ok) {
  u64 h = (u64)hv;
  teb_ensure();
  if (h == kPseudoThread) { ok = 1; return true; }   // closing a pseudo handle does nothing and succeeds
  std::lock_guard<std::mutex> g(g_mu);
  auto it = g_handles.find(h);
  if (it == g_handles.end()) return false;
  Obj* o = it->second.o;
  g_handles.erase(it);
  unref_locked(o);
  ok = 1;
  return true;
}

}  // namespace pe

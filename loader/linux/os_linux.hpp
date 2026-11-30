// HSML core, Linux (os.hpp says what each function is for). Included by os.hpp only. The core is
// <game>/hsml/libhsml.so, loaded by the preloaded stage 0 (preload.c) before the port's main.
#pragma once
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "pe/pe.hpp"

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000   // (Linux 4.17; an older kernel takes it as a hint: AllocAt checks the address)
#endif

namespace os {

struct Mutex {
    pthread_mutex_t m;
    void Init() {
        pthread_mutexattr_t a; pthread_mutexattr_init(&a);
        pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);   // (as a CRITICAL_SECTION)
        pthread_mutex_init(&m, &a); pthread_mutexattr_destroy(&a);
    }
    void Enter() { pthread_mutex_lock(&m); }
    void Leave() { pthread_mutex_unlock(&m); }
};

inline void LocalTime(unsigned* h, unsigned* m, unsigned* s, unsigned* ms) {
    timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    time_t sec = ts.tv_sec; tm t; localtime_r(&sec, &t);
    *h = static_cast<unsigned>(t.tm_hour); *m = static_cast<unsigned>(t.tm_min); *s = static_cast<unsigned>(t.tm_sec);
    *ms = static_cast<unsigned>(ts.tv_nsec / 1000000);
}
inline unsigned long ThreadId() { return static_cast<unsigned long>(syscall(SYS_gettid)); }
inline unsigned long& LastErrorRef() { static thread_local unsigned long e; return e; }
inline unsigned long LastError() { return LastErrorRef(); }
inline bool Fail() { LastErrorRef() = static_cast<unsigned long>(errno); return false; }
inline const char* ErrText(unsigned long e) {
    static thread_local char b[256];
    snprintf(b, sizeof b, "%s", strerror(static_cast<int>(e)));
    return b;
}
inline int StrICmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int StrNICmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }

inline bool Exists(const char* path) { struct stat st; return stat(path, &st) == 0; }
inline bool IsDir(const char* path) { struct stat st; return stat(path, &st) == 0 && S_ISDIR(st.st_mode); }
inline bool Rename(const char* from, const char* to, bool replace) {
    if (!replace && Exists(to)) { errno = EEXIST; return Fail(); }   // (as Windows' MoveFile: never over a folder that is there)
    return rename(from, to) == 0 || Fail();
}
inline void Remove(const char* path) { unlink(path); }
// Sorted by name (readdir has no order; Windows lists by name too)
inline bool List(const char* dir, bool dirs, const char* ext, std::vector<std::string>& out) {
    DIR* d = opendir(dir);
    if (!d) return Fail();
    size_t el = strlen(ext), from = out.size();
    while (dirent* e = readdir(d)) {
        const char* n = e->d_name;
        if (n[0] == '.' && (dirs || !n[1] || (n[1] == '.' && !n[2]))) continue;
        std::string full = std::string(dir) + "/" + n;
        if (dirs) { if (!IsDir(full.c_str())) continue; }
        else {
            size_t nl = strlen(n);
            // ".dll" matches in any case, as LoadLib sends it to the PE loader (a mod folder may hold HUD.DLL); the rest is exact
            bool same = !strcmp(ext, ".dll") ? !strcasecmp(n + nl - el, ext) : !strcmp(n + nl - el, ext);
            if (nl <= el || !same || IsDir(full.c_str())) continue;
        }
        out.push_back(n);
    }
    closedir(d);
    std::sort(out.begin() + static_cast<long>(from), out.end());
    return true;
}
inline bool ExePath(char* out, size_t cap) {
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0) { out[0] = 0; return false; }
    out[n] = 0;
    return strrchr(out, '/') != nullptr;
}
inline bool ModuleOf(const void* addr, char* path, size_t cap, uint64_t* base) {
    if (pe::ModuleOf(addr, path, cap, base)) return true;   // (a PE mod's image is not in dladdr's list)
    Dl_info di{};
    if (!dladdr(addr, &di) || !di.dli_fbase) return false;
    if (di.dli_fname && di.dli_fname[0]) snprintf(path, cap, "%s", di.dli_fname);
    else ExePath(path, cap);   // (the main program has no name in dladdr's answer)
    if (base) *base = reinterpret_cast<uint64_t>(di.dli_fbase);
    return true;
}

// A path ending in .dll goes to the PE back end (linux/pe/), anything else to dlopen.
// RTLD_LOCAL: two mods' copies of Dear ImGui (each mod links its own) never bind to each other
inline void* LoadLib(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap) {
    size_t n = strlen(path);
    if (n >= 4 && !strcasecmp(path + n - 4, ".dll")) {
        const pe::Guard guard = {CrashGuardOn, CrashGuardOff};   // (a DllMain that faults is named and refuses the DLL)
        return pe::Load(path, log, logCap, reason, reasonCap, how, howCap, guard);
    }
    if (how && howCap) how[0] = 0;
    void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char* e = dlerror();
        snprintf(log, logCap, "%s", e ? e : "no text for it");
        snprintf(reason, reasonCap, "%s", e ? e : "no text for it");
    }
    return h;
}
inline void* LibSym(void* lib, const char* name) { return pe::IsHandle(lib) ? pe::Sym(lib, name) : dlsym(lib, name); }
inline void FreeLib(void* lib) { if (pe::IsHandle(lib)) pe::Unload(lib); else dlclose(lib); }   // (a PE image stays mapped; its TLS slot goes back)
// On unless HSML_LINUX_DLL is exactly "0" (unset, empty or any other value: on)
inline bool LibFallbackOn() { const char* v = getenv("HSML_LINUX_DLL"); return !(v && !strcmp(v, "0")); }

inline uint64_t PageSize() { return static_cast<uint64_t>(sysconf(_SC_PAGESIZE)); }
inline uint64_t AllocGranularity() { return 0x10000; }   // (as Windows: 64 KB, so a region never overlaps a page of another)
inline void* AllocAt(uint64_t at, size_t n) {
    void* p = mmap(reinterpret_cast<void*>(at), n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (reinterpret_cast<uint64_t>(p) != at) { munmap(p, n); return nullptr; }
    return p;
}
inline void CodePage(void* page, size_t n, bool writable) {
    mprotect(page, n, PROT_READ | PROT_EXEC | (writable ? PROT_WRITE : 0));
    if (!writable) __builtin___clear_cache(static_cast<char*>(page), static_cast<char*>(page) + n);
}
// mprotect works on whole pages: those the first bytes touch. Code pages are read + execute, so that is what they get back
inline bool MakeWritable(void* p, size_t n, unsigned long* old) {
    uint64_t ps = PageSize(), a = reinterpret_cast<uint64_t>(p) & ~(ps - 1), e = (reinterpret_cast<uint64_t>(p) + n + ps - 1) & ~(ps - 1);
    *old = PROT_READ | PROT_EXEC;
    return mprotect(reinterpret_cast<void*>(a), e - a, PROT_READ | PROT_WRITE | PROT_EXEC) == 0 || Fail();
}
inline void Restore(void* p, size_t n, unsigned long old) {
    uint64_t ps = PageSize(), a = reinterpret_cast<uint64_t>(p) & ~(ps - 1), e = (reinterpret_cast<uint64_t>(p) + n + ps - 1) & ~(ps - 1);
    mprotect(reinterpret_cast<void*>(a), e - a, static_cast<int>(old));
    __builtin___clear_cache(static_cast<char*>(p), static_cast<char*>(p) + n);
}
// The main program: the first object dl_iterate_phdr reports (its load bias; 0 for an exe that is not a PIE)
inline int MainPhdr(dl_phdr_info* i, size_t, void* u) { *static_cast<dl_phdr_info*>(u) = *i; return 1; }
inline uint64_t MainBase() { dl_phdr_info i{}; dl_iterate_phdr(MainPhdr, &i); return i.dlpi_addr; }
inline uint64_t& MappedLo() { static uint64_t v; return v; }   // (MapImage's image: its range, set there)
inline uint64_t& MappedHi() { static uint64_t v; return v; }
inline void ImageRange(uint64_t base, uint64_t* lo, uint64_t* hi) {
    if (MappedHi() && base == MappedLo()) { *lo = MappedLo(); *hi = MappedHi(); return; }
    dl_phdr_info i{}; dl_iterate_phdr(MainPhdr, &i);
    *lo = ~0ull; *hi = 0;
    for (int k = 0; k < i.dlpi_phnum; k++) if (i.dlpi_phdr[k].p_type == PT_LOAD) {
        *lo = std::min<uint64_t>(*lo, base + i.dlpi_phdr[k].p_vaddr);
        *hi = std::max<uint64_t>(*hi, base + i.dlpi_phdr[k].p_vaddr + i.dlpi_phdr[k].p_memsz);
    }
    if (!*hi) *lo = 0;
}
// The ELF's PT_LOAD segments at base + p_vaddr, as the dynamic loader places them (read-only, nothing runs), so the
// symbols' st_value + base point at their bytes. base is where vaddr 0 would be
inline bool MapImage(const char* path, uint64_t* base, char* err, size_t cap) {
    auto fail = [&]() { snprintf(err, cap, "error %d, %s", errno, strerror(errno)); return false; };
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fail();
    Elf64_Ehdr eh;
    if (pread(fd, &eh, sizeof eh, 0) != static_cast<ssize_t>(sizeof eh) || memcmp(eh.e_ident, ELFMAG, SELFMAG) || eh.e_ident[EI_CLASS] != ELFCLASS64) {
        close(fd); snprintf(err, cap, "error 0, not a 64-bit ELF file"); return false;
    }
    std::vector<Elf64_Phdr> ph(eh.e_phnum);
    if (pread(fd, ph.data(), sizeof(Elf64_Phdr) * eh.e_phnum, static_cast<off_t>(eh.e_phoff)) < 0) { int e = errno; close(fd); errno = e; return fail(); }
    uint64_t ps = PageSize(), lo = ~0ull, hi = 0;
    for (auto& p : ph) if (p.p_type == PT_LOAD) { lo = std::min<uint64_t>(lo, p.p_vaddr & ~(ps - 1)); hi = std::max<uint64_t>(hi, p.p_vaddr + p.p_memsz); }
    if (!hi) { close(fd); snprintf(err, cap, "error 0, no PT_LOAD segment"); return false; }
    void* r = mmap(nullptr, hi - lo, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);   // the span (.bss: zeros)
    if (r == MAP_FAILED) { int e = errno; close(fd); errno = e; return fail(); }
    uint64_t b = reinterpret_cast<uint64_t>(r) - lo;
    for (auto& p : ph) if (p.p_type == PT_LOAD && p.p_filesz) {
        uint64_t va = p.p_vaddr & ~(ps - 1), skip = p.p_vaddr - va;
        if (mmap(reinterpret_cast<void*>(b + va), p.p_filesz + skip, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd,
                 static_cast<off_t>(p.p_offset - skip)) == MAP_FAILED) { int e = errno; close(fd); errno = e; return fail(); }
    }
    close(fd);
    *base = b; MappedLo() = b + lo; MappedHi() = b + hi;
    return true;
}

// sigaction for the fatal signals while an HsmlInit runs, on a stack of its own (a stack overflow has none left). The
// handler reports, puts the earlier handlers back and returns: the instruction faults again and the process ends as it
// would without HSML (or the port's own handler takes it)
struct CrashState { CrashReport report; struct sigaction old[4]; stack_t oldStack; bool stack; };
inline CrashState& Crash() { static CrashState s; return s; }
constexpr int kCrashSig[4] = {SIGSEGV, SIGILL, SIGBUS, SIGFPE};
inline void CrashRestore() {
    for (int i = 0; i < 4; i++) sigaction(kCrashSig[i], &Crash().old[i], nullptr);
}
inline void CrashHandler(int sig, siginfo_t* si, void* uc) {
    CrashRestore();
    uint64_t at = static_cast<uint64_t>(static_cast<ucontext_t*>(uc)->uc_mcontext.gregs[REG_RIP]), off = at, mb = 0;
    char path[HS_PATH] = "no module";
    if (ModuleOf(reinterpret_cast<void*>(at), path, sizeof path, &mb)) off = at - mb;
    const char* file = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    const char* what = sig == SIGSEGV ? "segmentation fault" : sig == SIGILL ? "illegal instruction" : sig == SIGBUS ? "bus error" : "arithmetic error";
    char text[160];
    snprintf(text, sizeof text, "signal %d (%s, address %llx)", sig, what, static_cast<unsigned long long>(reinterpret_cast<uint64_t>(si->si_addr)));
    if (Crash().report) Crash().report(text, at, file, off);
}
inline void* CrashGuardOn(CrashReport report) {
    static char altStack[65536];
    CrashState& c = Crash();
    c.report = report;
    stack_t st{}; st.ss_sp = altStack; st.ss_size = sizeof altStack;
    c.stack = sigaltstack(&st, &c.oldStack) == 0;
    struct sigaction sa{};
    sa.sa_sigaction = CrashHandler; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&sa.sa_mask);
    for (int i = 0; i < 4; i++) sigaction(kCrashSig[i], &sa, &c.old[i]);
    return &c;
}
inline void CrashGuardOff(void* guard) {
    if (!guard) return;
    CrashRestore();
    if (Crash().stack) sigaltstack(&Crash().oldStack, nullptr);
    Crash().report = nullptr;
}

// An abstract socket named after the process, held open for its life (closed on exec: the port's restart re-executes
// itself in the same process, and its new core must get true again)
inline bool FirstInProcess() {
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return true;   // (no socket: as if first; stage 0 starts the core once anyway)
    sockaddr_un a{}; a.sun_family = AF_UNIX;
    int n = snprintf(a.sun_path + 1, sizeof a.sun_path - 1, "hsml-%d", static_cast<int>(getpid()));
    if (bind(s, reinterpret_cast<sockaddr*>(&a), static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + n)) == 0) return true;
    close(s);
    return false;
}

}  // namespace os

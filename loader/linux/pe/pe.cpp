// HSML core, Linux: the PE back end (pe.hpp). image.cpp maps the file, shims.cpp binds its imports, winabi.cpp bridges
// the two calling conventions. This file loads a DLL (Load), keeps the registry of what is loaded, and hands a DLL its
// HsmlApi: version 4, with only Log working yet; every other function is a bridge that says "not available yet".
#include "pe.hpp"

#include <setjmp.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>

#include "../../../hsml.h"
#include "image.hpp"
#include "shims.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

constexpr size_t kMaxModules = 64;

struct Module {
    uint64_t base = 0, size = 0;   // the mapping (read by the crash handler: written before g_count counts the slot)
    char path[512] = {};
    uint32_t initRva = 0;          // HsmlInit, 0: none
    HsmlApi winApi;                // what the DLL gets: kept, a DLL may keep the pointer
};
Module g_mods[kMaxModules];
std::atomic<size_t> g_count{0};
std::mutex g_loadMu;

void (*g_coreLog)(const char* mod, const char* text);   // the core's Log, for the bridges

// ---- the API's functions that are not bridged yet: log the call, return 0 -----------------------------------------
enum Field { fHostOf, fHook, fHostSym, fHookHost, fMenuRegister, fMenuOpenPage, fMenuIsOpen, fMenuTakesPad, fLogLevel, kFields };
const char* const kFieldName[kFields] = {"HostOf", "Hook", "HostSym", "HookHost", "MenuRegister", "MenuOpenPage", "MenuIsOpen", "MenuTakesPad", "LogLevel"};
// (one function per field, so each thunk knows its name; the arguments are ignored: a System V function may be called
// with more than it reads, and the result is 0 for every signature in the API)
template <int F> uint64_t NotAvailable() {
    char t[96];
    snprintf(t, sizeof t, "%s: not available yet", kFieldName[F]);
    if (g_coreLog) g_coreLog(nullptr, t);
    return 0;
}
// Fills the thunks still missing (a null from a full pool is tried again at the next call); false: some are still null
template <int... F> bool FillBridges(void** t, std::integer_sequence<int, F...>) {
    bool all = true;
    ((t[F] = t[F] ? t[F] : make_win_thunk(reinterpret_cast<const void*>(&NotAvailable<F>)), all = all && t[F]), ...);
    return all;
}

// ---- HsmlInit: the System V entry handed to the core, one per registry slot ---------------------------------------
int RunInit(size_t slot, const HsmlApi* core, const char* dir) {
    Module& m = g_mods[slot];
    if (!core) return 0;
    g_coreLog = core->Log;
    static std::mutex bridgeMu;
    static void* br[kFields];
    {
        std::lock_guard<std::mutex> g(bridgeMu);
        if (!FillBridges(br, std::make_integer_sequence<int, kFields>())) { core->Log(nullptr, (std::string("pe: ") + thunk_failure()).c_str()); return 0; }
    }
    m.winApi = *core;
    m.winApi.Log = reinterpret_cast<decltype(m.winApi.Log)>(make_win_thunk(reinterpret_cast<const void*>(core->Log)));
    m.winApi.HostOf = reinterpret_cast<decltype(m.winApi.HostOf)>(br[fHostOf]);
    m.winApi.Hook = reinterpret_cast<decltype(m.winApi.Hook)>(br[fHook]);
    m.winApi.HostSym = reinterpret_cast<decltype(m.winApi.HostSym)>(br[fHostSym]);
    m.winApi.HookHost = reinterpret_cast<decltype(m.winApi.HookHost)>(br[fHookHost]);
    m.winApi.MenuRegister = reinterpret_cast<decltype(m.winApi.MenuRegister)>(br[fMenuRegister]);
    m.winApi.MenuOpenPage = reinterpret_cast<decltype(m.winApi.MenuOpenPage)>(br[fMenuOpenPage]);
    m.winApi.MenuIsOpen = reinterpret_cast<decltype(m.winApi.MenuIsOpen)>(br[fMenuIsOpen]);
    m.winApi.MenuTakesPad = reinterpret_cast<decltype(m.winApi.MenuTakesPad)>(br[fMenuTakesPad]);
    m.winApi.LogLevel = reinterpret_cast<decltype(m.winApi.LogLevel)>(br[fLogLevel]);
    if (!m.winApi.Log) { core->Log(nullptr, (std::string("pe: ") + thunk_failure()).c_str()); return 0; }
    if (!teb_ensure()) { core->Log(nullptr, "pe: cannot set up the fake TEB for this thread (arch_prctl)"); return 0; }
    return static_cast<int>(win_callv(reinterpret_cast<const void*>(m.base + m.initRva), &m.winApi, dir));
}
template <size_t K> int Entry(const HsmlApi* core, const char* dir) { return RunInit(K, core, dir); }
template <size_t... K> const void* const* Entries(std::index_sequence<K...>) {
    static const void* const t[kMaxModules] = {reinterpret_cast<const void*>(&Entry<K>)...};
    return t;
}

// ---- DllMain under the os layer's crash guard ----------------------------------------------------------------------
// A fault inside DllMain would end the process with the last log line "<dll>: loading ..." and no name. The guard's
// report (in the signal handler, on the faulting thread) jumps back here, and Load refuses the DLL. Only DllMain's own
// frames are skipped; whatever it left half done in its own image goes away with the image. A fault on another thread
// is not ours: the report returns and the process ends as it would without HSML. Loads are serialised (g_loadMu), so
// one jump buffer will do.
sigjmp_buf g_dmJmp;
std::atomic<long> g_dmTid{0};
struct DmFault { char what[160]; char file[256]; uint64_t off; };   // (kept apart: the text is built once, never parsed)
DmFault g_dmFault;
void DllMainCrash(const char* what, uint64_t at, const char* file, uint64_t off) {
    if (g_dmTid.load() != syscall(SYS_gettid)) return;
    snprintf(g_dmFault.what, sizeof g_dmFault.what, "%s", what);
    snprintf(g_dmFault.file, sizeof g_dmFault.file, "%s", file ? file : "?");
    g_dmFault.off = off;
    (void)at;
    siglongjmp(g_dmJmp, 1);
}
// true: DllMain returned (its value in r); false: it faulted (crash = what and where)
bool __attribute__((noinline)) RunDllMain(uint8_t* entry, uint8_t* base, const Guard& guard, uint64_t& r, DmFault& crash) {
    void* gd = guard.on(DllMainCrash);
    g_dmTid.store(syscall(SYS_gettid));
    volatile bool returned = false;
    if (sigsetjmp(g_dmJmp, 1) == 0) {
        r = win_callv(entry, base, 1, 0);
        returned = true;
    }
    g_dmTid.store(0);
    guard.off(gd);
    if (!returned) crash = g_dmFault;
    return returned;
}

void fail(char* log, size_t logCap, char* reason, size_t reasonCap, const std::string& why) {
    snprintf(log, logCap, "%s", why.c_str());
    snprintf(reason, reasonCap, "%s", why.c_str());
}

}  // namespace

void* Load(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap, const Guard& guard) {
    if (how && howCap) how[0] = 0;
    std::string err;
    std::vector<uint8_t> file;
    if (!ReadFile(path, kMaxFile, file, err)) { fail(log, logCap, reason, reasonCap, err); return nullptr; }
    Mapped img;
    if (!Map(file.data(), file.size(), img, err)) { fail(log, logCap, reason, reasonCap, err); return nullptr; }
    file.clear(); file.shrink_to_fit();
    // every import is resolved before any code of the DLL runs; the first that is not known refuses it, by name
    for (const Import& imp : img.imports) {
        if (IsUnwinder(imp.name)) { fail(log, logCap, reason, reasonCap, "import " + imp.display() + " is not supported (exception unwinding)"); return nullptr; }
        bool bridgeFail = false;
        void* fn = Resolve(imp, bridgeFail);
        if (!fn) { fail(log, logCap, reason, reasonCap, bridgeFail ? std::string(thunk_failure()) : "import " + imp.display() + " is not supported"); return nullptr; }
        memcpy(img.base + imp.iatRva, &fn, sizeof fn);
    }
    std::lock_guard<std::mutex> g(g_loadMu);
    size_t slot = g_count.load();
    if (slot >= kMaxModules) { fail(log, logCap, reason, reasonCap, "too many DLL mods"); return nullptr; }
    Module& m = g_mods[slot];
    uint32_t initRva = 0;
    if (!FindExport(img, "HsmlInit", initRva)) initRva = 0;
    // HSML calls it: it must be code, as the entry point must be (a data section or a gap would crash the host)
    if (initRva && !InCode(img, initRva)) { fail(log, logCap, reason, reasonCap, "HsmlInit export not in an executable section"); return nullptr; }
    std::string perr, wx;
    if (!Protect(img, perr, wx)) { fail(log, logCap, reason, reasonCap, perr); return nullptr; }
    m.base = reinterpret_cast<uint64_t>(img.base); m.size = img.size;
    snprintf(m.path, sizeof m.path, "%s", path);
    // registered before DllMain runs (it may be the code that faults: the crash handler names <dll>+0x<offset> from
    // the registry); a refusal takes it back out
    g_count.store(slot + 1, std::memory_order_release);
    auto refuse = [&](const std::string& why, const std::string& player) {
        g_count.store(slot, std::memory_order_release);
        m.base = m.size = 0;
        fail(log, logCap, reason, reasonCap, why);
        if (!player.empty()) snprintf(reason, reasonCap, "%s", player.c_str());
        return nullptr;   // (the image unmaps with img: no code of it runs again)
    };
    if (img.entry) {
        // DllMain(hinst, DLL_PROCESS_ATTACH, 0); FALSE refuses the load
        uint64_t r = 0;
        DmFault crash;
        if (!RunDllMain(img.base + img.entry, img.base, guard, r, crash)) {
            char where[320];
            snprintf(where, sizeof where, "%s+0x%llx", crash.file, static_cast<unsigned long long>(crash.off));
            return refuse(std::string("DllMain crashed: ") + crash.what + " at " + where, std::string("DllMain crashed at ") + where);
        }
        if (!teb_current()) return refuse("cannot set up the fake TEB (arch_prctl)", "");
        if (!(static_cast<uint32_t>(r))) return refuse("DllMain returned FALSE", "");
    }
    m.initRva = initRva;
    img.Release();   // stays mapped: a DLL is never unloaded
    if (how && howCap) {
        snprintf(how, howCap, "loaded through the PE loader");
        // (mapped as the file asks; only said)
        if (!wx.empty()) snprintf(how + strlen(how), howCap - strlen(how), " (section%s %s %s both writable and executable)", wx.find(',') == std::string::npos ? "" : "s", wx.c_str(), wx.find(',') == std::string::npos ? "is" : "are");
    }
    return &m;
}

bool IsHandle(const void* h) {
    auto p = reinterpret_cast<uintptr_t>(h);
    auto lo = reinterpret_cast<uintptr_t>(&g_mods[0]), hi = reinterpret_cast<uintptr_t>(&g_mods[kMaxModules]);
    return p >= lo && p < hi && (p - lo) % sizeof(Module) == 0;
}

void* Sym(void* h, const char* name) {
    if (!IsHandle(h) || !name || strcmp(name, "HsmlInit")) return nullptr;
    Module* m = static_cast<Module*>(h);
    if (!m->initRva) return nullptr;
    return const_cast<void*>(Entries(std::make_index_sequence<kMaxModules>())[m - g_mods]);
}

bool ModuleOf(const void* addr, char* path, size_t cap, uint64_t* base) {
    uint64_t a = reinterpret_cast<uint64_t>(addr);
    size_t n = g_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) {
        const Module& m = g_mods[i];
        if (a >= m.base && a - m.base < m.size) {
            if (path && cap) snprintf(path, cap, "%s", m.path);
            if (base) *base = m.base;
            return true;
        }
    }
    return false;
}

}  // namespace pe

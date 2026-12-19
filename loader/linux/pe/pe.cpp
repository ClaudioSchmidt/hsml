// HSML core, Linux: the PE back end (pe.hpp). image.cpp maps the file, shims.cpp binds its imports, winabi.cpp bridges
// the two calling conventions. This file loads a DLL (Load), keeps the registry of what is loaded, and hands a DLL its
// HsmlApi: the core's own v4 table, every function behind a bridge a Windows x64 caller can use. Hook and HookHost take
// the DLL's detour, make it callable from System V code (the game's, through the core's patch) and hand the DLL its
// trampoline made callable from Windows code; HostSym and HostOf do the same for the function they find; the rest forward.
// Only integer and pointer arguments and results cross: a float argument would sit in xmm0-3 on one side and in xmm0-7
// on the other, and no bridge here moves it (the API has none; a hooked function with float arguments is not served).
#include "pe.hpp"

#include <setjmp.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <link.h>

#include <atomic>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>

#include "../../../hsml.h"
#include "files.hpp"
#include "unwind.hpp"
#include "image.hpp"
#include "shims.hpp"
#include "tls.hpp"
#include "winfs.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

constexpr size_t kMaxModules = 64;

struct Module {
    uint64_t base = 0, size = 0;   // the mapping (read by the crash handler: written before g_count counts the slot)
    char path[512] = {};
    uint32_t initRva = 0;          // HsmlInit, 0: none
    uint32_t expDir = 0, expSize = 0;   // its export directory (GetProcAddress), written before g_count counts the slot
    int tlsSlot = -1;              // its static TLS slot, -1: none (or given back). Inactive until the core accepts the module.
    HsmlApi winApi;                // what the DLL gets: kept, a DLL may keep the pointer
    std::string root;              // its mod folder (<folder>/hsml/<x>.dll): a root of the file calls while the DLL is loaded, empty: none
};
Module g_mods[kMaxModules];
std::atomic<size_t> g_count{0};
std::mutex g_loadMu;
std::mutex g_rootMu;   // guards every read and write of Module::root (ModuleRootOf reads it from any thread)
// Gives the module's file root back (to the mapper) and forgets it.
void DropRoot(Module& m) {
    std::lock_guard<std::mutex> g(g_rootMu);
    if (!m.root.empty()) { fs_remove_root(m.root); m.root.clear(); }
}

const HsmlApi* g_core;   // the core's table: what the bridges call (set by the first HsmlInit; it never moves)

// ---- Windows-callable thunks for the core's functions ---------------------------------------------------------------
// One thunk per function, made when first asked for and kept for the life of the process (the pool never gives one
// back). The reverse map lets HookHost tell a thunk from HostSym back into the function it stands for.
std::mutex g_thunkMu;
std::map<uint64_t, void*> g_thunkOf;     // function -> its Windows-callable thunk
std::map<uint64_t, uint64_t> g_funcOf;   // thunk -> function
void* WinThunkFor(const void* fn) {
    std::lock_guard<std::mutex> g(g_thunkMu);
    auto it = g_thunkOf.find(reinterpret_cast<uint64_t>(fn));
    if (it != g_thunkOf.end()) return it->second;
    void* t = make_win_thunk(fn);
    if (!t) return nullptr;   // (not cached: the next ask tries again)
    g_thunkOf[reinterpret_cast<uint64_t>(fn)] = t;
    g_funcOf[reinterpret_cast<uint64_t>(t)] = reinterpret_cast<uint64_t>(fn);
    return t;
}
uint64_t FunctionOfThunk(uint64_t a) {
    std::lock_guard<std::mutex> g(g_thunkMu);
    auto it = g_funcOf.find(a);
    return it == g_funcOf.end() ? a : it->second;
}
void Say(const char* what) { if (g_core) g_core->Log(nullptr, (std::string("pe: ") + what).c_str()); }

// true: addr lies in an executable segment of a loaded object (a function; anything else HostSym finds is data)
bool IsCode(uint64_t addr) {
    struct Q { uint64_t a; bool code; } q = {addr, false};
    dl_iterate_phdr([](dl_phdr_info* i, size_t, void* p) {
        Q* q = static_cast<Q*>(p);
        for (int k = 0; k < i->dlpi_phnum; k++) {
            const ElfW(Phdr)& h = i->dlpi_phdr[k];
            uint64_t lo = i->dlpi_addr + h.p_vaddr;
            if (h.p_type == PT_LOAD && (h.p_flags & PF_X) && q->a >= lo && q->a - lo < h.p_memsz) { q->code = true; return 1; }
        }
        return 0;
    }, &q);
    return q.code;
}

// ---- the bridges: System V functions a DLL reaches through a Windows-callable thunk -----------------------------------
// Hook and HookHost: the DLL's detour is Windows code, so the core gets a thunk that calls it; what the core hands back
// (the game's own function, or the detour of the mod before this one) is System V code, so the DLL gets a thunk that
// calls that. A refusal is 0, as for a .so. Limits of a detour: integer or pointer arguments only, no floats; the
// detour sees up to 12 of them (winabi.cpp, hsml_sysv_entry), and its call of the trampoline passes on 8 (hsml_win_entry);
// a function with more arguments, or with float arguments, is miscalled. A null detour is refused before
// anything is hooked. The pool must have room for both thunks before the core hooks (the hook cannot be taken back out
// through the API), so a full pool fails the call cleanly; only another thread making thunks between the check and
// the two makes (HostSym from a mod's own thread, while HsmlInit runs) could still leave a hook with no trampoline
// thunk, and then the answer is 0 and a HsmlInit that returns 0 on it has its hooks taken out.
void* BridgeHook(const char* mod, uint64_t target, void* winDetour, bool host) {
    if (!winDetour) { Say("Hook refused: the detour is null"); return nullptr; }
    if (thunk_room() < 2) { Say(thunk_failure()); return nullptr; }
    void* detour = make_sysv_thunk(winDetour);
    if (!detour) { Say(thunk_failure()); return nullptr; }
    void* tramp = host ? g_core->HookHost(mod, FunctionOfThunk(target), detour) : g_core->Hook(mod, target, detour);
    if (!tramp) return nullptr;
    void* t = WinThunkFor(tramp);
    if (!t) Say(thunk_failure());
    return t;
}
void* BrHook(const char* mod, uint64_t guest, void* detour) { return BridgeHook(mod, guest, detour, false); }
void* BrHookHost(const char* mod, uint64_t host, void* detour) { return BridgeHook(mod, host, detour, true); }
// The host's own a64_lookup (what the core's HostSym found), where A64Lookup below can reach it: set by every
// HostSym("a64_lookup") to the same value (the core's answer never changes), read by the wrapper from any thread.
std::atomic<uint64_t> g_a64Lookup{0};
// The host function for a guest address as BrHostOf hands it out: callable from Windows code, 0 stays 0, a pointer that
// is not code comes back as it is, and a full thunk pool is logged and answers 0.
uint64_t WinCallable(uint64_t a) {
    if (!a || !IsCode(a)) return a;
    void* t = WinThunkFor(reinterpret_cast<const void*>(a));
    if (!t) { Say(thunk_failure()); return 0; }
    return reinterpret_cast<uint64_t>(t);
}
// a64_lookup is the one host function mods use whose result is itself a function they call (with the Windows ABI), so
// the DLL gets a System V wrapper behind a thunk that makes the result Windows-callable too, as HostOf does.
uint64_t A64Lookup(uint64_t guest) {
    uint64_t real = g_a64Lookup.load(std::memory_order_acquire);
    if (!real) return 0;
    return WinCallable(reinterpret_cast<uint64_t (*)(uint64_t)>(real)(guest));
}
// HostSym: a function comes back callable from Windows code, data (the guest's base, say) as it is
uint64_t BrHostSym(const char* name) {
    uint64_t a = g_core->HostSym(name);
    if (!a || !IsCode(a)) return a;
    if (std::strcmp(name, "a64_lookup") == 0) {
        g_a64Lookup.store(a, std::memory_order_release);
        a = reinterpret_cast<uint64_t>(&A64Lookup);
    }
    return WinCallable(a);
}
// HostOf: the host function for a guest address, as HostSym's functions are (callable from Windows code; 0 stays 0).
// A pointer the core hands back that is not code is returned as it is.
uint64_t BrHostOf(uint64_t guest) {
    uint64_t a = g_core->HostOf(guest);
    if (!a || !IsCode(a)) return a;
    void* t = WinThunkFor(reinterpret_cast<const void*>(a));
    if (!t) { Say(thunk_failure()); return 0; }
    return reinterpret_cast<uint64_t>(t);
}
// The menu's pages hold pointers to code in the DLL (Draw, Overlay: Windows functions, and the core would call them as
// System V ones) and no DLL page is shown: register and open succeed, and nothing of their arguments is read.
int BrMenuRegister(const char*, const HsmlMenuPage*) { return 1; }
void BrMenuOpenPage(const char*) {}

// ---- HsmlInit: the System V entry handed to the core, one per registry slot ---------------------------------------
int RunInit(size_t slot, const HsmlApi* core, const char* dir) {
    Module& m = g_mods[slot];
    if (!core) return 0;
    g_core = core;
    m.winApi = *core;
    auto bridge = [&](auto& field, const void* fn) {
        void* t = WinThunkFor(fn);
        field = reinterpret_cast<std::remove_reference_t<decltype(field)>>(t);
        return t != nullptr;
    };
    bool ok = bridge(m.winApi.HostOf, reinterpret_cast<const void*>(&BrHostOf))
        && bridge(m.winApi.Log, reinterpret_cast<const void*>(core->Log))
        && bridge(m.winApi.Hook, reinterpret_cast<const void*>(&BrHook))
        && bridge(m.winApi.HostSym, reinterpret_cast<const void*>(&BrHostSym))
        && bridge(m.winApi.HookHost, reinterpret_cast<const void*>(&BrHookHost))
        && bridge(m.winApi.MenuRegister, reinterpret_cast<const void*>(&BrMenuRegister))
        && bridge(m.winApi.MenuOpenPage, reinterpret_cast<const void*>(&BrMenuOpenPage))
        && bridge(m.winApi.MenuIsOpen, reinterpret_cast<const void*>(core->MenuIsOpen))
        && bridge(m.winApi.MenuTakesPad, reinterpret_cast<const void*>(core->MenuTakesPad))
        && bridge(m.winApi.LogLevel, reinterpret_cast<const void*>(core->LogLevel));
    if (!ok) { Say(thunk_failure()); return 0; }
    if (!teb_ensure()) { Say("cannot set up the fake TEB for this thread (arch_prctl)"); return 0; }
    return static_cast<int>(win_callv(reinterpret_cast<const void*>(m.base + m.initRva), &m.winApi, dir));
}
// The slot's TLS goes live before HsmlInit runs, as a DLL's static TLS is live before its entry point on Windows: a thread the
// DLL starts inside HsmlInit (a std::thread that init joins, say) gets its own thread_local block and DLL_THREAD_ATTACH, and
// init can wait for it without a deadlock. (Holding such a thread until the core's verdict would deadlock exactly there.)
// The core's verdict then decides what stays: turned down, no callback of the DLL runs again. If no thread but the init thread
// attached, the slot goes back. If another thread attached (one the DLL started and that still runs), the slot stays marked
// inactive with every TLS block kept (tls_refuse): freeing a block under a running thread would be a use after free. The
// asymmetry is accepted: such a thread gets no DLL_THREAD_DETACH. (The image stays mapped either way, so a thread that is
// still inside it never runs on unmapped pages.)
int RunInitGuarded(size_t slot, const HsmlApi* core, const char* dir) {
    Module& m = g_mods[slot];
    if (m.tlsSlot >= 0) tls_activate(m.tlsSlot);
    int r = RunInit(slot, core, dir);
    if (m.tlsSlot >= 0 && !static_cast<uint32_t>(r)) { tls_refuse(m.tlsSlot); m.tlsSlot = -1; }
    // A module the core turned down is not a file root any more either (the core keeps its image mapped but never calls
    // Unload for it).
    if (!static_cast<uint32_t>(r)) DropRoot(m);
    return r;
}
template <size_t K> int Entry(const HsmlApi* core, const char* dir) { return RunInitGuarded(K, core, dir); }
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
// The DLL's first entry: its TLS callbacks with DLL_PROCESS_ATTACH (when it has a TLS slot), then DllMain (when it has an
// entry point), both under the guard.
// true: they returned (DllMain's value in r, 1 without a DllMain); false: one faulted (crash = what and where)
bool __attribute__((noinline)) RunDllMain(uint8_t* entry, uint8_t* base, int tlsSlot, const Guard& guard, uint64_t& r, DmFault& crash) {
    void* gd = guard.on(DllMainCrash);
    g_dmTid.store(syscall(SYS_gettid));
    volatile bool returned = false;
    if (sigsetjmp(g_dmJmp, 1) == 0) {
        r = 1;
        if (tlsSlot >= 0) tls_process_attach(tlsSlot);
        if (entry) r = win_callv(entry, base, 1, 0);
        returned = true;
    }
    g_dmTid.store(0);
    guard.off(gd);
    if (!returned) crash = g_dmFault;
    return returned;
}

// A TLS slot taken by a load that is not (yet) accepted: given back on every way out but the accepted one.
struct TlsHold {
    int slot = -1;
    bool kept = false;
    ~TlsHold() { if (slot >= 0 && !kept) tls_release(slot); }
};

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
    // static TLS: the slot's number goes into the image's _tls_index before any of its code runs
    TlsHold tls;
    if (img.tls.present || img.entry) {   // (a DLL without TLS but with an entry point gets an empty slot: DllMain's thread notifications hang off it)
        std::vector<uint64_t> cbs;
        if (img.tls.present) for (uint32_t rva : img.tls.callbackRvas) cbs.push_back(reinterpret_cast<uint64_t>(img.base + rva));
        if (img.tls.present) tls.slot = tls_register(img.base + img.tls.dataRva, img.tls.dataSize, img.tls.zeroFill, img.tls.align, cbs, reinterpret_cast<uint64_t>(img.base), err);
        else tls.slot = tls_register(nullptr, 0, 0, 16, cbs, reinterpret_cast<uint64_t>(img.base), err);
        if (tls.slot < 0) { fail(log, logCap, reason, reasonCap, err); return nullptr; }
        if (img.tls.present) {
            uint32_t index = static_cast<uint32_t>(tls.slot);
            memcpy(img.base + img.tls.indexRva, &index, sizeof index);
        }
        if (img.entry) tls_set_entry(tls.slot, reinterpret_cast<uint64_t>(img.base + img.entry));
    }
    m.base = reinterpret_cast<uint64_t>(img.base); m.size = img.size;
    m.expDir = img.dirRva[0]; m.expSize = img.dirSize[0];   // (the export directory is entry 0)
    // the DLL's files: its own mod folder (the folder above hsml/, taken from the path HSML was given, not from where a symlinked
    // DLL really lies) is a root of the file calls before any of its code runs. A DLL whose real file lies outside that folder
    // (a symlink to somewhere else) is refused: its folder would say nothing about what it may touch.
    {
        std::string dir = path;
        for (int up = 0; up < 2 && !dir.empty(); up++) { size_t k = dir.rfind('/'); dir.resize(k == std::string::npos ? 0 : k); }
        char* rd = dir.empty() ? nullptr : realpath(dir.c_str(), nullptr);
        char* rp = realpath(path, nullptr);
        std::string folder = rd ? rd : "", file = rp ? rp : "";
        free(rd); free(rp);
        if (!folder.empty() && folder != "/" && !(file.size() > folder.size() && file.compare(0, folder.size(), folder) == 0 && file[folder.size()] == '/')) {
            m.base = m.size = 0;
            fail(log, logCap, reason, reasonCap, "the DLL's real file lies outside its mod folder (a symlink): not loaded");
            return nullptr;
        }
        {
            std::lock_guard<std::mutex> g(g_rootMu);
            m.root = folder;
            if (!m.root.empty()) fs_add_root(m.root);   // (folder is canonical: realpath'd once, above)
        }
    }
    snprintf(m.path, sizeof m.path, "%s", path);
    // registered before DllMain runs (it may be the code that faults: the crash handler names <dll>+0x<offset> from
    // the registry); a refusal takes it back out
    unwind_publish(slot, img, path);   // the unwinder finds this DLL's .pdata from here on (refuse takes it back)
    g_count.store(slot + 1, std::memory_order_release);
    auto refuse = [&](const std::string& why0, const std::string& player) {
        // what the DLL opened in DllMain goes first: its base is free for the next DLL as soon as the image unmaps. Lock order:
        // g_loadMu (held here) -> files.cpp's g_mu; nothing holds g_mu while it waits for g_loadMu (the file shims never load a
        // DLL). When DllMain faulted inside a file shim (a bad buffer handed to fread), the guard's jump left g_mu held by this
        // thread: files_forget_owner releases it first.
        const std::string why = why0 + files_forget_owner(m.base);   // (said in the load-failure line: Say is silent before the first HsmlInit)
        g_count.store(slot, std::memory_order_release);
        unwind_withdraw(slot);
        m.base = m.size = 0; m.expDir = m.expSize = 0;
        DropRoot(m);
        fail(log, logCap, reason, reasonCap, why);
        if (!player.empty()) snprintf(reason, reasonCap, "%s", player.c_str());
        return nullptr;   // (the image unmaps with img: no code of it runs again)
    };
    if (img.entry || tls.slot >= 0) {
        // the TLS callbacks, then DllMain(hinst, DLL_PROCESS_ATTACH, 0); FALSE refuses the load
        uint64_t r = 0;
        DmFault crash;
        if (!RunDllMain(img.entry ? img.base + img.entry : nullptr, img.base, tls.slot, guard, r, crash)) {
            char where[320];
            snprintf(where, sizeof where, "%s+0x%llx", crash.file, static_cast<unsigned long long>(crash.off));
            return refuse(std::string("DllMain crashed: ") + crash.what + " at " + where, std::string("DllMain crashed at ") + where);
        }
        if (!teb_current()) return refuse("cannot set up the fake TEB (arch_prctl)", "");
        if (!(static_cast<uint32_t>(r))) return refuse("DllMain returned FALSE", "");
    }
    m.initRva = initRva;
    // the slot stays inactive (no DLL_THREAD_ATTACH on game threads) until the core accepts the module: its HsmlInit
    // returning non-zero activates it (RunInitGuarded); no HsmlInit gives it back (Unload), a 0 gives it back too unless another thread attached (tls_refuse)
    m.tlsSlot = tls.slot;
    tls.kept = true;
    img.Release();   // stays mapped: a DLL is never unloaded
    if (how && howCap) {
        snprintf(how, howCap, "loaded through the PE loader");
        // (mapped as the file asks; only said)
        if (!wx.empty()) snprintf(how + strlen(how), howCap - strlen(how), " (section%s %s %s both writable and executable)", wx.find(',') == std::string::npos ? "" : "s", wx.c_str(), wx.find(',') == std::string::npos ? "is" : "are");
    }
    return &m;
}

void Unload(void* h) {
    if (!IsHandle(h)) return;
    Module* m = static_cast<Module*>(h);
    if (m->tlsSlot >= 0) { tls_release(m->tlsSlot); m->tlsSlot = -1; }
    DropRoot(*m);   // (a DLL that is given back has no files)
    // the image stays mapped (the registry names crashes in it; a thread may still be inside it): nothing else to undo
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

bool ModuleRootOf(uint64_t a, std::string& root) {
    size_t n = g_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) {
        Module& m = g_mods[i];
        if (a >= m.base && a - m.base < m.size) {
            std::lock_guard<std::mutex> g(g_rootMu);
            if (m.root.empty()) return false;
            root = m.root;
            return true;
        }
    }
    return false;
}

bool ModuleByName(const char* name, uint64_t& base) {
    if (!name || !*name) return false;
    std::string want = name;
    for (char& c : want) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (want.size() > 4 && want.compare(want.size() - 4, 4, ".dll") == 0) want.resize(want.size() - 4);
    size_t n = g_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) {
        const Module& m = g_mods[i];
        if (!m.base) continue;
        const char* b = strrchr(m.path, '/');
        std::string have = b ? b + 1 : m.path;
        for (char& c : have) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (have.size() > 4 && have.compare(have.size() - 4, 4, ".dll") == 0) have.resize(have.size() - 4);
        if (have == want) { base = m.base; return true; }
    }
    return false;
}

bool ModuleLoaded(uint64_t base) {
    size_t n = g_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) if (base && g_mods[i].base == base) return true;
    return false;
}

bool ModuleExport(uint64_t base, const char* name, uint64_t& addr) {
    if (!base || !name) return false;
    size_t n = g_count.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) {
        const Module& m = g_mods[i];
        if (m.base != base) continue;
        Mapped tmp;   // a view of the live image for FindExport: Release() keeps the destructor from unmapping it
        tmp.base = reinterpret_cast<uint8_t*>(m.base); tmp.size = m.size;
        tmp.dirRva[0] = m.expDir; tmp.dirSize[0] = m.expSize;
        uint32_t rva = 0;
        bool ok = FindExport(tmp, name, rva);
        tmp.Release();
        if (!ok) return false;
        addr = m.base + rva;
        return true;
    }
    return false;
}

void NoteToLog(const char* text) { Say(text); }
void LogRaw(const char* text) { if (g_core) g_core->Log(nullptr, text); }

}  // namespace pe

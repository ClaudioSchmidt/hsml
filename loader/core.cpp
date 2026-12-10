// HSML loader core: <game>\hsml\hsml.dll. Loaded by a proxy DLL (proxy.cpp: mfplat.dll, ...) the port imports, which
// calls HsmlCoreStartFrom once per process: at the exe's entry point, or inside its DllMain when it can't patch the entry
// point. Which exe: any whose symbols (syms.hpp: COFF table, or a .map beside it) have f_<guest> functions, not a list
// of names. <game> is the exe's folder, or the folder above when the exe sits in bin\. Reads the symbols, installs
// detours for mods (chained when several hook one function; prologues relocated by x64len.hpp) and loads
// <game>\mods\<name>\hsml\*.dll and ...\hookshot\*.dll. Log: <game>\hsml.log (the two runs before it: hsml\hsml-1.log,
// hsml\hsml-2.log) and a 64 KB ring of the newest lines for the menu (core_ui.h).
// Linux (HSML 2.1): the same file is <game>/hsml/libhsml.so, started by a preloaded stage 0 (linux/preload.c) in its
// constructor, before the port's main; symbols from the ELF's .symtab (linux/syms_elf.hpp), mods are
// <game>/mods/<name>/hsml/*.so. Everything that differs is in os.hpp (Windows: os_win.hpp, Linux: linux/os_linux.hpp).
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <vector>
#include <map>
#include <algorithm>
#include <string>
#include "../hsml.h"
#include "core_ui.h"
#include "os.hpp"
#include "x64len.hpp"

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

#ifndef HSML_RELEASE   // (build.sh test-deps sets its own: its checks of "requires = hsml" don't follow the release)
#define HSML_RELEASE "2.1.5"
#endif
#define HSML_PRINTF(f, a) __attribute__((format(gnu_printf, f, a)))   // (ucrt: C99 formats, %zu and %llx)

namespace {

constexpr u64 MEM_BASE = 0x100000000000ull, MAIN_BASE = 0x80020000ull;   // what the SDK's mods are built for (HS_MEM, HS_MAIN)

// ---- log ----------------------------------------------------------------------------------------------------------
FILE* g_log;
os::Mutex g_logLock;   // the file and the ring
char g_dir[HS_PATH], g_exe[HS_PATH], g_port[64];
const char* const kLevel[] = {"info", "warning", "error"};

// The ring: records {head, mod, text} back to back, 8-byte aligned, the oldest pushed out to make room. No heap and
// no stdio here: the crash handler logs through it too
constexpr u64 kRing = 65536;
struct RecHead { u64 seq; u32 size, ms; u16 modLen, textLen; u32 level; };
u8 g_ring[kRing];
u64 g_ringHead, g_ringTail, g_seq;   // byte positions (g_ring[pos % kRing]); the newest line's seq
void RingPut(u64 at, const void* p, size_t n) {
    size_t o = static_cast<size_t>(at % kRing), first = std::min(n, static_cast<size_t>(kRing - o));
    memcpy(g_ring + o, p, first); memcpy(g_ring, static_cast<const u8*>(p) + first, n - first);
}
void RingGet(u64 at, void* p, size_t n) {
    size_t o = static_cast<size_t>(at % kRing), first = std::min(n, static_cast<size_t>(kRing - o));
    memcpy(p, g_ring + o, first); memcpy(static_cast<u8*>(p) + first, g_ring, n - first);
}
void RingAdd(int level, u32 ms, const char* mod, const char* text) {   // (log lock held)
    RecHead h{};
    h.modLen = static_cast<u16>(std::min<size_t>(strlen(mod), 63));
    h.textLen = static_cast<u16>(std::min<size_t>(strlen(text), 4000));
    h.size = static_cast<u32>((sizeof h + h.modLen + h.textLen + 7) & ~7ull);
    while (g_ringHead + h.size - g_ringTail > kRing) { RecHead o; RingGet(g_ringTail, &o, sizeof o); g_ringTail += o.size; }
    h.seq = ++g_seq; h.ms = ms; h.level = static_cast<u32>(level);
    RingPut(g_ringHead, &h, sizeof h);
    RingPut(g_ringHead + sizeof h, mod, h.modLen);
    RingPut(g_ringHead + sizeof h + h.modLen, text, h.textLen);
    g_ringHead += h.size;
}
u64 LogRead(u64 after, void (*line)(void*, const HsmlLogLine*), void* user) {
    g_logLock.Enter();
    static char mod[64], text[4001];   // (one reader at a time: under the lock)
    for (u64 at = g_ringTail; line && at < g_ringHead; ) {
        RecHead h; RingGet(at, &h, sizeof h);
        if (h.seq > after) {
            RingGet(at + sizeof h, mod, h.modLen); mod[h.modLen] = 0;
            RingGet(at + sizeof h + h.modLen, text, h.textLen); text[h.textLen] = 0;
            HsmlLogLine l = {h.seq, static_cast<int>(h.level), h.ms, mod, text};
            line(user, &l);
        }
        at += h.size;
    }
    u64 last = g_seq;
    g_logLock.Leave();
    return last;
}
const HsmlCoreUi g_coreUi = {sizeof(HsmlCoreUi), LogRead};

void LogV(int level, const char* mod, const char* fmt, va_list a) {
    if (!g_log) return;
    level = level < HSML_LOG_INFO ? HSML_LOG_INFO : level > HSML_LOG_ERROR ? HSML_LOG_ERROR : level;
    char text[2048];
    vsnprintf(text, sizeof text, fmt, a);
    if (!mod) mod = "hsml";
    g_logLock.Enter();
    unsigned h, m, s, ms; os::LocalTime(&h, &m, &s, &ms);
    fprintf(g_log, "%02u:%02u:%02u.%03u %-7s [%s] %s\n", h, m, s, ms, kLevel[level], mod, text);
    fflush(g_log);
    RingAdd(level, ((h * 60u + m) * 60u + s) * 1000u + ms, mod, text);
    g_logLock.Leave();
}
HSML_PRINTF(3, 4) void Logf(int level, const char* mod, const char* fmt, ...) { va_list a; va_start(a, fmt); LogV(level, mod, fmt, a); va_end(a); }
HSML_PRINTF(2, 3) void Info(const char* mod, const char* fmt, ...) { va_list a; va_start(a, fmt); LogV(HSML_LOG_INFO, mod, fmt, a); va_end(a); }
HSML_PRINTF(2, 3) void Warn(const char* mod, const char* fmt, ...) { va_list a; va_start(a, fmt); LogV(HSML_LOG_WARNING, mod, fmt, a); va_end(a); }
HSML_PRINTF(2, 3) void Err(const char* mod, const char* fmt, ...) { va_list a; va_start(a, fmt); LogV(HSML_LOG_ERROR, mod, fmt, a); va_end(a); }

// The previous runs: hsml.log -> hsml\hsml-1.log -> hsml\hsml-2.log (only when hsml\ is there: a development core beside
// the proxy keeps one log, as before)
void KeepOldLogs() {
    char l0[HS_PATH], l1[HS_PATH], l2[HS_PATH], sub[HS_PATH];
    snprintf(sub, sizeof sub, "%s" HS_SEP "hsml", g_dir);
    if (!os::IsDir(sub)) return;
    snprintf(l0, sizeof l0, "%s" HS_SEP "hsml.log", g_dir);
    snprintf(l1, sizeof l1, "%s" HS_SEP "hsml-1.log", sub);
    snprintf(l2, sizeof l2, "%s" HS_SEP "hsml-2.log", sub);
    if (os::Exists(l1)) os::Rename(l1, l2, true);
    if (os::Exists(l0)) os::Rename(l0, l1, true);
}

syms::Table g_syms;
// A port whose main is not at 80020000 (ReKarina: 7000000000, the same game build): an address in main written for the
// usual layout (a mod's constant, f_82b50de0) is taken as the same offset in this port's main. kMainSize: main's size
// in this game build ("loaded main at 0x7000000000 size 0x4ea0000" in ReKarina's log). Set once by Start, before mods
u64 g_mainNow = MAIN_BASE;
constexpr u64 kMainSize = 0x4ea0000;
u64 Native(u64 g) { return g_mainNow != MAIN_BASE && g >= MAIN_BASE && g < MAIN_BASE + kMainSize ? g - MAIN_BASE + g_mainNow : g; }
u64 HostOf(u64 guest) { return g_syms.HostOf(Native(guest)); }
u64 HostSym(const char* name) { return name ? g_syms.Find(name) : 0; }

// The guest memory layout the port uses. hos_guest_base is a function `movabs rax, <base>; ret` in all four ports
// (read, not called: a later port might do more there before its own start-up ran); hos_main_base is data, in Triforce
// only. What a port does not say stays the layout every port had so far
void MemLayout(u64* mem, u64* main) {
    *mem = MEM_BASE; *main = MAIN_BASE;
    const char* memFrom = "assumed: the port has no hos_guest_base";
    const char* mainFrom = "assumed: the port has no hos_main_base";
    if (u64 f = HostSym("hos_guest_base")) {
        const u8* b = reinterpret_cast<const u8*>(f);
        if (b[0] == 0x48 && b[1] == 0xb8 && b[10] == 0xc3) { memcpy(mem, b + 2, 8); memFrom = "the port's hos_guest_base"; }
        else memFrom = "assumed: the port's hos_guest_base is not a constant, not read";
    }
    // Longshot nightly ~1100+ (seen in 1179): hos_main_base is writable data the port fills during its boot, still 0 at
    // the exe's entry point, where HSML starts. 0 is no layout: the f_<guest address> names keep 80020000 then
    if (u64 d = HostSym("hos_main_base")) {
        u64 v; memcpy(&v, reinterpret_cast<const void*>(d), 8);
        if (v) { *main = v; mainFrom = "the port's hos_main_base"; }
        else mainFrom = "assumed: the port's hos_main_base is still 0 (set during its boot)";
    }
    // ReKarina (2.0.10, 2026-12-09) has neither symbol: its recompiled code uses guest addresses as host addresses (guest
    // base 0) and its loader puts main at 0x7000000000 ("loaded main at 0x7000000000" in game/logs/rekarina.log; its f_
    // names start there). Same game build: main's offsets match the other ports'
    if (!HostSym("hos_guest_base") && !HostSym("hos_main_base") && !strcmp(g_port, "rekarina")) {
        *mem = 0; *main = 0x7000000000ull;
        memFrom = mainFrom = "ReKarina's layout (guest memory at its own addresses, main where its loader puts it)";
        Info(nullptr, "memory: guest base 0, main 7000000000 (%s): mods built with HSML 2.1.5's SDK or later follow it, older ones stay off", memFrom);
        return;
    }
    bool same = *mem == MEM_BASE && *main == MAIN_BASE;
    Logf(same ? HSML_LOG_INFO : HSML_LOG_ERROR, nullptr, "memory: guest base %llx (%s), main %llx (%s)%s",
         static_cast<unsigned long long>(*mem), memFrom, static_cast<unsigned long long>(*main), mainFrom,
         same ? "" : ": NOT what mods are built for (guest base 100000000000, main 80020000): mods built with the SDK stay off");
}

// ---- detours ----------------------------------------------------------------------------------------------------
// First hook on a function: its first whole instructions (5+ bytes) are moved, relocated, to a trampoline, and a
// 5-byte jmp to a relay `jmp [slot]` takes their place. A later hook on it only swaps the slot and goes on with what
// the slot held. Relays and trampolines live in 64 KB regions within rel32 reach of the exe. The region's first page
// holds the slots: read-write and never executed, because a slot still changes after its code is written (a mod
// chaining in front, a failed mod taken out). The other pages hold the code and are read + execute once written.
constexpr int kBlock = 128, kTramp = 16;   // per hooked function: relay at 0, trampoline at 16
constexpr u64 kRegion = 0x10000;
constexpr int64_t kReach = 0x7ff00000;
u64 g_pageSize = 0x1000;
struct Region { u8* base; int used; };   // block i: code at base + page + i * kBlock, slot at base + i * 8
std::vector<Region> g_regions;
int BlocksPer() { return static_cast<int>((kRegion - g_pageSize) / kBlock); }
bool InReach(u64 base, u64 target) {
    return static_cast<int64_t>(base - target) > -kReach && static_cast<int64_t>(base + kRegion - target) < kReach;
}
u8* AllocNear(u64 target) {   // upward first (where 2.0 put every region), then downward
    u64 gran = os::AllocGranularity(), at = target & ~(gran - 1);
    g_pageSize = os::PageSize();
    for (int dir = 0; dir < 2; dir++)
        for (u64 a = dir ? at - gran : at + gran; a > gran && InReach(a, target); a = dir ? a - gran : a + gran)
            if (void* p = os::AllocAt(a, kRegion)) return static_cast<u8*>(p);
    return nullptr;
}
// a block of code within rel32 reach of target, and its slot
u8* NewBlock(u64 target, void*** slot) {
    Region* r = nullptr;
    for (Region& g : g_regions) if (g.used < BlocksPer() && InReach(reinterpret_cast<u64>(g.base), target)) { r = &g; break; }
    if (!r) {
        u8* p = AllocNear(target);
        if (!p) return nullptr;
        g_regions.push_back({p, 0});
        r = &g_regions.back();
    }
    int i = r->used++;
    *slot = reinterpret_cast<void**>(r->base + i * 8);
    return r->base + g_pageSize + i * kBlock;
}
void CodeWritable(u8* code, bool on) {   // the block's page: RWX while written, then RX (relays in it may run meanwhile)
    u8* page = reinterpret_cast<u8*>(reinterpret_cast<u64>(code) & ~(g_pageSize - 1));
    os::CodePage(page, g_pageSize, on);
}
void AbsJmp(u8* at, u64 to) { at[0] = 0xff; at[1] = 0x25; memset(at + 2, 0, 4); memcpy(at + 6, &to, 8); }

// A function that starts with a jmp out of the exe's image: another tool hooked it before HSML. (About 4 % of the f_
// functions start with a jmp of the recompiler's own, a tail call within the exe: not logged.) Returns where it goes, 0 if not
u64 g_imgLo, g_imgHi;   // the exe's image (set at start; the survey sets the mapped one)
u64 ForeignJmp(const u8* t) {
    u64 to = 0;
    if (t[0] == 0xe9) { int32_t d; memcpy(&d, t + 1, 4); to = reinterpret_cast<u64>(t) + 5 + d; }
    else if (t[0] == 0xff && t[1] == 0x25) { int32_t d; memcpy(&d, t + 2, 4); memcpy(&to, t + 6 + d, 8); }
    return to && (to < g_imgLo || to >= g_imgHi) ? to : 0;
}
void ImageOf(u64 base) { os::ImageRange(base, &g_imgLo, &g_imgHi); }

// What was hooked, by whom, and what each hook replaced
struct Fn { u64 target; void** slot; u8* tramp; };   // a hooked function: its relay's slot and trampoline
struct Link {                                       // one Hook call that went in, oldest first
    size_t fn; int owner;                           // owner: index in g_owners (-1: HSML itself, the menu)
    char mod[48]; u64 guest;                        // as the Hook call named them
    void* detour; void* prev;                       // prev: what the slot held before (the first link: the trampoline)
    bool out;                                       // taken out of its chain (its mod failed)
};
std::vector<Fn> g_fns;
std::vector<Link> g_links;
std::vector<std::string> g_owners;                  // the mods' DLLs as loaded, "<folder>\hsml\<dll>"
int g_owner = -1;                                   // the mod whose HsmlInit runs now
volatile int g_startDone;                           // 1 once the last mod's HsmlInit returned: no hooks after that
os::Mutex g_hookLock;
void* SwapSlot(void** slot, void* to) { return __atomic_exchange_n(slot, to, __ATOMIC_SEQ_CST); }   // (InterlockedExchangePointer)

const char* Name(u64 guest, u64 host) {   // for the log: f_<guest> or the host address
    static thread_local char b[40];
    snprintf(b, sizeof b, guest ? "f_%llx" : "host %llx", static_cast<unsigned long long>(guest ? guest : host));
    return b;
}

void* HookLocked(const char* mod, u64 guest, u64 target, void* detour) {   // guest 0: a host function
    if (g_startDone) {
        Warn(mod, "hook %s refused: start-up is over (Hook works only from HsmlInit, before the game runs)", Name(guest, target));
        return nullptr;
    }
    Link l{}; snprintf(l.mod, sizeof l.mod, "%s", mod ? mod : "?");
    l.owner = g_owner; l.guest = guest; l.detour = detour;
    for (size_t k = 0; k < g_fns.size(); k++) if (g_fns[k].target == target) {   // already hooked: chain in front
        Fn& f = g_fns[k];
        l.fn = k; l.prev = SwapSlot(f.slot, detour);
        const char* before = "the game's own function";
        for (const Link& o : g_links) if (o.fn == k && !o.out && o.detour == l.prev) before = o.mod;
        // (logged before push_back: `before` points into g_links, which push_back may move. 2.1, found by the Linux
        // test: the name came out garbled there; on Windows the old block happened to still hold it)
        Info(mod, "hook %s: chained (in front of %s)", Name(guest, target), before);
        g_links.push_back(l);
        return l.prev;
    }
    u8* t = reinterpret_cast<u8*>(target);
    x64::Plan pl = x64::PlanSteal(t);
    if (!pl.ok) {
        Warn(mod, "hook %s: can't move its first bytes (%s, byte %02x at +%d)", Name(guest, target), pl.why, pl.badByte, pl.badAt);
        return nullptr;
    }
    u64 jmpTo = ForeignJmp(t);   // another tool's hook there: moved like any instruction, so HSML's detours run first
    void** slot;
    u8* relay = NewBlock(target, &slot);
    if (!relay) { Warn(mod, "hook %s: no memory near the exe", Name(guest, target)); return nullptr; }
    u8* tramp = relay + kTramp;
    CodeWritable(relay, true);
    bool fits = pl.outLen + 14 <= kBlock - kTramp && x64::Relocate(pl, t, tramp);
    if (fits) {
        AbsJmp(tramp + pl.outLen, target + pl.len);
        relay[0] = 0xff; relay[1] = 0x25;   // jmp [rip + disp32]: the slot, 8-byte aligned, in the region's first page
        int32_t sd = static_cast<int32_t>(reinterpret_cast<int64_t>(slot) - reinterpret_cast<int64_t>(relay + 6));
        memcpy(relay + 2, &sd, 4);
        memset(relay + 6, 0xcc, kTramp - 6);
    }
    CodeWritable(relay, false);
    if (!fits) {
        Warn(mod, "hook %s: its first bytes can't be moved to the trampoline (out of reach)", Name(guest, target));
        return nullptr;   // (the block stays used: 128 bytes)
    }
    *slot = detour;   // (before the function's jmp goes in: the relay never reads an empty slot)
    int64_t rel = reinterpret_cast<int64_t>(relay) - static_cast<int64_t>(target + 5);
    unsigned long old;
    if (!os::MakeWritable(t, pl.len, &old)) {
        unsigned long e = os::LastError();
        Warn(mod, "hook %s: its code can't be made writable (error %lu, %s)", Name(guest, target), e, os::ErrText(e));
        return nullptr;
    }
    u8 patch[32]; memcpy(patch, t, pl.len);
    patch[0] = 0xe9; int32_t r32 = static_cast<int32_t>(rel); memcpy(patch + 1, &r32, 4);
    for (int i = 5; i < pl.len; i++) patch[i] = 0xcc;   // (never run: the jmp skips them)
    memcpy(t, patch, pl.len);
    os::Restore(t, pl.len, old);
    g_fns.push_back({target, slot, tramp});
    l.fn = g_fns.size() - 1; l.prev = tramp;
    g_links.push_back(l);
    Info(mod, "hook %s at %llx (%d bytes moved)", Name(guest, target), static_cast<unsigned long long>(target), pl.len);
    if (jmpTo) Warn(mod, "hook %s: the function already starts with a jmp out of the exe (to %llx: another tool's hook?): HSML's detours run first, then that jmp", Name(guest, target), static_cast<unsigned long long>(jmpTo));
    return tramp;
}
void* Hook(const char* mod, u64 guest, void* detour) {
    u64 target = HostOf(guest);
    if (!target) { Warn(mod, "hook f_%llx: not in this build of the game", static_cast<unsigned long long>(guest)); return nullptr; }
    g_hookLock.Enter();
    void* r = HookLocked(mod, guest, target, detour);
    g_hookLock.Leave();
    return r;
}
void* HookHost(const char* mod, uint64_t host, void* detour) {
    if (!host) return nullptr;
    g_hookLock.Enter();
    void* r = HookLocked(mod, 0, host, detour);
    g_hookLock.Leave();
    return r;
}
// A mod whose HsmlInit returned 0: each hook it placed leaves its chain. Mods start one after another, so its links are
// the newest of their chains; newest first, each slot gets back what it held before (for the function's first hook:
// the trampoline, so calls run the game's own code again). Returns how many went
int Unchain(int owner) {
    g_hookLock.Enter();
    int n = 0;
    for (size_t k = g_links.size(); k-- > 0; ) {
        Link& l = g_links[k];
        if (l.owner != owner || l.out) continue;
        Fn& f = g_fns[l.fn];
        const char* name = Name(l.guest, f.target);
        if (*f.slot != l.detour) { Err(l.mod, "hook %s: not the newest of its chain, so it stays (its detour may still run)", name); continue; }
        SwapSlot(f.slot, l.prev);
        l.out = true; n++;
        const char* to = "the game's own function";
        for (const Link& o : g_links) if (o.fn == l.fn && !o.out && o.detour == l.prev) to = o.mod;
        Info(l.mod, "hook %s taken out: calls go to %s again", name, to);
    }
    g_hookLock.Leave();
    return n;
}
void ApiLog(const char* mod, const char* text) { Info(mod, "%s", text ? text : ""); }
void ApiLogLevel(const char* mod, int level, const char* text) { Logf(level, mod, "%s", text ? text : ""); }

HsmlApi g_api;

// ---- a crash in a mod's HsmlInit: named in the log before the game ends -------------------------------------------
// os::CrashGuardOn while an HsmlInit runs (Windows: a vectored handler, g++ has no __try; Linux: sigaction): the fault
// is logged here, then goes on as without HSML: HSML does not try to survive it. A mod that catches its own exception
// (SEH in an MSVC-built DLL) still gets the line, so it says "if the game ends now"
const char* volatile g_initMod;   // "<folder>\hsml\<dll>" whose HsmlInit runs
void InitCrash(const char* what, u64 at, const char* file, u64 off) {
    Err(nullptr, "%s: CRASH in HsmlInit: %s at %llx = %s+0x%llx, thread %lu; if the game ends now, this mod is why",
        g_initMod ? g_initMod : "?", what, static_cast<unsigned long long>(at), file, static_cast<unsigned long long>(off), os::ThreadId());
}

// ---- the shared menu: <game>\hsml\hsml-ui.dll (ui/), loaded before the mods. Without it the menu calls of the API
// answer 0 and the mods run as before ---------------------------------------------------------------------------------
struct {
    int (*Start)(const HsmlApi*);
    void (*Mod)(const char* folder, const char* dir, int state);   // HSML_UI_MOD_* (core_ui.h)
    void (*ModStatus)(const char* folder, const char* dir, int state, const char* reason);   // the same with the reason; may be 0 (an older menu)
    int (*Register)(const char* folder, const char* mod, const HsmlMenuPage*);
    void (*OpenPage)(const char* mod);
    int (*IsOpen)();
    int (*TakesPad)();
    bool on;
} g_ui;
const char* g_curFolder;   // the mod folder whose HsmlInit runs (MenuRegister belongs to it)
int MenuRegister(const char* mod, const HsmlMenuPage* page) { return g_ui.on ? g_ui.Register(g_curFolder, mod, page) : 0; }
void MenuOpenPage(const char* mod) { if (g_ui.on) g_ui.OpenPage(mod); }
int MenuIsOpen() { return g_ui.on ? g_ui.IsOpen() : 0; }
int MenuTakesPad() { return g_ui.on ? g_ui.TakesPad() : 0; }
void UiMod(const char* folder, const char* dir, int state, const char* reason = nullptr) {
    if (!g_ui.on) return;
    if (g_ui.ModStatus) g_ui.ModStatus(folder, dir, state, reason); else g_ui.Mod(folder, dir, state);
}

// (Linux: <game>/hsml/libhsml-ui.so, the same exports; its absence is logged as Windows logs a missing hsml-ui.dll)
void LoadUi() {
    char dll[HS_PATH];
    snprintf(dll, sizeof dll, "%s" HS_SEP "hsml" HS_SEP HS_UI_LIB, g_dir);
    if (!os::Exists(dll)) { Info(nullptr, "no hsml" HS_SEP HS_UI_LIB ": mods run without the shared menu"); return; }
    Info(nullptr, "loading %s", dll);
    char err[400], reason[400];
    void* m = os::LoadLib(dll, err, sizeof err, reason, sizeof reason);
    if (!m) { Err(nullptr, HS_UI_LIB ": load failed (%s): no shared menu", err); return; }
#define UI(field, name) g_ui.field = reinterpret_cast<decltype(g_ui.field)>(os::LibSym(m, name))
    UI(Start, "HsmlUiStart"); UI(Mod, "HsmlUiMod"); UI(Register, "HsmlUiRegister"); UI(OpenPage, "HsmlUiOpenPage");
    UI(IsOpen, "HsmlUiIsOpen"); UI(TakesPad, "HsmlUiTakesPad"); UI(ModStatus, "HsmlUiModStatus");
#undef UI
    if (!g_ui.Start || !g_ui.Mod || !g_ui.Register || !g_ui.OpenPage || !g_ui.IsOpen || !g_ui.TakesPad) { Err(nullptr, HS_UI_LIB ": not this HSML's menu (exports missing): no shared menu"); return; }
    // the log ring for the menu's Log page (core_ui.h); a menu without the export just doesn't get it
    if (auto core = reinterpret_cast<void (*)(const HsmlCoreUi*)>(os::LibSym(m, "HsmlUiCore"))) core(&g_coreUi);
    g_ui.on = g_ui.Start(&g_api) != 0;
    Logf(g_ui.on ? HSML_LOG_INFO : HSML_LOG_WARNING, nullptr, "shared menu: %s", g_ui.on ? "on" : "off (see its lines above)");
}

// ---- mods -------------------------------------------------------------------------------------------------------
// On / Off from the menu: a running mod's folder can't be renamed (its DLL is loaded), so the menu leaves its wishes
// in <game>\hsml\onoff.txt ("off = <folder>" / "on = <folder>", the folder's name as it is now) and they are carried
// out here, before the mods load: off = the folder gets a _ in front, on = its leading _ or - goes
void ApplyOnOff() {
    char path[HS_PATH];
    snprintf(path, sizeof path, "%s" HS_SEP "hsml" HS_SEP "onoff.txt", g_dir);
    FILE* f = fopen(path, "rb");
    if (!f) return;
    char line[400];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        bool on = !strncmp(line, "on", 2), off = !strncmp(line, "off", 3);
        char* name = eq + 1; while (*name == ' ' || *name == '\t') name++;
        for (char* e = name + strlen(name); e > name && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        bool isOff = name[0] == '_' || name[0] == '-';
        if ((!on && !off) || !name[0] || strpbrk(name, "\\/:") || !strcmp(name, "..") || on != isOff) continue;
        char from[HS_PATH], to[HS_PATH];
        snprintf(from, sizeof from, "%s" HS_SEP "mods" HS_SEP "%s", g_dir, name);
        if (on) snprintf(to, sizeof to, "%s" HS_SEP "mods" HS_SEP "%s", g_dir, name + 1); else snprintf(to, sizeof to, "%s" HS_SEP "mods" HS_SEP "_%s", g_dir, name);
        if (os::Rename(from, to, false)) Info(nullptr, "%s: turned %s in the menu: the folder is now mods" HS_SEP "%s%s", name, on ? "on" : "off", on ? "" : "_", on ? name + 1 : name);
        else { unsigned long e = os::LastError(); Warn(nullptr, "%s: could not be turned %s (rename failed, error %lu, %s): it stays as it is", name, on ? "on" : "off", e, os::ErrText(e)); }
    }
    fclose(f);
    os::Remove(path);
}

// ---- mod.txt: what the core reads before it loads any DLL ---------------------------------------------------------
// <game>\mods\<folder>\mod.txt (beside hsml\; the menu reads the same file for name, version, author, about, link, url,
// license: ui/menu.cpp Meta). "key = value" lines, a # at the line's start makes it a comment; keys are matched
// without case, every key is optional, keys the core does not know are left to the menu. The core's keys:
//   id = <name>                 the name other mods use for this one. Default: the folder's name without a leading _ or
//                               - (so a mod switched off keeps its id). Ids are compared without case. Two mods that
//                               are on with one id: the second by folder name is skipped
//   version = <dotted numbers>  (the menu shows it) compared when another mod depends on a version of this one: 2.10 is
//                               newer than 2.9, missing parts count as 0 (2.1 = 2.1.0), a leading v is allowed; a
//                               version that can't be read (anything else, or no version line) counts as 0
//   requires = hsml <version>   the lowest HSML release it runs on (HSML_RELEASE); below it the DLL is not loaded
//   depends = <id> [<version>]  as many as needed: that mod must be there, on, loaded, and at least that version; it
//                               loads first. Else this one is skipped. The version is the line's last word when it reads
//                               as one (an id whose last word is a number, as "Mod 2", needs the version written)
//   optional = <id>             as many as needed: loads first when it is there; nothing happens when it is not
//   conflicts = <id>            as many as needed: when that mod is there and on, this one is skipped (it said so)
// Load order: dependencies (depends, optional) first, everything else by folder name, as before these keys. A mod that
// is skipped, whose DLL does not load or whose HsmlInit returns 0 takes every mod that depends on it with it. A cycle
// (a needs b, b needs a) skips every mod in it. A line the core can't read (requires without "hsml <version>", an
// empty id) is a warning in hsml.log and is ignored. Hook order is not touched: the mod loaded last runs first.
struct Ver { u32 p[8]; int n; bool ok; };   // dotted numbers; !ok: unreadable, all 0
Ver ParseVer(const char* s) {
    Ver v{};
    if (*s == 'v' || *s == 'V') s++;
    for (;;) {
        if (*s < '0' || *s > '9' || v.n == 8) return Ver{};
        u64 x = 0;
        for (int d = 0; *s >= '0' && *s <= '9'; s++) { x = x * 10 + static_cast<u64>(*s - '0'); if (++d > 9) return Ver{}; }
        v.p[v.n++] = static_cast<u32>(x);
        if (!*s) { v.ok = true; return v; }
        if (*s++ != '.') return Ver{};
    }
}
int CmpVer(const Ver& a, const Ver& b) {
    for (int i = 0; i < 8; i++) {
        u32 x = i < a.n ? a.p[i] : 0, y = i < b.n ? b.p[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

struct ModDir {
    std::string folder, dir, id, version;
    struct Dll { std::string sub, file; bool twin; };          // sub: hsml or hookshot; twin: in hookshot\ and hsml\ (loads from hsml\)
    std::vector<Dll> dlls;                                    // as found: hsml\ first
    bool off = false, dup = false;                            // dup: an earlier folder has its id
    std::string needsHsml;                                    // the version after "hsml", "" none
    struct Dep { std::string id, ver; };                      // ver "" = any
    std::vector<Dep> depends;
    std::vector<std::string> optional, conflicts;
    std::string why;                                          // not loaded or failed: why, in plain words ("" = fine)
};

void Trim(char*& s) {
    while (*s == ' ' || *s == '\t') s++;
    for (char* t = s + strlen(s); t > s && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '\r' || t[-1] == '\n'); ) *--t = 0;
}
void ReadModTxt(ModDir& m) {
    std::string path = m.dir + HS_SEP "mod.txt";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    char line[512];
    for (int no = 1; fgets(line, sizeof line, f); no++) {
        size_t len = strlen(line);
        if (len == sizeof line - 1 && line[len - 1] != '\n') {   // longer than a line can be: the rest is skipped, not read as a line
            Warn(nullptr, "%s" HS_SEP "mod.txt line %d: longer than %d characters: ignored", m.folder.c_str(), no, static_cast<int>(sizeof line - 2));
            for (int c; (c = fgetc(f)) != EOF && c != '\n'; ) {}
            continue;
        }
        char* k = line;
        if (no == 1 && !strncmp(k, "\xef\xbb\xbf", 3)) k += 3;   // (a BOM, as Notepad writes it)
        Trim(k);
        char* eq = strchr(k, '=');
        if (!eq || *k == '#') continue;
        *eq = 0;
        char* v = eq + 1;
        Trim(k); Trim(v);
        auto bad = [&](const char* what) { Warn(nullptr, "%s" HS_SEP "mod.txt line %d: %s = %s: %s; the line is ignored", m.folder.c_str(), no, k, v, what); };
        if (!os::StrICmp(k, "id")) { if (*v) m.id = v; else bad("an empty id"); }
        else if (!os::StrICmp(k, "version")) m.version = v;
        else if (!os::StrICmp(k, "requires")) {
            char* r = v;
            if (os::StrNICmp(r, "hsml", 4) || (r[4] != ' ' && r[4] != '\t')) { bad("not \"hsml <version>\""); continue; }
            r += 4; Trim(r);
            if (!ParseVer(r).ok) { bad("the version can't be read (dotted numbers, as 2.1)"); continue; }
            m.needsHsml = r;
        }
        else if (!os::StrICmp(k, "depends")) {
            if (!*v) { bad("no id"); continue; }
            ModDir::Dep d{v, ""};
            char* sp = strrchr(v, ' '); char* tab = strrchr(v, '\t'); if (tab > sp) sp = tab;
            if (sp && ParseVer(sp + 1).ok) { d.ver = sp + 1; *sp = 0; Trim(v); d.id = v; }
            m.depends.push_back(d);
        }
        else if (!os::StrICmp(k, "optional")) { if (*v) m.optional.push_back(v); else bad("no id"); }
        else if (!os::StrICmp(k, "conflicts")) { if (*v) m.conflicts.push_back(v); else bad("no id"); }
    }
    fclose(f);
}

// Which mods may load and in which order: reasons for those that may not (requires, conflicts, depends, a doubled id,
// a cycle), then a stable topological sort: of the mods whose dependencies are placed, the first by folder name goes
// next. Returns the order (indices into mods); with no dependencies it is the folder order.
std::vector<size_t> PlanMods(std::vector<ModDir>& mods) {
    size_t n = mods.size();
    auto on = [&](size_t i) { return !mods[i].off && !mods[i].dup; };
    auto find = [&](const std::string& id) -> int {   // the mod that answers to this id: on, the first by folder name
        for (size_t i = 0; i < n; i++) if (on(i) && !os::StrICmp(mods[i].id.c_str(), id.c_str())) return static_cast<int>(i);
        return -1;
    };
    char b[600];
    for (size_t i = 0; i < n; i++) if (!mods[i].off) {
        int j = find(mods[i].id);
        if (j >= 0 && static_cast<size_t>(j) < i) {
            mods[i].dup = true;
            snprintf(b, sizeof b, "has the same id (%s) as the mod in mods" HS_SEP "%s, which loads instead", mods[i].id.c_str(), mods[j].folder.c_str());
            mods[i].why = b;
        }
    }
    Ver rel = ParseVer(HSML_RELEASE);
    for (size_t i = 0; i < n; i++) {
        ModDir& m = mods[i];
        if (!on(i)) continue;
        if (!m.needsHsml.empty() && CmpVer(rel, ParseVer(m.needsHsml.c_str())) < 0) {
            snprintf(b, sizeof b, "needs HSML %s or newer; this is %s", m.needsHsml.c_str(), HSML_RELEASE);
            m.why = b; continue;
        }
        for (const std::string& c : m.conflicts) {
            int j = find(c);
            if (j < 0 || static_cast<size_t>(j) == i) continue;
            snprintf(b, sizeof b, "conflicts with %s (mods" HS_SEP "%s); remove or switch off one of the two", c.c_str(), mods[j].folder.c_str());
            m.why = b; break;
        }
        if (!m.why.empty()) continue;
        for (const ModDir::Dep& d : m.depends) {
            int j = find(d.id);
            if (j < 0) {
                bool isOff = false;
                for (const ModDir& o : mods) isOff |= o.off && !os::StrICmp(o.id.c_str(), d.id.c_str());
                snprintf(b, sizeof b, isOff ? "needs %s, which is switched off" : "needs %s, which is not installed", d.id.c_str());
                m.why = b; break;
            }
            if (d.ver.empty()) continue;
            const std::string& have = mods[j].version;
            Ver hv = ParseVer(have.c_str());
            if (CmpVer(hv, ParseVer(d.ver.c_str())) >= 0) continue;
            if (have.empty()) snprintf(b, sizeof b, "needs %s %s or newer; it has no version line (counted as 0)", d.id.c_str(), d.ver.c_str());
            else if (!hv.ok) snprintf(b, sizeof b, "needs %s %s or newer; its version \"%s\" can't be read (counted as 0)", d.id.c_str(), d.ver.c_str(), have.c_str());
            else snprintf(b, sizeof b, "needs %s %s or newer; the installed one is %s", d.id.c_str(), d.ver.c_str(), have.c_str());
            m.why = b; break;
        }
    }
    // edges: before[i] = the mods that load before i (its depends and optional that are there and on)
    std::vector<std::vector<size_t>> before(n), after(n);
    for (size_t i = 0; i < n; i++) if (on(i)) {
        auto add = [&](const std::string& id) {
            int j = find(id);
            if (j < 0 || std::find(before[i].begin(), before[i].end(), static_cast<size_t>(j)) != before[i].end()) return;
            before[i].push_back(j); after[j].push_back(i);
        };
        for (const ModDir::Dep& d : mods[i].depends) add(d.id);
        for (const std::string& o : mods[i].optional) if (find(o) != static_cast<int>(i)) add(o);   // (optional on itself: nothing)
    }
    // cycles: i and j in one cycle when each reaches the other (a mod that needs itself: a cycle of one). The shortest
    // way from each mod of a cycle back to itself is its reason
    std::vector<std::vector<int>> from(n);   // from[i][j]: the step before j on the shortest way i -> .. -> j, -1 none
    for (size_t i = 0; i < n; i++) {
        from[i].assign(n, -1);
        std::vector<size_t> q(before[i].begin(), before[i].end());
        for (size_t j : before[i]) from[i][j] = static_cast<int>(i);
        for (size_t h = 0; h < q.size(); h++)
            for (size_t k : before[q[h]]) if (from[i][k] < 0) { from[i][k] = static_cast<int>(q[h]); q.push_back(k); }
    }
    auto cyc = [&](size_t i, size_t j) { return from[i][j] >= 0 && from[j][i] >= 0; };
    for (size_t i = 0; i < n; i++) {
        if (from[i][i] < 0) continue;
        std::vector<size_t> way{i};
        for (int k = from[i][i]; k != static_cast<int>(i); k = from[i][k]) way.push_back(k);
        std::string s = mods[i].id;
        for (size_t w = way.size(); w-- > 0; ) s += " -> " + mods[way[w]].id;   // (way runs backwards: i, then the step before i, ...)
        if (mods[i].why.empty()) mods[i].why = "is in a dependency cycle: " + s + " (each needs the next to load first, so none can)";
    }
    // the order: edges inside a cycle don't count (its mods are skipped anyway), so what is left has no cycle
    std::vector<int> wait(n);
    for (size_t i = 0; i < n; i++) for (size_t j : before[i]) wait[i] += !cyc(i, j);
    std::vector<size_t> order;
    std::vector<bool> done(n);
    while (order.size() < n) {
        size_t i = 0;
        while (done[i] || wait[i]) i++;   // (always found: no cycle left)
        done[i] = true; order.push_back(i);
        for (size_t k : after[i]) if (!cyc(k, i)) wait[k]--;
    }
    return order;
}

// Loads one DLL of a mod; false when it failed (why says how)
bool LoadDll(ModDir& md, const std::string& sub, const std::string& file, int* loaded, int* failed) {
    const char* d = md.folder.c_str(); const char* modDir = md.dir.c_str();
    char dll[HS_PATH]; snprintf(dll, sizeof dll, "%s" HS_SEP "%s" HS_SEP "%s", modDir, sub.c_str(), file.c_str());
    char label[HS_PATH]; snprintf(label, sizeof label, "%s" HS_SEP "%s" HS_SEP "%s", d, sub.c_str(), file.c_str());
    char why[400];
    Info(nullptr, "%s: loading %s", label, dll);   // (before LoadLibrary: a DllMain that crashes is named)
    char err[500], reason[500], how[100];
    void* m = os::LoadLib(dll, err, sizeof err, reason, sizeof reason, how, sizeof how);
    if (!m) {
        Err(nullptr, "%s: load failed (%s)", label, err);
        snprintf(why, sizeof why, "%s did not load (%s)", file.c_str(), reason);
        UiMod(d, modDir, HSML_UI_MOD_FAILED, why); (*failed)++;
        if (md.why.empty()) md.why = why;
        return false;
    }
    if (how[0]) Info(nullptr, "%s: %s", label, how);   // ("loaded through the PE loader")
    auto init = reinterpret_cast<HsmlInitFn>(os::LibSym(m, "HsmlInit"));
    if (!init) { Warn(nullptr, "%s: no HsmlInit export: not a HSML mod (unloaded)", label); os::FreeLib(m); return true; }
    int owner = static_cast<int>(g_owners.size());
    g_owners.push_back(label);
    Info(nullptr, "%s: init", label);
    UiMod(d, modDir, HSML_UI_MOD_LOADING);
    g_curFolder = d; g_owner = owner; g_initMod = g_owners[owner].c_str();
    void* guard = os::CrashGuardOn(InitCrash);
    int ok = init(&g_api, modDir);
    os::CrashGuardOff(guard);
    g_curFolder = nullptr; g_owner = -1; g_initMod = nullptr;
    if (ok) { UiMod(d, modDir, HSML_UI_MOD_RUNNING); Info(nullptr, "%s: loaded", label); (*loaded)++; return true; }
    int n = Unchain(owner);
    snprintf(why, sizeof why, "%s did not start (its HsmlInit returned 0; hsml.log has its lines)", file.c_str());
    UiMod(d, modDir, HSML_UI_MOD_FAILED, why);
    Err(nullptr, "%s: not installed (its HsmlInit returned 0; see its lines above): %d hook(s) taken out, its menu page (if any) dropped; the DLL stays loaded", label, n);
    (*failed)++;
    if (md.why.empty()) md.why = why;
    return false;
}

void LoadMods() {
    char modsDir[HS_PATH];
    snprintf(modsDir, sizeof modsDir, "%s" HS_SEP "mods", g_dir);
    std::vector<std::string> dirs;
    if (!os::List(modsDir, true, "", dirs)) { Info(nullptr, "no mods folder"); return; }
    std::sort(dirs.begin(), dirs.end());
    // every folder with a DLL is a mod: its DLLs and its mod.txt, read before anything loads (Linux: its .so files; a
    // folder may hold both, each OS loads its own)
    std::vector<ModDir> mods;
    bool fallbackOff = false;   // (HS_LIB_FALLBACK files exist in a folder but the player turned them off: said once)
    for (const std::string& d : dirs) {
        ModDir md;
        md.folder = d; md.dir = std::string(g_dir) + HS_SEP "mods" HS_SEP + d;
        md.off = d[0] == '-' || d[0] == '_';
        md.id = d.substr(md.off ? 1 : 0);
        for (const char* sub : {"hsml", "hookshot"}) {   // hsml\: any port; hookshot\: the 1.0 layout, still read
            char subDir[HS_PATH]; snprintf(subDir, sizeof subDir, "%s" HS_SEP "%s", md.dir.c_str(), sub);
            std::vector<std::string> files;
            if (!os::List(subDir, false, HS_LIB, files)) continue;
            for (const std::string& file : files) {
                bool twin = false;   // a DLL name in both hsml\ and hookshot\ loads once (from hsml\)
                for (auto& x : md.dlls) twin |= !os::StrICmp(x.file.c_str(), file.c_str());
                md.dlls.push_back({sub, file, twin});
            }
        }
        if (md.dlls.empty() && HS_LIB_FALLBACK[0]) {   // no HS_LIB file in either folder: HS_LIB_FALLBACK files, per mod folder
            const bool on = os::LibFallbackOn();
            for (const char* sub : {"hsml", "hookshot"}) {
                char subDir[HS_PATH]; snprintf(subDir, sizeof subDir, "%s" HS_SEP "%s", md.dir.c_str(), sub);
                std::vector<std::string> files;
                if (!os::List(subDir, false, HS_LIB_FALLBACK, files)) continue;
                if (!on) {
                    if (!fallbackOff && !files.empty()) { Info(nullptr, "%s fallback off (HSML_LINUX_DLL=0)", HS_LIB_FALLBACK); fallbackOff = true; }
                    continue;
                }
                for (const std::string& file : files) {
                    bool twin = false;
                    for (auto& x : md.dlls) twin |= !os::StrICmp(x.file.c_str(), file.c_str());
                    md.dlls.push_back({sub, file, twin});
                }
            }
        }
        if (md.dlls.empty()) continue;
        ReadModTxt(md);
        mods.push_back(md);
    }
    std::vector<size_t> order = PlanMods(mods);
    bool moved = false;
    for (size_t k = 0; k < order.size(); k++) moved |= order[k] != k;
    if (moved) {
        std::string s;
        for (size_t i : order) if (!mods[i].off && mods[i].why.empty()) s += (s.empty() ? "" : ", ") + mods[i].folder;
        Info(nullptr, "load order (dependencies first): %s", s.c_str());
    }
    int loaded = 0, failed = 0, skipped = 0;
    for (size_t i : order) {
        ModDir& md = mods[i];
        const char* d = md.folder.c_str();
        if (md.off) {   // (as before mod.txt was read: a line per DLL)
            for (auto& x : md.dlls)
                if (x.twin) Info(nullptr, "%s" HS_SEP "%s" HS_SEP "%s: skipped (already loaded from hsml" HS_SEP ")", d, x.sub.c_str(), x.file.c_str());
                else { Info(nullptr, "%s" HS_SEP "%s" HS_SEP "%s: off (folder name starts with %c)", d, x.sub.c_str(), x.file.c_str(), d[0]); UiMod(d, md.dir.c_str(), HSML_UI_MOD_OFF); }
            continue;
        }
        if (md.why.empty())   // a mod it depends on was skipped or failed (placed before this one, so known by now)
            for (const ModDir::Dep& dep : md.depends) {
                for (const ModDir& o : mods) if (!o.off && !o.dup && !os::StrICmp(o.id.c_str(), dep.id.c_str())) {
                    if (!o.why.empty()) md.why = "needs " + dep.id + ", which did not load: " + o.why;
                    break;
                }
                if (!md.why.empty()) break;
            }
        if (!md.why.empty()) {
            Warn(nullptr, "%s: not loaded: %s", d, md.why.c_str());
            UiMod(d, md.dir.c_str(), HSML_UI_MOD_FAILED, md.why.c_str());
            skipped++;
            continue;
        }
        for (auto& x : md.dlls)
            if (x.twin) Info(nullptr, "%s" HS_SEP "%s" HS_SEP "%s: skipped (already loaded from hsml" HS_SEP ")", d, x.sub.c_str(), x.file.c_str());
            else LoadDll(md, x.sub, x.file, &loaded, &failed);
    }
    char tail[64] = "";
    if (skipped) snprintf(tail, sizeof tail, ", %d skipped", skipped);
    Logf(failed || skipped ? HSML_LOG_WARNING : HSML_LOG_INFO, nullptr, "%d mod(s) loaded%s%s", loaded, tail, failed || skipped ? (failed ? ", some failed (see above)" : " (see above)") : "");
}

// The ports known by name: they always get hsml.log, so missing symbols show there. Any other exe is a port only if it
// has f_ symbols; without them HSML only forwards and writes nothing.
// (Linux: the same names without .exe; a port is the binary, bin/hookshot, not its launcher script)
const struct { const char* exe; const char* port; } kKnown[] = {
    {"hookshot" HS_EXE, "hookshot"}, {"longshot" HS_EXE, "longshot"}, {"triforce" HS_EXE, "triforce"}, {"relink-game" HS_EXE, "relink"},
    {"longshot-game" HS_EXE, "longshot"},   // Longshot nightlies ~1100+: the game is longshot-game.exe, longshot.exe the launcher
    {"rekarina" HS_EXE, "rekarina"},        // ReKarina: <install>\game\Rekarina.exe (the one beside game\ is its launcher: no f_)
};

void PortOf(const char* exe, bool* known) {
    const char* sl = strrchr(exe, HS_SEPC);
    const char* nm = sl ? sl + 1 : exe;
    *known = false;
    for (auto& k : kKnown) if (!os::StrICmp(nm, k.exe)) { snprintf(g_port, sizeof g_port, "%s", k.port); *known = true; return; }
    snprintf(g_port, sizeof g_port, "%s", nm);
    char* dot = strrchr(g_port, '.'); if (dot) *dot = 0;
    for (char* c = g_port; *c; c++) *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
}

void GameDirOf(const char* exe) {
    strcpy(g_dir, exe);
    *strrchr(g_dir, HS_SEPC) = 0;                                         // the exe's folder
    char* s = strrchr(g_dir, HS_SEPC);
    if (s && !os::StrICmp(s + 1, "bin")) *s = 0;                             // <game>\bin\x.exe -> <game>
}

void Start(const char* proxy, const char* how) {
    if (!os::ExePath(g_exe, sizeof g_exe)) return;
    bool known;
    PortOf(g_exe, &known);
    GameDirOf(g_exe);
    u64 base = os::MainBase();
    bool syms = syms::Load(g_syms, g_exe, base);                         // (log not open yet: silent)
    ImageOf(base);
    if (!syms && known) {   // a launcher with the port's name (Hookshot: <game>\hookshot.exe starts bin\hookshot.exe): silent
        char inBin[HS_PATH];
        snprintf(inBin, sizeof inBin, "%s" HS_SEP "bin" HS_SEP "%s", g_dir, strrchr(g_exe, HS_SEPC) + 1);
        if (os::StrICmp(inBin, g_exe) && os::Exists(inBin)) return;
        char game[HS_PATH];   // Longshot nightlies: <game>\longshot.exe (launcher) starts <game>\longshot-game.exe
        snprintf(game, sizeof game, "%s" HS_SEP "longshot-game" HS_EXE, g_dir);
        if (os::Exists(game)) return;
    }
    if (!known && !syms) return;
    KeepOldLogs();
    char path[HS_PATH]; snprintf(path, sizeof path, "%s" HS_SEP "hsml.log", g_dir);
    g_log = fopen(path, "w");
    char self[HS_PATH] = "?";
    os::ModuleOf(reinterpret_cast<const void*>(&Start), self, sizeof self, nullptr);
    Info(nullptr, "HSML %s (%s, through %s) in %s (port %s), game folder %s", HSML_RELEASE, self, proxy, g_exe, g_port, g_dir);
    Info(nullptr, "start: %s, thread %lu", how, os::ThreadId());
    if (!syms) { Err(nullptr, "symbols: %s: mods not loaded", g_syms.why.c_str()); return; }
    Info(nullptr, "symbols: %zu guest functions, from the %s", g_syms.guest.size(), g_syms.source.c_str());
    g_hookLock.Init();
    u64 mem, main;
    MemLayout(&mem, &main);
    g_mainNow = main;
    g_api = {HSML_VERSION, sizeof(HsmlApi), mem, main, g_dir, HostOf, Hook, ApiLog, HostSym, HookHost,
             g_port, g_exe, HSML_RELEASE, MenuRegister, MenuOpenPage, MenuIsOpen, MenuTakesPad, ApiLogLevel};
    LoadUi();
    ApplyOnOff();
    LoadMods();
    __atomic_store_n(&g_startDone, 1, __ATOMIC_SEQ_CST);   // from here on Hook refuses (the game's threads may run)
    Info(nullptr, "start-up done: Hook and HookHost now refuse");
}

}  // namespace

#if defined(HS_TEST)   // offline (build.sh test): symbols and prologues of the given functions against the exe mapped as an image
static int Check(const char* label, u64 h, bool hook, u64 base) {
    if (!h) { Err(nullptr, "%s MISSING", label); return 1; }
    if (!hook) { Info(nullptr, "%s rva %llx found", label, static_cast<unsigned long long>(h - base)); return 0; }
    x64::Plan pl = x64::PlanSteal(reinterpret_cast<const u8*>(h));
    if (pl.ok) Info(nullptr, "%s rva %llx prologue ok (%d bytes)", label, static_cast<unsigned long long>(h - base), pl.len);
    else Err(nullptr, "%s rva %llx PROLOGUE BAD: %s, byte %02x at +%d", label, static_cast<unsigned long long>(h - base), pl.why, pl.badByte, pl.badAt);
    return !pl.ok;
}
int main(int argc, char** argv) {
    g_log = stdout; g_logLock.Init();
    if (argc < 2) { printf("usage: hsmltest <exe> [h<guest> | <guest> | @<host symbol> | all] ...\n"); return 2; }
    u64 base; char err[300];
    if (!os::MapImage(argv[1], &base, err, sizeof err)) { Err(nullptr, "map failed (%s)", err); return 1; }
    bool known; PortOf(argv[1], &known);
    if (!syms::Load(g_syms, argv[1], base)) { Err(nullptr, "symbols: %s", g_syms.why.c_str()); return 1; }
    Info(nullptr, "port %s: %zu guest functions, from the %s", g_port, g_syms.guest.size(), g_syms.source.c_str());
    u64 mem, main; MemLayout(&mem, &main);
    g_mainNow = main;
    ImageOf(base);
    int bad = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "all")) {   // every f_ function: could HSML hook it? (no result code: a survey)
            std::map<std::string, int> why;
            size_t ok = 0, jmps = 0;
            for (auto& s : g_syms.guest) {
                const u8* t = reinterpret_cast<const u8*>(s.host);
                x64::Plan pl = x64::PlanSteal(t);
                if (pl.ok) { ok++; jmps += ForeignJmp(t) != 0; continue; }
                char k[128]; snprintf(k, sizeof k, "%s (byte %02x at +%d)", pl.why, pl.badByte, pl.badAt);
                why[k]++;
            }
            Info(nullptr, "all: %zu of %zu functions hookable (%zu of them start with a jmp out of the exe)", ok, g_syms.guest.size(), jmps);
            std::vector<std::pair<int, std::string>> top;
            for (auto& w : why) top.push_back({w.second, w.first});
            std::sort(top.rbegin(), top.rend());
            for (size_t k = 0; k < top.size() && k < 12; k++) Info(nullptr, "  %6d %s", top[k].first, top[k].second.c_str());
            continue;
        }
        if (argv[i][0] == '@') { bad += Check(argv[i] + 1, HostSym(argv[i] + 1), true, base); continue; }
        bool hook = argv[i][0] == 'h';   // h<addr>: will be hooked, so its first bytes must be movable
        u64 g = strtoull(argv[i] + hook, nullptr, 16);
        char label[32]; snprintf(label, sizeof label, "f_%llx", static_cast<unsigned long long>(g));
        bad += Check(label, HostOf(g), hook, base);
    }
    return bad;
}
#elif !defined(HS_CORE_ONLY)   // (HS_CORE_ONLY: tests/ include this file and drive the functions above themselves)
// Called by the proxy DLL after it set up forwarding: at the exe's entry point, or inside its DllMain (`how` says which,
// for the log); on Linux by the preloaded stage 0 in its constructor. Once per process: on Windows the named mutex also
// keeps out a HSML 1.x loader (dbghelp.dll / winmm.dll with the loader built in) that runs in the same process.
HS_EXPORT int HsmlCoreStartFrom(const char* proxy, const char* how) {
    static int once;
    if (__atomic_exchange_n(&once, 1, __ATOMIC_SEQ_CST)) return 0;
    if (!os::FirstInProcess()) return 0;
    g_logLock.Init();
    Start(proxy ? proxy : "?", how ? how : "?");
    return 1;
}
#ifdef _WIN32
// The proxies of HSML 2.0 call this one, always from DllMain
extern "C" __declspec(dllexport) int HsmlCoreStart(const char* proxy) {
    return HsmlCoreStartFrom(proxy, "inside DllMain (a proxy from before HSML 2.1)");
}
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
#endif
#endif

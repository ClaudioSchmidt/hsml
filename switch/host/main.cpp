// HSML on Switch: the HSML module (exlaunch, shipped as HSML\exefs\subsdk3; design: ../DESIGN.md, contract:
// ../hsml_nx.h). It has no game mod of its own. It carries the Mod Menu (../modmenu_nx.inc) with menu version 4, so it
// outranks the menu every released mod carries (3): installed, it hosts the menu and the mods are its clients, without
// a rebuild. What a hosting mod did for the menu, this module does itself:
//   - a hook in the game's npad read loop (OFF_PAD): the raw pads of every controller, read through the game's own
//     GetNpadStates stubs (so it does not matter which mod cleared the game's copy first), go to the menu (HsmlNxPad),
//     and while the menu has the pads the game's copy is cleared
//   - a hook in the camera views' update (OFF_VIEW): the menu's frame (HsmlNxFrame) is made for the gameplay camera's
//     view, once a game frame; without one for a quarter second (title, cutscene) the npad hook makes it instead
//   - the SD card under its own mount, hsmlsd: the menu's settings stay sdmc:/OoT-Mods/mod_menu.txt
//   - the log: the newest lines in a 64 KB ring (HsmlNxLogNewest / HsmlNxLogGet, for the menu's Log page) and in the
//     emulator's log; the mods' lines come through HsmlNxHost::Log
// Built by host/build.sh (HSML_HOST_PROBE: the probe of 2026-11-25, no menu: the hook, the pads, the mount, the log).
#include "lib.hpp"
#include "nn/fs.hpp"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include "hsml_nx.h"
#include "nx_fs.hpp"

namespace nn::fs { Result MountSdCard(char const* mount); }   // (the mods import it the same way)

#define HSML_RELEASE "2.1.2"

namespace {

inline uintptr_t Main() { return exl::util::modules::GetTargetStart(); }
inline u64 Ticks() { u64 t; asm volatile("mrs %0, cntpct_el0" : "=r"(t)); return t; }
inline u64 TickHz() { u64 f; asm volatile("mrs %0, cntfrq_el0" : "=r"(f)); return f ? f : 19200000; }
struct Spin {
    std::atomic_flag f = ATOMIC_FLAG_INIT;
    void lock() { while (f.test_and_set(std::memory_order_acquire)) asm volatile("yield"); }
    void unlock() { f.clear(std::memory_order_release); }
};

// ---- the log: a ring of the newest 256 lines (64 KB), and the emulator's log ----
// Lines are numbered from 1 on. Any thread writes (the game's, the drawing threads', a mod's AI thread): a spin lock
// around the copy into the ring, nothing else under it. A line longer than the slot is cut. Each line keeps its time
// (ms since this module's first line, about the game's start: the Log page shows it as h:m:s; no clock call here)
constexpr int LOG_LINES = 256;
struct LogSlot { u32 seq, ms; u8 level; char mod[19]; char text[228]; };
static_assert(sizeof(LogSlot) == 256, "one slot is 256 bytes: 64 KB for the ring");
LogSlot g_log[LOG_LINES];
u32 g_logSeq;   // the newest line's number (0: none yet)
u64 g_logT0;    // the tick of the first line
Spin g_logLock;
void Cut(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; i++) dst[i] = src[i] == '\n' || src[i] == '\r' ? ' ' : src[i];
    dst[i] = 0;
}
void LogLine(const char* mod, int level, const char* text) {
    if (!mod) mod = "?";
    if (!text) text = "";
    bool own = __builtin_strcmp(mod, "HSML") == 0;
    u64 now = Ticks();
    {
        g_logLock.lock();
        if (!g_logT0) g_logT0 = now ? now : 1;
        u32 s = ++g_logSeq;
        LogSlot& l = g_log[s % LOG_LINES];
        l.ms = static_cast<u32>((now - g_logT0) / (TickHz() / 1000));
        l.level = static_cast<u8>(level < 0 ? 0 : level > 2 ? 2 : level);
        // (HSML's own lines carry the emulator log's tag: the ring has the mod's name for that)
        Cut(l.mod, sizeof l.mod, mod); Cut(l.text, sizeof l.text, own && !__builtin_strncmp(text, "[hsml] ", 7) ? text + 7 : text);
        l.seq = s;
        g_logLock.unlock();
    }
    // the emulator's log: "[hsml]" for HSML's own lines (they carry it), the mod's name for a mod's
    const char* lv = level >= HSML_NX_LOG_ERROR ? "error: " : level == HSML_NX_LOG_WARN ? "warning: " : "";
    char b[512];
    if (own && !__builtin_strncmp(text, "[hsml] ", 7)) snprintf(b, sizeof b, "[hsml] %s%s", lv, text + 7);
    else if (own) snprintf(b, sizeof b, "%s%s", lv, text);
    else snprintf(b, sizeof b, "[hsml] [%s] %s%s", mod, lv, text);
    Logging.Log(static_cast<const char*>(b));
}
// HSML's own lines, printf-like. The emulator log gets them with the "[hsml]" tag they carry; the ring without it
void HsLog(int level, const char* fmt, ...) {
    char b[480];
    va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a);
    LogLine("HSML", level, b);
}

}  // namespace

// For the menu's Log page (LogRead below) and any reader in this module; no other module can call them. Any thread;
// each call takes the ring's lock briefly.
struct HsmlNxLogLine { u32 seq, ms; int level; char mod[19]; char text[228]; };
// the newest line's number (lines count from 1; 0 = none yet). The ring keeps the last 256: newest - 255 .. newest
u32 HsmlNxLogNewest() { g_logLock.lock(); u32 s = g_logSeq; g_logLock.unlock(); return s; }
// line `seq` into *out; false when it is not written yet or has left the ring
bool HsmlNxLogGet(u32 seq, HsmlNxLogLine* out) {
    if (!seq || !out) return false;
    g_logLock.lock();
    const LogSlot& l = g_log[seq % LOG_LINES];
    bool ok = l.seq == seq;
    if (ok) {
        out->seq = seq; out->ms = l.ms; out->level = l.level;
        __builtin_memcpy(out->mod, l.mod, sizeof out->mod); __builtin_memcpy(out->text, l.text, sizeof out->text);
    }
    g_logLock.unlock();
    return ok;
}

namespace {

// ---- the SD card: mounted under hsmlsd at the first use (the menu's settings, read at the first pad read) ----
// MountSdCard first, MountSdCardForDebug where that is refused, as the mods do
std::atomic<int> g_sd{0};   // 0 not tried, 1 mounted, 2 not available
Spin g_sdLock;
bool SdOk() {
    if (int s = g_sd.load()) return s == 1;
    g_sdLock.lock();
    if (!g_sd.load()) {
        bool ok = nn::fs::MountSdCard("hsmlsd") == 0 || nn::fs::MountSdCardForDebug("hsmlsd") == 0;
        g_sd = ok ? 1 : 2;
        HsLog(ok ? HSML_NX_LOG_INFO : HSML_NX_LOG_WARN, "[hsml] SD card %s", ok ? "mounted as hsmlsd" : "not available: the menu's settings are not read or saved");
    }
    g_sdLock.unlock();
    return g_sd.load() == 1;
}

}  // namespace

// ---- the Mod Menu: this module's side of it ----
#ifndef HSML_HOST_PROBE
#include "menu.hpp"
namespace {
void HsLogMod(const char* mod, int level, const char* text) { LogLine(mod, level, text); }
// The Log page's lines (hsui::Host::LogRead, the contract of the PC core's LogRead): `line` for every line in the ring
// after `after`, oldest first, then the newest line's number (line null: only that). Each line is copied out of the
// ring first, so `line` runs without the ring's lock; a line pushed out meanwhile is left out
uint64_t HsLogRead(uint64_t after, void (*line)(void*, const hsui::LogLine*), void* user) {
    u32 newest = HsmlNxLogNewest();
    if (!line) return newest;
    u64 from = newest > LOG_LINES ? newest - LOG_LINES + 1 : 1;
    if (after + 1 > from) from = after + 1;
    for (u64 s = from; s <= newest; s++) {
        HsmlNxLogLine l;
        if (!HsmlNxLogGet(static_cast<u32>(s), &l)) continue;
        hsui::LogLine m = {l.seq, l.level, l.ms, l.mod, l.text};
        line(user, &m);
    }
    return newest;
}
}  // namespace
// Dear ImGui's asserts (switch/nx_imconfig.h): logged once per site, the game goes on. A mod defines its own in
// sdk/hsml_menu.cpp; this module has no such file, and without this one the name was an import that only another
// module's export could satisfy (2.1 Phase 2)
extern "C" void HsmlImAssert(const char* expr, const char* file, int line) {
    static const char* seenF[32]; static int seenL[32], seen;
    for (int i = 0; i < seen; i++) if (seenF[i] == file && seenL[i] == line) return;
    if (seen < 32) { seenF[seen] = file; seenL[seen] = line; seen++; }
    HsLog(HSML_NX_LOG_WARN, "[hsml] imgui assert (not fatal): %s at %s:%d", expr, file, line);
}
#define HSML_NX_LOG(...) HsLog(HSML_NX_LOG_INFO, __VA_ARGS__)
#define HSML_NX_LOG_LINE(mod, level, text) HsLogMod(mod, level, text)
#define HSML_NX_LOG_READ HsLogRead
#define HSML_NX_TAG "[hsml]"
#define HSML_NX_SD "hsmlsd"
#define HSML_NX_SD_OK SdOk()
#define HSML_NX_NAME "HSML"
#define HSML_NX_VERSION HSML_RELEASE
#define HSML_NX_RELEASE HSML_RELEASE
#define HSML_NX_AUTHOR "ClaudioSchmidt"
#define HSML_NX_ABOUT "The shared Mod Menu for Switch mods: installed once, it shows every mod's settings page and keeps the log."
#define HSML_NX_META "link = GameBanana | https://gamebanana.com/mods/741559\nlink = GitHub | https://github.com/ClaudioSchmidt/hsml\nlicense = MIT\n"
#define HSML_NX_BRAND "HSML Mod Menu"
#define HSML_NX_BRAND_SHORT "HSML"
#define HSML_NX_NO_ENTRY
#include "modmenu_nx.inc"
#endif

namespace {

// ---- the npad read loop (main+0x34693d0; disassembly: oot-first-person/docs/findings/switch-menu.md) ----
// Five GetNpadStates calls (one per controller style) store their stub's tag at [x29-0x1c] and join at main+0x3469564;
// the fifth (tag 0) jumps straight to 0x3469568. Then: 0x3469568 cmp w22, #9 (Sprint-Button's hook), two csel on those
// flags, 0x3469578 ldr w8, [x21, x9, lsl #2] (ours), 0x346957c ldur (Ragdoll's), 0x3469580 cmp w8, w9 (Immersive
// Camera's). Ours is the one free instruction there all five paths reach that is no branch and not PC-relative, and
// the condition flags are dead at it (exlaunch's inline hook does not keep them; the next cmp sets them again). Slot
// x22, frame x29: [x29-0x18] the states (16 of 0x28 bytes: sample, buttons, sticks, attributes), [x29-4] the npad id.
// It runs after Sprint-Button's hook and before Ragdoll's and Immersive Camera's
constexpr uintptr_t OFF_PAD = 0x3469578;
constexpr uintptr_t OFF_NPAD_STUBS[5] = {0x3c42800, 0x3c42830, 0x3c427f0, 0x3c42810, 0x3c42820};   // by tag
struct Word { uintptr_t off; u32 word; bool taken; };   // taken: another mod may have a branch there (its hook)
constexpr Word PAD_WORDS[] = {
    {0x3469564, 0xB81E43A8, false},   // stur w8, [x29, #-0x1c]   (the join: the tag)
    {0x3469568, 0x710026DF, true},    // cmp w22, #9              (Sprint-Button)
    {0x3469570, 0x9A9F32C9, false},   // csel x9, x22, xzr, lo
    {0x3469574, 0x9A95311B, false},   // csel x27, x8, x21, lo
    {OFF_PAD,   0xB8697AA8, true},    // ldr w8, [x21, x9, lsl #2] (ours)
    {0x346957C, 0xB85E43A9, true},    // ldur w9, [x29, #-0x1c]   (Ragdoll Button)
    {0x3469580, 0x6B09011F, true},    // cmp w8, w9               (Immersive Camera)
    {0x3c42800, 0xB00083F0, false},   // adrp x16 (each GetNpadStates stub)
    {0x3c42830, 0xB00083F0, false}, {0x3c427f0, 0xB00083F0, false}, {0x3c42810, 0xB00083F0, false}, {0x3c42820, 0xB00083F0, false},
};
bool PadSiteOk() {
    bool ok = true;
    for (const Word& w : PAD_WORDS) {
        u32 now = *reinterpret_cast<const u32*>(Main() + w.off);
        if (now == w.word) continue;
        if (w.taken && (now & 0xFC000000u) == 0x14000000u) {   // another mod's hook (exlaunch: a b): fine next to ours
            HsLog(HSML_NX_LOG_INFO, "[hsml] npad loop: main+%#lx hooked by another mod (%08x)%s", w.off, now, w.off == OFF_PAD ? ", chained" : "");
            continue;
        }
        HsLog(HSML_NX_LOG_ERROR, "[hsml] npad loop: main+%#lx is %08x, expected %08x: not this game build, no pad hook (no menu)", w.off, now, w.word);
        ok = false;
    }
    return ok;
}

// the raw pads, per controller slot (0..8): what the stub gives now, whoever cleared the game's copy. A slot the loop
// has not read for half a second (unplugged) counts as nothing held
struct SlotPad { u64 buttons, tick; s32 lx, ly; };
SlotPad g_pads[9];
struct RawState { s64 sampling; u64 buttons; s32 stick[4]; u32 attr, pad; };
u64 g_padCalls, g_padReads;

#ifndef HSML_HOST_PROBE
// ---- where the menu's frame is made (2.1.0 fix, measured 2026-11-25: DESIGN.md, Frame site) ----
// The npad loop runs twice a game frame and the camera views four times, each on one of a pool of 6 to 12 threads; one of
// those jobs is on the frame's critical path, and a paint (about 12 ms) made there lengthens the frame by all of it. So
// the frame call comes from the gameplay camera's view (OnView), once a frame, where Immersive Camera paints when it
// hosts. Where there is no gameplay view (title screen, no save loaded, a cutscene camera: none for a quarter second),
// the npad hook makes it on every second call. Hook refused: the npad hook makes it on every call, as before 2.1.0.
// HsmlNxPad and HsmlNxFrame never run at the same time (g_menuBusy): a pad change that comes during a frame on another
// thread is kept and handed to the menu right after that frame (or by the next pad read)
std::atomic<bool> g_viewHooked{false};
std::atomic<u64> g_viewTick{0};   // the tick of the last gameplay view (0: none yet)
std::atomic_flag g_menuBusy = ATOMIC_FLAG_INIT;
Spin g_pendLock;
bool g_pend; u64 g_pendB; float g_pendLx, g_pendLy;
void PendDrain() {   // (holds g_menuBusy)
    g_pendLock.lock();
    bool p = g_pend; u64 b = g_pendB; float lx = g_pendLx, ly = g_pendLy; g_pend = false;
    g_pendLock.unlock();
    if (p) HsmlNxPad(b, lx, ly);
}
// the pads to the menu, and its frame when `frame`
void MenuFromPad(u64 b, float lx, float ly, bool frame) {
    if (g_menuBusy.test_and_set(std::memory_order_acquire)) {   // a frame runs on another thread: keep the pads for after it
        g_pendLock.lock(); g_pend = true; g_pendB = b; g_pendLx = lx; g_pendLy = ly; g_pendLock.unlock();
        return;
    }
    g_pendLock.lock(); g_pend = false; g_pendLock.unlock();   // (this read is newer than a kept one)
    HsmlNxPad(b, lx, ly);
    if (frame) HsmlNxFrame();   // (at most 70 ImGui frames a second, however often it is called)
    PendDrain();
    g_menuBusy.clear(std::memory_order_release);
}
#endif

#ifdef HSML_HOST_PROBE
// probe: what the game's copy has against the raw read, on every change; the first lines of each kind only
void ProbeLog(u64 slot, u32 tag, u64 game, u64 raw, s32 lx, s32 ly) {
    static u64 lastGame = ~0ull, lastRaw = ~0ull; static int lines;
    if ((game == lastGame && raw == lastRaw) || lines >= 400) return;
    lastGame = game; lastRaw = raw; lines++;
    HsLog(HSML_NX_LOG_INFO, "[hsml] probe pad: slot %llu tag %u game %05llx raw %05llx%s stick %d,%d", static_cast<unsigned long long>(slot), tag,
          static_cast<unsigned long long>(game), static_cast<unsigned long long>(raw), game != raw ? " (differs: a mod cleared the game's copy)" : "", lx, ly);
}
#endif

void OnPad(u64 slot, uintptr_t fp) {
    if (slot > 8 || !fp) return;
    uintptr_t states = *reinterpret_cast<const uintptr_t*>(fp - 0x18);
    u32 tag = *reinterpret_cast<const u32*>(fp - 0x1c), id = *reinterpret_cast<const u32*>(fp - 4);
    if (!states) return;
    u64 now = Ticks();
    // (2.1.0: no hold at the start any more. The GPU loss in the first second is fritchii's own: 5 of 30 starts without
    // this module, 2 of 30 with it; DESIGN.md, First seconds)
    if (g_padCalls++ == 0) HsLog(HSML_NX_LOG_INFO, "[hsml] npad loop: first call (slot %llu, tag %u, npad id %#x)", static_cast<unsigned long long>(slot), tag, id);
    if (tag < 5) {
        RawState raw[1]{};
        using Stub = int (*)(RawState*, int, const u32*);
        if (reinterpret_cast<Stub>(Main() + OFF_NPAD_STUBS[tag])(raw, 1, &id) > 0) {
            g_pads[slot] = {raw[0].buttons, now ? now : 1, raw[0].stick[0], raw[0].stick[1]};
            g_padReads++;
#ifdef HSML_HOST_PROBE
            ProbeLog(slot, tag, *reinterpret_cast<const u64*>(states + 8), raw[0].buttons, raw[0].stick[0], raw[0].stick[1]);
#endif
        }
    }
    // every fresh slot's buttons; the left stick of the one pushed furthest
    u64 held = 0; s32 lx = 0, ly = 0; long long best = -1;
    for (const SlotPad& p : g_pads) {
        if (!p.tick || now - p.tick > TickHz() / 2) continue;
        held |= p.buttons;
        long long d = static_cast<long long>(p.lx) * p.lx + static_cast<long long>(p.ly) * p.ly;
        if (d > best) { best = d; lx = p.lx; ly = p.ly; }
    }
#ifndef HSML_HOST_PROBE
    // the frame from here only without a gameplay view for a quarter second (every second call), or on every call when
    // the view hook was refused. A change of the frame's site is logged (the first 40)
    bool hooked = g_viewHooked.load(std::memory_order_relaxed);
    u64 vt = g_viewTick.load(std::memory_order_relaxed);
    bool fromPad = !hooked || !vt || now - vt > TickHz() / 4;
    static int wasFromPad = -1; static int siteLines; static u64 n;
    if (hooked && (fromPad ? 1 : 0) != wasFromPad && siteLines < 40) {
        siteLines++;
        HsLog(HSML_NX_LOG_INFO, "[hsml] frame call: %s", fromPad ? "from the npad hook (no gameplay view for 0.25 s)" : "from the gameplay camera's view");
    }
    wasFromPad = fromPad;
    MenuFromPad(held, static_cast<float>(lx) / 32767.f, static_cast<float>(ly) / 32767.f, fromPad && (!hooked || (++n & 1)));
    // the menu has the pads: the game gets nothing (buttons and both sticks of all 16 states; the mods after this hook
    // read the raw pads themselves, or clear the same again)
    if (NxmApiTakesPad())
        for (int i = 0; i < 16; i++) __builtin_memset(reinterpret_cast<void*>(states + i * 0x28 + 8), 0, 0x18);
#else
    (void)held; (void)lx; (void)ly;
    if (!SdOk()) return;
    static bool read;   // the probe reads the menu's settings once through its own mount (nx_fs.hpp: no call that can fail)
    if (!read) {
        read = true;
        static char text[2048];
        long n = hsnx::ReadText("hsmlsd:/OoT-Mods/mod_menu.txt", text, sizeof text);
        HsLog(HSML_NX_LOG_INFO, "[hsml] probe: hsmlsd:/OoT-Mods/mod_menu.txt %s (%ld bytes)", n >= 0 ? "read" : "not there", n);
    }
#endif
}

HOOK_DEFINE_INLINE(PadHook) {
    static void Callback(exl::hook::InlineCtx* ctx) { OnPad(ctx->X[22], ctx->X[29]); }
};

#ifndef HSML_HOST_PROBE
// ---- the camera views' update (the frame site; found 2026-11-25, hsml/out/measure) ----
// main+0x4c5064 `stp s3, s0, [x20, #48]` runs once per view and update, x19 the view manager, x20 the view. Free for an
// inline hook: no branch, not PC-relative, and the condition flags are dead there (Immersive Camera's hook on the next
// instruction already clobbers them). Checked by its word and its neighbours'; 0x4c5068 is Immersive Camera's view hook
// (its word or a `b`). The hooked store writes s3 / s0 (the view matrix's m[10] / m[11] at view+0x30 / +0x34) after the
// callback: the hook takes the float context (exlaunch's float entry saves and restores q0-q31). 2.1.0 as first packed
// had the plain context (x0-x29 only): the menu frame's float work went into the game's view matrix (a camera far off at
// load, Immersive Camera's third person camera inside Link's head)
constexpr uintptr_t OFF_VIEW = 0x4c5064;
constexpr Word VIEW_WORDS[] = {
    {0x4c5060, 0x1E214000, false},   // fneg s0, s0
    {OFF_VIEW, 0x2D060283, false},   // stp s3, s0, [x20, #48]   (ours)
    {0x4c5068, 0xF9401268, true},    // ldr x8, [x19, #0x20]     (Immersive Camera)
    {0x4c506c, 0xB4005868, false},   // cbz x8, ...
};
bool ViewSiteOk() {
    bool ok = true;
    for (const Word& w : VIEW_WORDS) {
        u32 now = *reinterpret_cast<const u32*>(Main() + w.off);
        if (now == w.word) continue;
        if (w.taken && (now & 0xFC000000u) == 0x14000000u) {
            HsLog(HSML_NX_LOG_INFO, "[hsml] view update: main+%#lx hooked by another mod (%08x)", w.off, now);
            continue;
        }
        HsLog(HSML_NX_LOG_WARN, "[hsml] view update: main+%#lx is %08x, expected %08x: no view hook; the menu's frame comes from the npad hook (slower)", w.off, now, w.word);
        ok = false;
    }
    return ok;
}
// Is `view` the gameplay camera's? The facts come from Immersive Camera's findings (its IsGameplayView): a camera view
// object starts with the vtable main+0x4bf8a88; the game's camera manager is the object the pointer at main+0x4c86bc0
// points to (null before a save is loaded); its camera count is the u32 at +0x20 and its camera array the pointer at
// +0x28; the gameplay camera is the array's first entry, and that camera's view is the pointer at its +0x78
constexpr uintptr_t OFF_VIEW_VTABLE = 0x4bf8a88, OFF_CAMERA_MANAGER = 0x4c86bc0;
template <class T> T Peek(uintptr_t a) { return *reinterpret_cast<const T*>(a); }
bool GameplayView(uintptr_t view) {
    if (!view || Peek<uintptr_t>(view) != Main() + OFF_VIEW_VTABLE) return false;
    uintptr_t slot = Peek<uintptr_t>(Main() + OFF_CAMERA_MANAGER);
    uintptr_t manager = slot ? Peek<uintptr_t>(slot) : 0;
    if (!manager || Peek<u32>(manager + 0x20) == 0) return false;
    uintptr_t cameras = Peek<uintptr_t>(manager + 0x28);
    uintptr_t gameplay = cameras ? Peek<uintptr_t>(cameras) : 0;
    return gameplay && Peek<uintptr_t>(gameplay + 0x78) == view;
}
void OnView(uintptr_t view) {
    if (!GameplayView(view)) return;
    g_viewTick.store(Ticks() | 1, std::memory_order_relaxed);
    if (g_menuBusy.test_and_set(std::memory_order_acquire)) return;   // (the npad hook hands the menu its pads: next frame)
    HsmlNxFrame();
    PendDrain();
    g_menuBusy.clear(std::memory_order_release);
}
HOOK_DEFINE_INLINE(ViewHook) {
    // exlaunch f9f4b0d's float entry (inline_asm.s) pushes q0-q31 BELOW x0-x29 and hands over sp: the general registers
    // are 0x200 above the pointer, not at it as struct InlineFloatCtx says. ctx->X[20] read q10's bits: no view was the
    // gameplay view and the frame stayed on the npad hook (2.1.0 as packed 2026-11-26 20:20 to 20:52)
    static void Callback(exl::hook::InlineFloatCtx* ctx) {
        OnView(reinterpret_cast<exl::hook::InlineCtx*>(reinterpret_cast<char*>(ctx) + 0x200)->X[20]);
    }
};
#endif

}  // namespace

extern "C" void exl_main(void* x0, void* x1) {
    exl::hook::Initialize();
#ifndef HSML_HOST_PROBE
    // who hosts the menu (this module, unless a module with a newer menu is installed): its two screen hooks go in here.
    // No file call and no allocation at this point
    HsmlNxInstall();
    if (g_nxmIsHost && !g_nxmHostOk) HsLog(HSML_NX_LOG_ERROR, "[hsml] the menu's screen hooks were refused (see above): no Mod Menu; the mods run from their settings files");
    HsLog(HSML_NX_LOG_INFO, "[hsml] HSML " HSML_RELEASE " (menu version %u): %s; log ring at %p (%d lines of %zu bytes)", static_cast<unsigned>(HSML_NX_MENU_VERSION),
          HsmlNxHosts() ? "hosts the Mod Menu" : g_nxmIsHost ? "no Mod Menu" : "the Mod Menu is hosted by another module",
          reinterpret_cast<void*>(&g_log), LOG_LINES, sizeof(LogSlot));
#else
    HsLog(HSML_NX_LOG_INFO, "[hsml] probe " HSML_RELEASE ": log ring at %p", reinterpret_cast<void*>(&g_log));
#endif
    if (!PadSiteOk()) return;
    PadHook::InstallAtOffset(OFF_PAD);
    HsLog(HSML_NX_LOG_INFO, "[hsml] npad loop hooked at main+%#lx", OFF_PAD);
#ifndef HSML_HOST_PROBE
    // the frame site (only where this module hosts: else its frame call does nothing)
    if (HsmlNxHosts() && ViewSiteOk()) {
        ViewHook::InstallAtOffset(OFF_VIEW);
        g_viewHooked = true;
        HsLog(HSML_NX_LOG_INFO, "[hsml] view update hooked at main+%#lx: the menu's frame comes from the gameplay camera's view", OFF_VIEW);
    }
#endif
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}

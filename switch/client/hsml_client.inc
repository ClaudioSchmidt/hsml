// hsml_client.inc: what a Switch mod builds in to put its settings page into HSML's Mod Menu (HSML 2.1; design:
// ../DESIGN.md, "Clients"; contract: ../hsml_nx.h). Included once into the mod's one translation unit (exlaunch), after
// lib.hpp and nn/fs.hpp, in place of modmenu_nx.inc. It carries no menu: no ui/menu.cpp, no painter, no screen hooks,
// no heap growth, no image or dot memory. The menu is the HSML module's (its own mod folder, HSML\exefs\subsdk3), or the
// one a released mod carries (Immersive Camera 0.10.2, Ragdoll Button 1.1.1: menu version 3), whichever carries the
// highest menu version. The mod's page draws with the mod's own Dear ImGui copy into that module's context, as on PC.
//   - exports hsml_nx_mod_v1 -> this module's HsmlNxMod with menuVersion 0: a client, never elected to host
//   - HsmlNxInstall (exl_main) finds the host from constant data, as the hosts' own election does (highest menu version,
//     lowest module address on a tie; nothing is imported, so a missing HSML can't stop the boot) and hands the mod
//     the same HsmlApi as on PC (hsml.h version 4)
//   - the host's HsmlNxHost is null until the host's exl_main ran (the HSML module, subsdk3, starts after the mods in
//     subsdk6 and 7): until then every menu call answers 0 (closed)
//   - no host: one log line, "no Mod Menu: HSML not installed", and every menu call answers 0; the mod runs from its
//     settings file
//
// The mod defines before the include (the same macros as for modmenu_nx.inc):
//   HSML_NX_LOG(fmt, ...)     its log, printf-like          HSML_NX_TAG      the log lines' prefix, "[oot_ragdoll]"
//   HSML_NX_NAME / _VERSION / _AUTHOR / _ABOUT              what the menu's list and info show for this mod
//   HSML_NX_META              optional: more info rows as mod.txt lines (url, license: "key = value", a line break each)
//   HSML_NX_LOG_FORWARD       optional: an expression, true while the mod's log setting is at its default (Immersive
//                             Camera: `g_tune.log == 0`); while false its HsmlNxLogf lines stay in the emulator log only
//   HSML_NX_SD, _SD_OK, _TEST_TOUCH                         accepted and not used (a client keeps no menu settings)
// HSML_NX_LOG must write to the emulator log only (exlaunch's Logging.Log): the client's own lines and LogLevel's go
// to the host's Log page by themselves. The mod's own log macro is HsmlNxLogf (declared in the mod's platform.hpp):
// each line into the emulator log as Logging.Log(fmt, ...) writes it, and onto the host's Log page (2.1, below)
// and calls:
//   exl_main        const HsmlApi* api = HsmlNxInstall();   then HsmlMenuRegister(api, ...) as on PC (sdk/hsml_menu.hpp)
//   optional        HsmlNxDot(wanted, px, rgba) once per view update: the host's centre dot while the menu is closed
//   HsmlNxPad, HsmlNxFrame: empty (a client never feeds or draws the menu); HsmlNxHosts: false
// HsmlMenuOpen / HsmlMenuIsOpen / HsmlMenuTakesPad (sdk/hsml_menu.hpp) then work as on PC; the host feeds the page's
// Input with the pads (HSML_IN_PAD), so a binding row still records buttons.
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <string_view>
#include "hsml_nx.h"
#include "nx_fs.hpp"

#ifndef HSML_NX_META
#define HSML_NX_META ""
#endif
#ifndef HSML_NX_LOG_FORWARD
#define HSML_NX_LOG_FORWARD true
#endif

namespace {

#define NXC_LOG(fmt, ...) HSML_NX_LOG(HSML_NX_TAG " menu: " fmt, ##__VA_ARGS__)

// this module among the others: menu version 0, a client (constant data: the hosts read it before any exl_main ran;
// `page` is set by HsmlMenuRegister in exl_main)
HsmlNxMod g_nxcSelf = {sizeof(HsmlNxMod), 0, HSML_NX_NAME, HSML_NX_VERSION, HSML_NX_AUTHOR, HSML_NX_ABOUT, nullptr, nullptr, HSML_NX_META};
const HsmlNxMod* g_nxcHostMod;   // the module that hosts the menu; null: none installed
HsmlApi g_nxcApi;

// The host: the module with the highest menu version above 0, the lowest address on a tie (as NxmElect in
// modmenu_nx.inc). A module is found by its exported struct inside its own address range; this one by the address of
// its own struct, never by name
void NxcElect() {
    g_nxcHostMod = nullptr;
    uintptr_t hostAt = 0;
    for (int i = 0; i < hsnx::MODULES; i++) {
        uintptr_t a = hsnx::SymIn(i, HSML_NX_SYMBOL);
        if (!a) continue;
        const auto& info = exl::util::GetModuleInfo(static_cast<exl::util::ModuleIndex>(i));
        const HsmlNxMod* m = *reinterpret_cast<HsmlNxMod* const*>(a);
        uintptr_t at = reinterpret_cast<uintptr_t>(m), s = info.m_Total.m_Start;
        if (at < s || at >= s + info.m_Total.m_Size || m->size < HSML_NX_MOD_MIN_SIZE || !m->name) continue;   // not a struct of this contract
        if (m == &g_nxcSelf || m->menuVersion == 0) continue;   // (this module, another client)
        if (!g_nxcHostMod || m->menuVersion > g_nxcHostMod->menuVersion || (m->menuVersion == g_nxcHostMod->menuVersion && s < hostAt)) {
            g_nxcHostMod = m; hostAt = s;
        }
    }
}

// the host's services: null while there is no host, until its exl_main ran, or when its struct is shorter than the
// first-built one
const HsmlNxHost* NxcHost() {
    const HsmlNxHost* h = g_nxcHostMod ? g_nxcHostMod->host : nullptr;
    if (!h || h->size < HSML_NX_HOST_MIN_SIZE) return nullptr;
    // (the HSML release, once the host is known and its struct has it: HsmlApi::release)
    if (!g_nxcApi.release[0] && h->size >= offsetof(HsmlNxHost, release) + sizeof(h->release) && h->release) g_nxcApi.release = h->release;
    return h;
}
// ... and its Log (a host built before 2.1 has none)
const HsmlNxHost* NxcHostWithLog() {
    const HsmlNxHost* h = NxcHost();
    return h && h->size >= offsetof(HsmlNxHost, Log) + sizeof(h->Log) && h->Log ? h : nullptr;
}

// ---- the mod's lines on the host's Log page (2.1) ----
// HsmlNxLogf (the mod's own log) and LogLevel hand their lines to NxcForward; the emulator log has them already. Any
// thread. Nothing here logs (no line from inside a forward) and nothing is held across the host's Log, which takes only
// its ring's lock. Volume guard: the mod's debug lines never come (HSML_NX_LOG_FORWARD false), and at most NXC_PER_S
// lines a second go onto the page; the rest are counted and one line says how many, once their second is over (a
// model's bone list at load, about 380 lines, would push the whole ring of 256 out). Until the host's Log is there
// (this mod's exl_main runs before the HSML module's) the lines wait in a small buffer, replayed at the first chance
// (a line, or the mod's next menu call); without a host that has a Log, the buffer is dropped
constexpr u32 NXC_EARLY = 16, NXC_SHUT = 0x40000000, NXC_PER_S = 8;
struct NxcEarly { std::atomic<u8> ready; u8 level; char text[198]; };
NxcEarly g_nxcEarly[NXC_EARLY];              // 3.2 KB
std::atomic<u32> g_nxcEarlyN;                // buffer slots taken; NXC_SHUT once replayed or dropped
std::atomic<u32> g_nxcSec, g_nxcInSec, g_nxcOver;   // the current second, its lines so far, the lines left out
std::atomic<bool> g_nxcElected;              // HsmlNxInstall chose the host
inline u32 NxcSecond() {
    u64 t, f; asm volatile("mrs %0, cntpct_el0" : "=r"(t)); asm volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return static_cast<u32>(t / (f ? f : 19200000));
}
// where the lines go now: 1 the host's Log (h), 0 not known yet (keep them), -1 nowhere (no host, or one without a Log)
int NxcLogTarget(const HsmlNxHost** h) {
    if (!g_nxcElected.load(std::memory_order_acquire)) return 0;
    if (!g_nxcHostMod) return -1;
    if (!g_nxcHostMod->host) return 0;   // (the host's exl_main has not run yet)
    *h = NxcHostWithLog();
    return *h ? 1 : -1;
}
// the buffered lines onto the page (h), or dropped (null); once. A slot still being written in that instant is left out
void NxcEarlyEnd(const HsmlNxHost* h) {
    u32 n = g_nxcEarlyN.exchange(NXC_SHUT);
    if (n >= NXC_SHUT || !h) return;
    for (u32 i = 0; i < n && i < NXC_EARLY; i++)
        if (g_nxcEarly[i].ready.load(std::memory_order_acquire)) h->Log(g_nxcSelf.name, g_nxcEarly[i].level, g_nxcEarly[i].text);
    if (n > NXC_EARLY) g_nxcOver.fetch_add(n - NXC_EARLY);
}
// a new second: the count starts again, and one line for the lines left out before
void NxcNewSecond(const HsmlNxHost* h) {
    u32 s = NxcSecond(), was = g_nxcSec.load(std::memory_order_relaxed);
    if (s == was || !g_nxcSec.compare_exchange_strong(was, s)) return;
    g_nxcInSec.store(0);
    if (u32 n = g_nxcOver.exchange(0)) {
        char b[160];
        snprintf(b, sizeof b, "%u lines of this mod left out of this page here (more than %u a second): they are in the emulator log", n, NXC_PER_S);
        h->Log(g_nxcSelf.name, HSML_NX_LOG_INFO, b);
    }
}
void NxcForward(int level, const char* text) {
    const HsmlNxHost* h = nullptr;
    int to = NxcLogTarget(&h);
    if (to == 0) {
        u32 i = g_nxcEarlyN.fetch_add(1);
        if (i >= NXC_EARLY) return;
        NxcEarly& e = g_nxcEarly[i];
        e.level = static_cast<u8>(level);
        size_t k = 0;
        for (; text[k] && k + 1 < sizeof e.text; k++) e.text[k] = text[k];
        e.text[k] = 0;
        e.ready.store(1, std::memory_order_release);
        return;
    }
    if (g_nxcEarlyN.load(std::memory_order_relaxed) < NXC_SHUT) NxcEarlyEnd(h);
    if (to < 0) return;
    NxcNewSecond(h);
    if (g_nxcInSec.fetch_add(1) >= NXC_PER_S) { g_nxcOver.fetch_add(1); return; }
    h->Log(g_nxcSelf.name, level, text);
}
// from the mod's menu calls (every frame): the buffer once the host is there, the left-out line once its second is over
inline void NxcLogPoll() {
    if (g_nxcEarlyN.load(std::memory_order_relaxed) >= NXC_SHUT && !g_nxcOver.load(std::memory_order_relaxed)) return;
    const HsmlNxHost* h = nullptr;
    int to = NxcLogTarget(&h);
    if (to == 0) return;
    if (g_nxcEarlyN.load(std::memory_order_relaxed) < NXC_SHUT) NxcEarlyEnd(h);
    if (to > 0) NxcNewSecond(h);
}

// ---- the HsmlApi the mod gets (hsml.h version 4: the menu's fields and the log; no loader here, the rest 0) ----
// A line in the mod's own log as before, and in the host's log (its Log page) when the host has one
void NxcApiLogLevel(const char*, int level, const char* text) {
    if (!text) text = "";
    HSML_NX_LOG("%s %s%s", HSML_NX_TAG, level >= HSML_LOG_ERROR ? "error: " : level == HSML_LOG_WARNING ? "warning: " : "", text);
    NxcForward(level, text);
}
void NxcApiLog(const char* mod, const char* text) { NxcApiLogLevel(mod, HSML_LOG_INFO, text); }
// the page: the host reads it from this module's struct (the HSML module at its first pad read). 0 without a host
int NxcApiRegister(const char*, const HsmlMenuPage* page) { g_nxcSelf.page = page; return page && g_nxcHostMod ? 1 : 0; }
// the mod's own shortcut: the menu at this mod's page (the host knows it by the struct's name)
void NxcApiOpenPage(const char*) { if (const HsmlNxHost* h = NxcHost()) h->OpenPage(g_nxcSelf.name); }
int NxcApiIsOpen() { NxcLogPoll(); const HsmlNxHost* h = NxcHost(); return h ? h->IsOpen() : 0; }
int NxcApiTakesPad() { NxcLogPoll(); const HsmlNxHost* h = NxcHost(); return h ? h->TakesPad() : 0; }

}  // namespace

extern "C" { __attribute__((visibility("default"), used)) HsmlNxMod* hsml_nx_mod_v1 = &g_nxcSelf; }

// ---- for the mod ----
// exl_main, before HsmlMenuRegister: the host, and the api for HsmlMenuRegister. No file call and no allocation here
const HsmlApi* HsmlNxInstall() {
    g_nxcApi = {};
    g_nxcApi.version = HSML_VERSION; g_nxcApi.size = sizeof(HsmlApi);
    g_nxcApi.port = "switch"; g_nxcApi.release = "";   // (release: the host's, once it is known)
    g_nxcApi.Log = NxcApiLog; g_nxcApi.LogLevel = NxcApiLogLevel;
    g_nxcApi.MenuRegister = NxcApiRegister; g_nxcApi.MenuOpenPage = NxcApiOpenPage;
    g_nxcApi.MenuIsOpen = NxcApiIsOpen; g_nxcApi.MenuTakesPad = NxcApiTakesPad;
    NxcElect();
    g_nxcElected.store(true, std::memory_order_release);
    if (g_nxcHostMod)
        NXC_LOG("this module's page goes into the Mod Menu of %s %s (menu version %u; this module carries no menu)", g_nxcHostMod->name,
                g_nxcHostMod->version ? g_nxcHostMod->version : "", g_nxcHostMod->menuVersion);
    else   // (once: a client has no per-frame call that could repeat it)
        HSML_NX_LOG("%s no Mod Menu: HSML not installed (no module with the Mod Menu found; install HSML and enable it in the emulator's Add-Ons). This mod runs from its settings file", HSML_NX_TAG);
    return &g_nxcApi;
}
// the pads and the frame: the host reads its own pads and makes its own frames
void HsmlNxPad(u64, float, float) {}
void HsmlNxFrame() {}
// The centre dot while the menu is closed (a crosshair), drawn by the host. Once per view update, wanted or not: the
// dot goes a quarter second after the calls stop. px = diameter on a 1080-row screen, rgba = 4 floats 0..1
void HsmlNxDot(bool wanted, float px, const float* rgba) {
    if (const HsmlNxHost* h = NxcHost()) h->Dot(wanted ? 1 : 0, px, rgba);
}
bool HsmlNxHosts() { return false; }
// The mod's own log, printf-like: the line into the emulator log as Logging.Log(fmt, ...) writes it (the same buffer
// size, cut the same way), then, while HSML_NX_LOG_FORWARD holds, onto the host's Log page without the HSML_NX_TAG
// prefix (the page has a Mod column), level info
void HsmlNxLogf(const char* fmt, ...) {
    char b[exl::setting::LogBufferSize];
    va_list a;
    va_start(a, fmt); int n = vsnprintf(b, sizeof b, fmt, a); va_end(a);
    size_t len = n < 0 ? 0 : std::min(static_cast<size_t>(n), sizeof b - 1);
    b[len] = 0;
    Logging.Log(std::string_view{b, len});
    if (!(HSML_NX_LOG_FORWARD)) return;
    const char* t = b;
    if (!__builtin_strncmp(t, HSML_NX_TAG, sizeof HSML_NX_TAG - 1)) { t += sizeof HSML_NX_TAG - 1; if (*t == ' ') t++; }
    NxcForward(HSML_NX_LOG_INFO, t);
}
// the hosting module's name, for a mod's own log line; "none" without a host
const char* HsmlNxHostName() { return g_nxcHostMod ? g_nxcHostMod->name : "none"; }

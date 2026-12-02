// modmenu_nx.inc: the Mod Menu on Switch / emulator, built into every mod that has a settings page (design: DESIGN.md,
// contract: hsml_nx.h). Included once into the mod's one translation unit (exlaunch), after lib.hpp and nn/fs.hpp.
// (2.1: only the HSML module, host/main.cpp, builds it in; the released mods carry their copy at menu version 3, and
// new mod builds take client/hsml_client.inc instead, which carries no menu.)
// The module that hosts (hsml_nx.h: highest menu version, lowest address on a tie) shows ui/menu.cpp's window:
//   game thread (the host mod's per-frame call, HsmlNxFrame): one ImGui frame with the pads and the touch screen as
//     input, painted on the CPU (ui/ui_paint.cpp) into an image in the screen image's format
//   drawing threads (the game's "UI 2D" / "UI_2D_Overlay" layers binding the screen image): that image is copied onto
//     the screen image (nvnCommandBufferCopyTextureToTexture), so it lands on top of the HUD
// The screen path (graphics table hook, layer hook, the copy, the image formats) is Fast Travel's, by HanSoloBlaster
// and afiaka87 (MIT, https://github.com/afiaka87/oots2-release, fast-travel/src/program/overlay.cpp), for the same main
// build (E0F3CCFA); hooked the same way, so both can run (the last hook installed calls the one before).
// Opaque: the copy takes no alpha. The menu is a panel on the left; a mod's centre dot is copied as rows of its circle.
// Memory: at the menu's first opening the process's heap is made 26 MB longer (svcSetHeapSize) and the new end is
// the menu's: its pixels (24 MB) and ImGui's memory (2 MB, a small allocator of its own). Nothing comes from the
// game's own malloc: its heap had 24 to 28 MB free in play, and the 24 MB taken from it (first build) left the game's
// next allocation with nothing: null pointers in game code seconds later. Only the dot's 64 KB are in the module
// (bss): the bss of all mod modules together has a ceiling near 37 MB, and every mod carries this file.
// This file came from Immersive First Person's src/overlay_nx.inc (1.12.117 .. 1.12.120).
//
// The mod defines before the include:
//   HSML_NX_LOG(fmt, ...)     its log, printf-like          HSML_NX_TAG      the log lines' prefix, "[oot_first_person]"
//   HSML_NX_SD                its SD card mount, "fpsd"     HSML_NX_SD_OK    an expression: that mount is there
//   HSML_NX_NAME / _VERSION / _AUTHOR / _ABOUT              what the menu's list and info show for this mod
//   HSML_NX_META              optional: more info rows as mod.txt lines (url, license: "key = value", a line break each)
//   HSML_NX_TEST_TOUCH(x, y)  optional: an expression that puts a test finger's place (1280 x 720) into x, y and is true
// Only the HSML module (host/main.cpp) sets these (2.1); a mod leaves them out and gets today's menu:
//   HSML_NX_RELEASE           the HSML release ("2.1.0"): About shows it, HsmlNxHost::release carries it
//   HSML_NX_BRAND / _SHORT    the menu's name, its own entry ("HSML Mod Menu" / "HSML"; default "Mod Menu" / "Menu")
//   HSML_NX_NO_ENTRY          this module is the menu itself: no entry of its own in the mod list (its HSML Settings is it)
//   HSML_NX_LOG_LINE(mod, level, text)   where HsmlNxHost::Log puts a line (default: the module's HSML_NX_LOG)
//   HSML_NX_LOG_READ          the Log page's lines (hsui::Host::LogRead; default none: the page says there is no log)
// and calls:
//   exl_main        const HsmlApi* api = HsmlNxInstall();   then HsmlMenuRegister(api, ...) as on PC (sdk/hsml_menu.hpp)
//   its pad hook    HsmlNxPad(buttons, lx, ly) with the buttons held on all pads (npad bits), on every read, open or not
//   once per frame  HsmlNxFrame()   (one thread; at most 70 ImGui frames per second are made)
//   optional        HsmlNxDot(wanted, px, rgba) once per view update: the centre dot while the menu is closed
// HsmlMenuOpen / HsmlMenuIsOpen / HsmlMenuTakesPad (sdk/hsml_menu.hpp) then work as on PC. In a module that is not the
// host HsmlNxPad and HsmlNxFrame do nothing, and the rest goes to the host module.
#include <atomic>
#include <cfloat>
#include <cstddef>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "imgui.h"
#include "imgui_internal.h"   // (the menu window's title bar height)
#include "hsml_nx.h"
#include "nx_fs.hpp"
#include "menu.hpp"
#include "ui_paint.hpp"

#ifndef HSML_NX_META
#define HSML_NX_META ""
#endif
#ifndef HSML_NX_BRAND
#define HSML_NX_BRAND "Mod Menu"
#define HSML_NX_BRAND_SHORT "Menu"
#endif

namespace {

#define NXM_LOG(fmt, ...) HSML_NX_LOG(HSML_NX_TAG " menu: " fmt, ##__VA_ARGS__)
#define NXM_STR2(x) #x
#define NXM_STR(x) NXM_STR2(x)
#ifdef HSML_NX_RELEASE   // what About shows: the HSML release, or (a mod's own copy) the menu version
#define NXM_RELEASE_TEXT HSML_NX_RELEASE
#define NXM_RELEASE HSML_NX_RELEASE
#else
#define NXM_RELEASE_TEXT NXM_STR(HSML_NX_MENU_VERSION)
#define NXM_RELEASE nullptr
#endif
inline u64 NxmTicks() { u64 t; asm volatile("mrs %0, cntpct_el0" : "=r"(t)); return t; }
inline u64 NxmFreq() { u64 f; asm volatile("mrs %0, cntfrq_el0" : "=r"(f)); return f ? f : 19200000; }
inline uintptr_t NxmMain() { return exl::util::modules::GetTargetStart(); }

// ---- this module among the others (hsml_nx.h) ----
HsmlNxMod g_nxmSelf = {sizeof(HsmlNxMod), HSML_NX_MENU_VERSION, HSML_NX_NAME, HSML_NX_VERSION, HSML_NX_AUTHOR, HSML_NX_ABOUT, nullptr, nullptr, HSML_NX_META};
struct NxmSeen { HsmlNxMod* mod; uintptr_t start; };
NxmSeen g_nxmMods[12];           // every module that exports the symbol, lowest address first
int g_nxmModN;
HsmlNxMod* g_nxmHostMod;         // the module that hosts (this one's own struct when it hosts)
bool g_nxmIsHost, g_nxmHostOk;   // this module hosts / and its screen hooks are in

void NxmElect() {
    g_nxmModN = 0;
    for (int i = 0; i < hsnx::MODULES; i++) {
        uintptr_t a = hsnx::SymIn(i, HSML_NX_SYMBOL);
        if (!a || g_nxmModN >= 12) continue;
        const auto& info = exl::util::GetModuleInfo(static_cast<exl::util::ModuleIndex>(i));
        HsmlNxMod* m = *reinterpret_cast<HsmlNxMod**>(a);
        uintptr_t at = reinterpret_cast<uintptr_t>(m), s = info.m_Total.m_Start;
        if (at < s || at >= s + info.m_Total.m_Size || m->size < HSML_NX_MOD_MIN_SIZE || !m->name) continue;   // not a struct of this contract
        int k = g_nxmModN++;
        while (k > 0 && g_nxmMods[k - 1].start > s) { g_nxmMods[k] = g_nxmMods[k - 1]; k--; }
        g_nxmMods[k] = {m, s};
    }
    g_nxmHostMod = nullptr;
    for (int i = 0; i < g_nxmModN; i++)   // (lowest address first: a tie keeps the earlier one)
        if (!g_nxmHostMod || g_nxmMods[i].mod->menuVersion > g_nxmHostMod->menuVersion) g_nxmHostMod = g_nxmMods[i].mod;
    if (!g_nxmHostMod) g_nxmHostMod = &g_nxmSelf;   // (the own export not found: alone then)
    g_nxmIsHost = g_nxmHostMod == &g_nxmSelf;
    for (int i = 0; i < g_nxmModN; i++) {
        const HsmlNxMod* m = g_nxmMods[i].mod;
        NXM_LOG("module at %p carries the Mod Menu: %s %s, menu version %u%s%s", reinterpret_cast<void*>(g_nxmMods[i].start), m->name, m->version ? m->version : "",
                m->menuVersion, m == &g_nxmSelf ? " (this module)" : "", m == g_nxmHostMod ? ", hosts the menu" : "");
    }
}

// ---- game sites (module offsets of main; first four instruction words) ----
struct NxSite { const char* what; uintptr_t off; u32 words[4]; };
// fills the game's graphics function table: (device, lookup)
constexpr NxSite NX_GFX_LOAD = {"graphics table load", 0x129E290, {0xD503237F, 0xA9BE7BFD, 0xA9014FF4, 0x910003FD}};
// draws one screen layer: (display, layer, sort key); the layer's name at +0xE0
constexpr NxSite NX_DRAW_LAYER = {"layer draw", 0x4CD60, {0xD503237F, 0xA9BA7BFD, 0xA9016FFC, 0xA90267FA}};
constexpr uintptr_t NX_LAYER_NAME = 0xE0;
// the words as the game has them, or another mod's branch on the first one (a patch file's hook: ours chains to it)
bool NxSiteOk(const NxSite& s) {
    const u32* w = reinterpret_cast<const u32*>(NxmMain() + s.off);
    bool same = w[0] == s.words[0] && w[1] == s.words[1] && w[2] == s.words[2] && w[3] == s.words[3];
    bool hooked = !same && (w[0] & 0xFC000000u) == 0x14000000u && w[1] == s.words[1] && w[2] == s.words[2] && w[3] == s.words[3];
    if (hooked) NXM_LOG("%s already hooked by another mod (branch %08x): chained", s.what, w[0]);
    if (!same && !hooked) NXM_LOG("%s differs (%08x %08x %08x %08x): no menu in this game build", s.what, w[0], w[1], w[2], w[3]);
    return same || hooked;
}

// ---- NVN values (as the Switch 1 headers; Fast Travel and Mirror Mode use the same) ----
constexpr int NVN_COPY_2D = 0x2;
constexpr int NVN_BARRIER = 0x2 | 0x10;   // order fragments | invalidate texture
constexpr int NVN_POOL_CPU_UNCACHED = 0x2, NVN_POOL_CPU_CACHED = 0x4, NVN_POOL_GPU_CACHED = 0x20;
constexpr int NVN_TARGET_2D = 0x1, NVN_TEX_LINEAR = 0x10, NVN_INFO_LINEAR_STRIDE_ALIGN = 0x38;
constexpr int NVN_RGBA8 = 0x25, NVN_RGBA8_SRGB = 0x38, NVN_R11G11B10F = 0x3F;
struct NxRegion { int x, y, z, w, h, d; };
struct alignas(16) NxOpaque { unsigned char bytes[1024]; };   // NVN objects are opaque; generous room

using NxFn = void (*)();
using NxLookup = NxFn (*)(const void* device, const char* name);
using NxFwd8 = void (*)(u64, u64, u64, u64, u64, u64, u64, u64);
struct NxApi {
    int (*texW)(const void*); int (*texH)(const void*); int (*texFormat)(const void*); int (*texTarget)(const void*); int (*texSamples)(const void*);
    void (*copy)(void* cmd, const void* src, const void* srcView, const NxRegion* sr, const void* dst, const void* dstView, const NxRegion* dr, int flags);
    void (*barrier)(void* cmd, int bits);
    void (*poolDefaults)(void*); void (*poolDevice)(void*, const void*); void (*poolStorage)(void*, void*, size_t); void (*poolFlags)(void*, int);
    u8 (*poolInit)(void*, const void*);
    void (*tbDefaults)(void*); void (*tbDevice)(void*, const void*); void (*tbTarget)(void*, int); void (*tbSize)(void*, int, int);
    void (*tbFormat)(void*, int); void (*tbFlags)(void*, int); void (*tbStride)(void*, ptrdiff_t);
    size_t (*tbStorageSize)(const void*); size_t (*tbStorageAlign)(const void*); void (*tbStorage)(void*, const void*, ptrdiff_t);
    u8 (*texInit)(void*, const void*); void (*texFinalize)(void*);
    void* (*poolMap)(const void*); void (*poolFlush)(const void*, ptrdiff_t, size_t); void (*devInt)(const void*, int, int*);   // optional
};
NxLookup g_nxLookup;
const void* g_nxDevice;
std::atomic<NxFwd8> g_nxSetTargets{nullptr};
NxApi g_nxApi{};
std::atomic<bool> g_nxApiOk{false};
bool g_nxApiBad;

template<typename T> bool NxResolve(T& out, const char* name, bool need = true) {
    out = reinterpret_cast<T>(g_nxLookup(g_nxDevice, name));
    if (!out) NXM_LOG("graphics function %s not found%s", name, need ? ": no menu" : "");
    return out || !need;
}
void NxResolveApi() {
    if (g_nxApiOk || g_nxApiBad || !g_nxLookup || !g_nxDevice) return;
    NxApi& a = g_nxApi;
    bool ok = NxResolve(a.texW, "nvnTextureGetWidth") && NxResolve(a.texH, "nvnTextureGetHeight") && NxResolve(a.texFormat, "nvnTextureGetFormat") &&
        NxResolve(a.texTarget, "nvnTextureGetTarget") && NxResolve(a.texSamples, "nvnTextureGetSamples") &&
        NxResolve(a.copy, "nvnCommandBufferCopyTextureToTexture") && NxResolve(a.barrier, "nvnCommandBufferBarrier") &&
        NxResolve(a.poolDefaults, "nvnMemoryPoolBuilderSetDefaults") && NxResolve(a.poolDevice, "nvnMemoryPoolBuilderSetDevice") &&
        NxResolve(a.poolStorage, "nvnMemoryPoolBuilderSetStorage") && NxResolve(a.poolFlags, "nvnMemoryPoolBuilderSetFlags") &&
        NxResolve(a.poolInit, "nvnMemoryPoolInitialize") && NxResolve(a.tbDefaults, "nvnTextureBuilderSetDefaults") &&
        NxResolve(a.tbDevice, "nvnTextureBuilderSetDevice") && NxResolve(a.tbTarget, "nvnTextureBuilderSetTarget") &&
        NxResolve(a.tbSize, "nvnTextureBuilderSetSize2D") && NxResolve(a.tbFormat, "nvnTextureBuilderSetFormat") &&
        NxResolve(a.tbFlags, "nvnTextureBuilderSetFlags") && NxResolve(a.tbStride, "nvnTextureBuilderSetStride") &&
        NxResolve(a.tbStorageSize, "nvnTextureBuilderGetStorageSize") && NxResolve(a.tbStorageAlign, "nvnTextureBuilderGetStorageAlignment") &&
        NxResolve(a.tbStorage, "nvnTextureBuilderSetStorage") && NxResolve(a.texInit, "nvnTextureInitialize") &&
        NxResolve(a.texFinalize, "nvnTextureFinalize") && NxResolve(a.poolMap, "nvnMemoryPoolMap", false) &&
        NxResolve(a.poolFlush, "nvnMemoryPoolFlushMappedRange", false) && NxResolve(a.devInt, "nvnDeviceGetInteger", false);
    if (!ok) { g_nxApiBad = true; return; }
    g_nxApiOk = true;
    NXM_LOG("graphics functions resolved (device %p)", g_nxDevice);
}

struct NxSpin {
    std::atomic_flag f = ATOMIC_FLAG_INIT;
    void lock() { while (f.test_and_set(std::memory_order_acquire)) asm volatile("yield"); }
    void unlock() { f.clear(std::memory_order_release); }
};
struct NxLock { NxSpin& s; explicit NxLock(NxSpin& sp) : s(sp) { s.lock(); } ~NxLock() { s.unlock(); } };
inline uintptr_t NxThread() { uintptr_t t; asm volatile("mrs %0, tpidrro_el0" : "=r"(t)); return t; }

// ---- which layer each drawing thread is in ----
enum : u8 { NXL_OTHER, NXL_HUD };
struct { const void* layer; u8 kind; } g_nxLayers[32];
std::atomic<int> g_nxLayerN{0};
NxSpin g_nxLayerLock;
bool NxSame(const char* a, const char* b) { return __builtin_strcmp(a, b) == 0; }
u8 NxLayerKind(const void* layer) {
    int n = g_nxLayerN.load(std::memory_order_acquire);
    for (int i = 0; i < n; i++) if (g_nxLayers[i].layer == layer) return g_nxLayers[i].kind;
    NxLock k(g_nxLayerLock);
    int now = g_nxLayerN.load(std::memory_order_relaxed);
    for (int i = n; i < now; i++) if (g_nxLayers[i].layer == layer) return g_nxLayers[i].kind;
    const char* name = *reinterpret_cast<const char* const*>(reinterpret_cast<uintptr_t>(layer) + NX_LAYER_NAME);
    u8 kind = name && (NxSame(name, "UI 2D") || NxSame(name, "UI_2D_Overlay")) ? NXL_HUD : NXL_OTHER;
    if (now < 32) {
        g_nxLayers[now].layer = layer; g_nxLayers[now].kind = kind;
        g_nxLayerN.store(now + 1, std::memory_order_release);
        if (kind == NXL_HUD) NXM_LOG("layer '%s' drawn: the menu is copied at its screen-image binds", name);
    }
    return kind;
}
struct NxSlot { std::atomic<uintptr_t> key{0}; u8 kind = NXL_OTHER; };
NxSlot g_nxSlots[32];
NxSlot* NxFindSlot(uintptr_t key) { for (auto& s : g_nxSlots) if (s.key.load(std::memory_order_acquire) == key) return &s; return nullptr; }
NxSlot* NxClaimSlot(uintptr_t key) {
    for (auto& s : g_nxSlots) { uintptr_t e = 0; if (s.key.compare_exchange_strong(e, key, std::memory_order_acq_rel)) return &s; }
    return nullptr;
}

// ---- the images ----
// The menu's images are as large as the panel can get: 60 % of the screen's width, 92 % of its height, at most
// 1536 x 1328 pixels (a 1440-row screen's share). The panel itself is the part of them the menu uses, by Menu size.
// Two images of NX_SLOT bytes (the one the copies read and the one being painted) in one memory pool, and the
// painter's RGBA8 work picture behind it: NX_RT_BYTES at the process heap's new end, taken at the menu's first
// opening (NxmMemory), with ImGui's NXM_ARENA behind them. The 64 x 64 dot image has a pool of its own in the module,
// so a dot needs none of that.
constexpr int NX_MAX_W = 1536, NX_MAX_H = 1328, NX_IMGS = 2, NX_DOT = 64;
constexpr float NX_PAGE_W = 768.f, NX_LIST_W = 222.f, NX_PANEL_H = 534.f;   // the panel per 100 % of menu scale: page, mod list, height
constexpr size_t NX_SLOT = 125u << 16;                      // 8,192,000: 1328 rows at a row stride of up to 6168 bytes
constexpr size_t NX_POOL = NX_IMGS * NX_SLOT, NX_DOT_POOL = 65536;
constexpr size_t NX_RT_BYTES = (NX_POOL + sizeof(uint32_t) * NX_MAX_W * NX_MAX_H + 0x1FFFFF) & ~static_cast<size_t>(0x1FFFFF);
unsigned char* g_nxMem;          // the block: the pool's storage ...
// ... and the painter's picture, converted into an image. Each row's hash is kept (g_nxRowHash), so a paint is compared
// with the one before row by row. A row is converted only if it changed since the image it goes to was last written
// (g_nxRowPaint, g_nxImgPaint): moving the cursor or a slider changes a few rows, the conversion of the rest is saved
uint32_t* g_nxWork;
bool g_nxMemBad;
alignas(65536) unsigned char g_nxDotMem[NX_DOT_POOL];
u64 g_nxRowHash[NX_MAX_H];
u32 g_nxRowPaint[NX_MAX_H], g_nxImgPaint[NX_IMGS], g_nxPaintNo, g_nxRowLay = ~0u;
// a row of n pixels (n a multiple of 4) as a 64-bit hash, two lanes
u64 NxRowHash(const uint32_t* row, int n) {
    u64 a = 0x9E3779B97F4A7C15ull, b = 0xC2B2AE3D27D4EB4Full;
    for (int i = 0; i < n; i += 4) {
        u64 p, q; __builtin_memcpy(&p, row + i, 8); __builtin_memcpy(&q, row + i + 2, 8);
        a = (a ^ p) * 0x9E3779B97F4A7C15ull; a ^= a >> 29;
        b = (b ^ q) * 0xC2B2AE3D27D4EB4Full; b ^= b >> 31;
    }
    return a ^ (b * 0x165667B19E3779F9ull);
}
NxOpaque g_nxPoolObj, g_nxImg[NX_IMGS], g_nxDotPoolObj, g_nxDotImg;
NxSpin g_nxImgLock;                                        // the fields below
bool g_nxPoolOk, g_nxPoolCached, g_nxImgOk, g_nxImgBad;
bool g_nxDotPoolOk, g_nxDotPoolCached, g_nxDotOk, g_nxDotBad;
unsigned char *g_nxPixels, *g_nxDotPixels;                 // the pools' memory as the CPU sees it
int g_nxScrW, g_nxScrH, g_nxScrFmt = -1;                   // the screen image: the largest widescreen UI target seen
int g_nxFmt = -1, g_nxMaxW, g_nxMaxH, g_nxImgRows, g_nxStride;   // the menu's images: format, size asked for, rows they have, row stride
int g_nxDotFmt = -1, g_nxDotStride;
size_t g_nxImgBytes;
u32 g_nxGen, g_nxDotSetup;                                 // count image set-ups (a new screen size / format)
int g_nxFront, g_nxW, g_nxH;                               // the image the copies read, and the panel painted into it
u32 g_nxPaintedGen = ~0u, g_nxDotGen = ~0u;                // set-up the front image / the dot was painted for
int g_nxDotR;                                              // dot radius in the dot image (0: none)
int g_nxSkipLogs;
u64 g_nxCopies;
u32 g_nxLut[3][256];                                       // display byte -> R11G11B10F field, per channel
bool g_nxLutOk;

std::atomic<bool> g_nxOpen{false}, g_nxDotWanted{false};
// Where the panel sits: its top left as a share of the screen's width and height, once it was moved by its title bar or
// sized by an edge (-1 until then: at the left, centred in height). Not saved (as the PC's window). Set on the host
// mod's thread, read by the copies
std::atomic<float> g_nxPosX{-1.f}, g_nxPosY{-1.f};
// the panel (pw x ph) on a scrW x scrH screen: where it was put, always whole on the screen
void NxPlace(int scrW, int scrH, int pw, int ph, int* x, int* y) {
    float fx = g_nxPosX.load(std::memory_order_relaxed), fy = g_nxPosY.load(std::memory_order_relaxed);
    int px = fx >= 0.f ? static_cast<int>(fx * static_cast<float>(scrW) + 0.5f) : scrW * 3 / 100;
    int py = fy >= 0.f ? static_cast<int>(fy * static_cast<float>(scrH) + 0.5f) : (scrH - ph) / 2;
    if (px > scrW - pw) px = scrW - pw;
    if (py > scrH - ph) py = scrH - ph;
    *x = px < 0 ? 0 : px; *y = py < 0 ? 0 : py;
}
std::atomic<u64> g_nxBeat{0};                              // tick of the last HsmlNxDot call

// unsigned small float (5-bit exponent, mantissaBits of mantissa) of a value in 0..1
u32 NxSmallFloat(float v, int mantissaBits) {
    if (!(v > 0.f)) return 0;
    u32 bits; __builtin_memcpy(&bits, &v, 4);
    int e = static_cast<int>((bits >> 23) & 0xFF) - 127 + 15;
    if (e <= 0) return 0;
    if (e >= 31) return (30u << mantissaBits) | ((1u << mantissaBits) - 1);
    return (static_cast<u32>(e) << mantissaBits) | ((bits & 0x7FFFFF) >> (23 - mantissaBits));
}
// the floating-point screen format holds linear light: display values are gamma-decoded first (about v^2.2) and look
// the same after the game's output pass. The RGBA8 formats take the display bytes as they are
void NxBuildLut() {
    if (g_nxLutOk) return;
    for (int i = 0; i < 256; i++) {
        float v = static_cast<float>(i) / 255.f, root = v;
        for (int k = 0; k < 3; k++) root = __builtin_sqrtf(root);   // v^(1/8)
        float lin = v * v * root * root * (0.6f + 0.4f * root);
        g_nxLut[0][i] = NxSmallFloat(lin, 6); g_nxLut[1][i] = NxSmallFloat(lin, 6) << 11; g_nxLut[2][i] = NxSmallFloat(lin, 5) << 22;
    }
    g_nxLutOk = true;
}
// rows of RGBA8 (R low) from src (stride sw pixels) into an image's memory in format fmt
void NxConvert(int fmt, const uint32_t* src, int sw, unsigned char* dst, int stride, int w, int h) {
    for (int y = 0; y < h; y++) {
        const uint32_t* s = src + static_cast<size_t>(y) * sw;
        uint32_t* d = reinterpret_cast<uint32_t*>(dst + static_cast<size_t>(y) * stride);
        if (fmt == NVN_R11G11B10F) for (int x = 0; x < w; x++) { uint32_t p = s[x]; d[x] = g_nxLut[0][p & 0xFF] | g_nxLut[1][(p >> 8) & 0xFF] | g_nxLut[2][(p >> 16) & 0xFF]; }
        else __builtin_memcpy(d, s, static_cast<size_t>(w) * 4);
    }
}
bool NxImgFail(const char* what, long long v) {
    g_nxImgBad = true;
    NXM_LOG("image set-up failed at %s (%lld): the menu is not drawn (the mods' settings files still work)", what, v);
    return false;
}
bool NxDotFail(const char* what, long long v) {
    g_nxDotBad = true;
    NXM_LOG("dot image set-up failed at %s (%lld): no centre dot", what, v);
    return false;
}
// a memory pool over `mem`; *pixels = its memory as the CPU sees it
bool NxMakePool(NxOpaque* obj, unsigned char* mem, size_t bytes, bool* cached, unsigned char** pixels, const char* what) {
    const NxApi& a = g_nxApi;
    const int flagSets[2] = {NVN_POOL_CPU_UNCACHED | NVN_POOL_GPU_CACHED, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED};
    for (int flags : flagSets) {
        NxOpaque b{};
        a.poolDefaults(&b); a.poolDevice(&b, g_nxDevice); a.poolStorage(&b, mem, bytes); a.poolFlags(&b, flags);
        if (!a.poolInit(obj, &b)) { NXM_LOG("%s memory pool with flags %#x refused", what, flags); continue; }
        *cached = (flags & NVN_POOL_CPU_CACHED) != 0;
        void* m = a.poolMap ? a.poolMap(obj) : nullptr;
        *pixels = m ? static_cast<unsigned char*>(m) : mem;
        NXM_LOG("%s memory pool ready (flags %#x, %zu bytes, CPU view %p, storage %p)", what, flags, bytes, *pixels, mem);
        return true;
    }
    return false;
}
int NxImgFormat(int screenFmt) { return screenFmt == NVN_R11G11B10F || screenFmt == NVN_RGBA8 || screenFmt == NVN_RGBA8_SRGB ? screenFmt : NVN_RGBA8; }
int NxStrideAlign() {
    int align = 0;
    if (g_nxApi.devInt) g_nxApi.devInt(g_nxDevice, NVN_INFO_LINEAR_STRIDE_ALIGN, &align);
    if (align < 16 || align > 4096 || (align & (align - 1))) align = 256;
    return align;
}
// (re)builds the menu's images for a screen of w x h in screenFmt; g_nxImgLock held. Linear images in the screen
// image's format when the painter can write it, else RGBA8 (the copy converts). False until the menu's memory is there
bool NxImages(int screenFmt, int w, int h) {
    int fmt = NxImgFormat(screenFmt);
    int pw = (w * 60 / 100) & ~3, ph = (h * 92 / 100) & ~1;
    if (pw > NX_MAX_W) pw = NX_MAX_W;
    if (ph > NX_MAX_H) ph = NX_MAX_H;
    if (g_nxImgOk && fmt == g_nxFmt && pw == g_nxMaxW && ph == g_nxMaxH) return true;
    if (g_nxImgBad || !g_nxMem) return false;
    if (!g_nxPoolOk) {
        if (!NxMakePool(&g_nxPoolObj, g_nxMem, NX_POOL, &g_nxPoolCached, &g_nxPixels, "menu")) return NxImgFail("memory pool", static_cast<long long>(NX_POOL));
        g_nxPoolOk = true;
    }
    const NxApi& a = g_nxApi;
    if (g_nxImgOk) { for (auto& im : g_nxImg) a.texFinalize(&im); g_nxImgOk = false; }
    int align = NxStrideAlign();
    int stride = (pw * 4 + align - 1) & ~(align - 1);
    int fit = static_cast<int>(NX_SLOT / static_cast<size_t>(stride)) & ~1;   // a wide row alignment: fewer rows fit an image
    int rows = ph < fit ? ph : fit;
    NxOpaque b{};
    a.tbDefaults(&b); a.tbDevice(&b, g_nxDevice); a.tbTarget(&b, NVN_TARGET_2D); a.tbFormat(&b, fmt);
    a.tbSize(&b, pw, rows); a.tbFlags(&b, NVN_TEX_LINEAR); a.tbStride(&b, stride);
    size_t bytes = a.tbStorageSize(&b), sAlign = a.tbStorageAlign(&b);
    if (!bytes || bytes > NX_SLOT || static_cast<size_t>(stride) * rows > NX_SLOT || NX_SLOT % (sAlign ? sAlign : 1)) return NxImgFail("image size", static_cast<long long>(bytes));
    for (int i = 0; i < NX_IMGS; i++) {
        a.tbStorage(&b, &g_nxPoolObj, static_cast<ptrdiff_t>(i * NX_SLOT));
        if (!a.texInit(&g_nxImg[i], &b)) { for (int k = 0; k < i; k++) a.texFinalize(&g_nxImg[k]); return NxImgFail("image", fmt); }
    }
    // (ph, not rows, is remembered: the check at the top compares what the screen asks for)
    g_nxImgOk = true; g_nxFmt = fmt; g_nxMaxW = pw; g_nxMaxH = ph; g_nxStride = stride; g_nxImgBytes = bytes;
    g_nxImgRows = rows;
    g_nxFront = 0; g_nxW = g_nxH = 0; g_nxGen++;
    if (fmt == NVN_R11G11B10F) NxBuildLut();
    NXM_LOG("images ready: %dx%d (the panel's largest size) for a %dx%d screen, format %d (screen %d), row stride %d (alignment %d), %zu bytes each",
            pw, rows, w, h, fmt, screenFmt, stride, align, bytes);
    return true;
}
// the dot's image in the screen's format; g_nxImgLock held
bool NxDotImage(int screenFmt) {
    int fmt = NxImgFormat(screenFmt);
    if (g_nxDotOk && fmt == g_nxDotFmt) return true;
    if (g_nxDotBad) return false;
    if (!g_nxDotPoolOk) {
        if (!NxMakePool(&g_nxDotPoolObj, g_nxDotMem, NX_DOT_POOL, &g_nxDotPoolCached, &g_nxDotPixels, "dot")) return NxDotFail("memory pool", static_cast<long long>(NX_DOT_POOL));
        g_nxDotPoolOk = true;
    }
    const NxApi& a = g_nxApi;
    if (g_nxDotOk) { a.texFinalize(&g_nxDotImg); g_nxDotOk = false; }
    int align = NxStrideAlign();
    int stride = (NX_DOT * 4 + align - 1) & ~(align - 1);
    NxOpaque d{};
    a.tbDefaults(&d); a.tbDevice(&d, g_nxDevice); a.tbTarget(&d, NVN_TARGET_2D); a.tbFormat(&d, fmt);
    a.tbSize(&d, NX_DOT, NX_DOT); a.tbFlags(&d, NVN_TEX_LINEAR); a.tbStride(&d, stride);
    size_t bytes = a.tbStorageSize(&d);
    a.tbStorage(&d, &g_nxDotPoolObj, 0);
    if (!bytes || bytes > NX_DOT_POOL || static_cast<size_t>(stride) * NX_DOT > NX_DOT_POOL || !a.texInit(&g_nxDotImg, &d)) return NxDotFail("image", static_cast<long long>(bytes));
    g_nxDotOk = true; g_nxDotFmt = fmt; g_nxDotStride = stride; g_nxDotSetup++;
    if (fmt == NVN_R11G11B10F) NxBuildLut();
    NXM_LOG("dot image ready: format %d (screen %d), row stride %d", fmt, screenFmt, stride);
    return true;
}
// The menu is drawn only on the screen: the largest widescreen UI target seen, in the first one's format (the
// slingshot's aiming view binds a smaller target in the same frame, an area load a large square one: Fast Travel's
// findings). g_nxImgLock held
bool NxScreen(int w, int h, int fmt) {
    if (w == g_nxScrW && h == g_nxScrH && fmt == g_nxScrFmt) return true;
    bool wide = static_cast<long long>(w) * 100 >= static_cast<long long>(h) * 170 && static_cast<long long>(w) * 100 <= static_cast<long long>(h) * 185;
    if (wide && (g_nxScrFmt < 0 || fmt == g_nxScrFmt) && static_cast<long long>(w) * h > static_cast<long long>(g_nxScrW) * g_nxScrH) {
        NXM_LOG("screen %dx%d format %d%s", w, h, fmt, g_nxScrW ? " (larger than the one before)" : "");
        g_nxScrW = w; g_nxScrH = h; g_nxScrFmt = fmt;
        return true;
    }
    if (g_nxSkipLogs < 8) { g_nxSkipLogs++; NXM_LOG("not drawn on a %dx%d format %d target (the screen is %dx%d format %d)", w, h, fmt, g_nxScrW, g_nxScrH, g_nxScrFmt); }
    return false;
}

// a drawing thread, a HUD layer binding `screen` as its target: the menu, or the dot, is copied onto it
void NxCopy(void* cmd, const void* screen) {
    bool menu = g_nxOpen.load(std::memory_order_relaxed);
    bool dot = !menu && g_nxDotWanted.load(std::memory_order_relaxed) && NxmTicks() - g_nxBeat.load(std::memory_order_relaxed) < NxmFreq() / 4;
    if (!menu && !dot) return;
    const NxApi& a = g_nxApi;
    int w = a.texW(screen), h = a.texH(screen);
    if (a.texSamples(screen) > 1 || a.texTarget(screen) != NVN_TARGET_2D || w < 640 || h < 360) return;
    int fmt = a.texFormat(screen);
    int front, x, y, pw, ph, r;
    {
        NxLock k(g_nxImgLock);
        if (!NxScreen(w, h, fmt)) return;
        if (menu ? !NxImages(fmt, w, h) : !NxDotImage(fmt)) return;
        if (menu ? g_nxPaintedGen != g_nxGen : g_nxDotGen != g_nxDotSetup || !g_nxDotR) return;   // not painted yet
        front = g_nxFront; pw = g_nxW; ph = g_nxH; r = g_nxDotR;
    }
    if (menu) {
        NxPlace(w, h, pw, ph, &x, &y);   // (HsmlNxFrame maps a touch the same way)
        if (pw < 1 || ph < 1 || x + pw > w || y < 0 || y + ph > h) return;
        NxRegion src{0, 0, 0, pw, ph, 1}, dst{x, y, 0, pw, ph, 1};
        a.barrier(cmd, NVN_BARRIER);
        a.copy(cmd, &g_nxImg[front], nullptr, &src, screen, nullptr, &dst, NVN_COPY_2D);
        a.barrier(cmd, NVN_BARRIER);
    } else {
        // one copy per row of the circle (centre NX_DOT / 2): pixels left of the centre: half = sqrt(r^2 - dy^2)
        int cx = w / 2, cy = h / 2, c = NX_DOT / 2;
        a.barrier(cmd, NVN_BARRIER);
        for (int dy = -r; dy < r; dy++) {
            float fy = static_cast<float>(dy) + 0.5f;
            int half = static_cast<int>(__builtin_sqrtf(static_cast<float>(r * r) - fy * fy) + 0.5f);
            if (half < 1) continue;
            NxRegion src{c - half, c + dy, 0, 2 * half, 1, 1}, dst{cx - half, cy + dy, 0, 2 * half, 1, 1};
            a.copy(cmd, &g_nxDotImg, nullptr, &src, screen, nullptr, &dst, NVN_COPY_2D);
        }
        a.barrier(cmd, NVN_BARRIER);
    }
    u64 n = ++g_nxCopies;
    if ((n & (n - 1)) == 0 && n <= 4096) NXM_LOG("copy %llu (%s) onto screen %p %dx%d format %d", static_cast<unsigned long long>(n), menu ? "menu" : "dot", screen, w, h, fmt);
}

void NxSetTargets(u64 cmd, u64 count, u64 colors, u64 views, u64 depth, u64 depthView, u64 a6, u64 a7) {
    const void* const* list = reinterpret_cast<const void* const*>(colors);
    if (g_nxApiOk.load(std::memory_order_acquire) && static_cast<int>(static_cast<u32>(count)) > 0 && list && list[0]) {
        NxSlot* slot = NxFindSlot(NxThread());
        if (slot && slot->kind == NXL_HUD) NxCopy(reinterpret_cast<void*>(cmd), list[0]);
    }
    g_nxSetTargets.load(std::memory_order_relaxed)(cmd, count, colors, views, depth, depthView, a6, a7);
}
NxFn NxWrappedLookup(const void* device, const char* name) {
    NxFn real = g_nxLookup(device, name);
    if (!real || !name) return real;
    if (NxSame(name, "nvnCommandBufferSetRenderTargets")) { g_nxSetTargets.store(reinterpret_cast<NxFwd8>(real)); return reinterpret_cast<NxFn>(&NxSetTargets); }
    return real;
}
HOOK_DEFINE_TRAMPOLINE(NxGfxLoadHook) {
    static void Callback(const void* device, NxLookup lookup) {
        if (!lookup) { Orig(device, lookup); return; }
        g_nxLookup = lookup;
        if (device) g_nxDevice = device;
        Orig(device, &NxWrappedLookup);
        NXM_LOG("graphics table loaded (device %p): render-target bind %s", device, g_nxSetTargets.load() ? "wrapped" : "missing");
        NxResolveApi();
    }
};
HOOK_DEFINE_TRAMPOLINE(NxDrawLayerHook) {
    static void Callback(void* display, void* layer, u32 key) {
        u8 kind = layer ? NxLayerKind(layer) : static_cast<u8>(NXL_OTHER);
        uintptr_t th = NxThread();
        NxSlot* slot = NxFindSlot(th);
        bool nested = slot != nullptr;
        u8 outer = nested ? slot->kind : static_cast<u8>(NXL_OTHER);
        if (!slot) slot = NxClaimSlot(th);
        if (slot) slot->kind = kind;
        Orig(display, layer, key);
        if (!slot) return;
        if (nested) slot->kind = outer;
        else { slot->kind = NXL_OTHER; slot->key.store(0, std::memory_order_release); }
    }
};

// ---- input: the pads (HsmlNxPad) and the touch screen (sdk functions found by name) ----
u64 g_nxPadB; float g_nxPadLx, g_nxPadLy;
bool g_nxmMute;                  // a mod took the press that is held now (a row records a button): the menu does not act on it
struct NxTouchState { s64 sampling; s32 count, reserved; struct { u64 dt; u32 attr; s32 finger, x, y, dx, dy, angle, res; } t[1]; };
void (*g_nxTouchInit)();
void (*g_nxTouchGet)(NxTouchState*);
bool g_nxTouchUp, g_nxTouchWas;
void NxTouchInit() {
    g_nxTouchInit = reinterpret_cast<void (*)()>(hsnx::Sym("_ZN2nn3hid21InitializeTouchScreenEv"));
    g_nxTouchGet = reinterpret_cast<void (*)(NxTouchState*)>(hsnx::Sym("_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE"));
    NXM_LOG("touch screen %s", g_nxTouchInit && g_nxTouchGet ? "found (a tap or a mouse click in the emulator's window works the menu)" : "not found in this sdk: pads only");
}
// a finger's place on the 1280 x 720 touch screen, or false
bool NxTouch(int* x, int* y) {
#ifdef HSML_NX_TEST_TOUCH
    if (HSML_NX_TEST_TOUCH(*x, *y)) return true;   // the mod's test pad
#endif
    if (!g_nxTouchInit || !g_nxTouchGet) return false;
    if (!g_nxTouchUp) { g_nxTouchInit(); g_nxTouchUp = true; }
    NxTouchState st{};
    g_nxTouchGet(&st);
    if (st.count < 1) return false;
    *x = st.t[0].x; *y = st.t[0].y;
    return true;
}

// ---- memory: the process heap's new end (NxmMemory): the pixels, then ImGui's arena ----
// ImGui's memory: first fit over NXM_ARENA bytes, free blocks kept by address and merged (the menu uses about 0.4 MB).
// Full: the game's malloc as a last resort (found by name in main), logged once
constexpr size_t NXM_ARENA = 2u << 20;
struct NxmBlk { size_t size; NxmBlk* next; };   // a block's first 16 bytes (size with them); next: while it is free
unsigned char* g_nxmArena;
NxmBlk* g_nxmFreeBlk;
size_t g_nxmArenaUsed, g_nxmArenaPeak;
NxSpin g_nxmArenaLock;
bool g_nxmArenaFull;
void* (*g_nxmMalloc)(size_t);
void (*g_nxmFree)(void*);
void* NxmArenaAlloc(size_t n) {
    size_t need = ((n + 15) & ~static_cast<size_t>(15)) + sizeof(NxmBlk);
    NxLock k(g_nxmArenaLock);
    for (NxmBlk** pp = &g_nxmFreeBlk; *pp; pp = &(*pp)->next) {
        NxmBlk* b = *pp;
        if (b->size < need) continue;
        if (b->size - need >= 64) {
            NxmBlk* rest = reinterpret_cast<NxmBlk*>(reinterpret_cast<unsigned char*>(b) + need);
            rest->size = b->size - need; rest->next = b->next; *pp = rest; b->size = need;
        } else *pp = b->next;
        g_nxmArenaUsed += b->size;
        if (g_nxmArenaUsed > g_nxmArenaPeak) g_nxmArenaPeak = g_nxmArenaUsed;
        return b + 1;
    }
    return nullptr;
}
void NxmArenaFree(void* p) {
    NxmBlk* b = static_cast<NxmBlk*>(p) - 1;
    NxLock k(g_nxmArenaLock);
    g_nxmArenaUsed -= b->size;
    NxmBlk* prev = nullptr; NxmBlk** pp = &g_nxmFreeBlk;
    while (*pp && *pp < b) { prev = *pp; pp = &(*pp)->next; }
    b->next = *pp; *pp = b;
    if (b->next && reinterpret_cast<unsigned char*>(b) + b->size == reinterpret_cast<unsigned char*>(b->next)) { b->size += b->next->size; b->next = b->next->next; }
    if (prev && reinterpret_cast<unsigned char*>(prev) + prev->size == reinterpret_cast<unsigned char*>(b)) { prev->size += b->size; prev->next = b->next; }
}
bool NxmInArena(const void* p) { const unsigned char* c = static_cast<const unsigned char*>(p); return g_nxmArena && c >= g_nxmArena && c < g_nxmArena + NXM_ARENA; }
void* NxmImAlloc(size_t n, void*) {
    if (void* p = NxmArenaAlloc(n)) return p;
    if (!g_nxmArenaFull) { g_nxmArenaFull = true; NXM_LOG("ImGui's %zu bytes are full (asked for %zu more): the game's malloc from here on", NXM_ARENA, n); }
    return g_nxmMalloc ? g_nxmMalloc(n) : nullptr;
}
void NxmImFree(void* p, void*) { if (!p) return; if (NxmInArena(p)) NxmArenaFree(p); else if (g_nxmFree) g_nxmFree(p); }
// The menu's memory, once, on the thread that opens the menu first: the process's heap made NXM_BLOCK longer. The
// game set the heap's size at its start and its allocators know nothing of what comes after that end. (The game's own
// malloc must not give it, see the top; nn::os::AllocateMemoryBlock refuses: the game has the whole heap.)
constexpr size_t NXM_BLOCK = NX_RT_BYTES + NXM_ARENA;   // a multiple of 2 MB, as the heap's size must be
bool NxmMemory() {
    if (g_nxMem) return true;
    if (g_nxMemBad) return false;
    u64 at = 0, room = 0, total = 0, used = 0, cur = 0;
    svcGetInfo(&at, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0); svcGetInfo(&room, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0); svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    // the heap as it is now: the heap-type memory from the region's start on
    for (u64 a = at; at && a < at + room;) {
        MemoryInfo mi{}; u32 page = 0;
        if (svcQueryMemory(&mi, &page, a) != 0 || (mi.type & 0xff) != MemType_Heap || !mi.size) break;
        a = mi.addr + mi.size; cur = a - at;
    }
    void* base = nullptr;
    Result r = cur && !(cur & 0x1FFFFF) && cur + NXM_BLOCK <= room ? svcSetHeapSize(&base, cur + NXM_BLOCK) : 0xFFFFFFFFu;
    if (r != 0 || reinterpret_cast<u64>(base) != at) {
        g_nxMemBad = true;
        NXM_LOG("no memory for the menu (%zu bytes at the end of the process's heap: result %#x; heap %llu MB, the process has %llu of %llu MB): the menu can't open; the mods' settings files still work",
                NXM_BLOCK, static_cast<unsigned>(r), static_cast<unsigned long long>(cur >> 20), static_cast<unsigned long long>(used >> 20), static_cast<unsigned long long>(total >> 20));
        return false;
    }
    unsigned char* m = reinterpret_cast<unsigned char*>(at + cur);   // (new heap pages are zero)
    g_nxmArena = m + NX_RT_BYTES;
    g_nxmFreeBlk = reinterpret_cast<NxmBlk*>(g_nxmArena); g_nxmFreeBlk->size = NXM_ARENA; g_nxmFreeBlk->next = nullptr;
    NxLock k(g_nxImgLock);
    g_nxWork = reinterpret_cast<uint32_t*>(m + NX_POOL);
    g_nxMem = m;
    NXM_LOG("memory: %zu bytes at %p, the process's heap made longer (%llu -> %llu MB; the process had %llu of %llu MB in use)", NXM_BLOCK, m,
            static_cast<unsigned long long>(cur >> 20), static_cast<unsigned long long>((cur + NXM_BLOCK) >> 20), static_cast<unsigned long long>(used >> 20), static_cast<unsigned long long>(total >> 20));
    return true;
}

// ---- the menu's settings: <mount>:/OoT-Mods/mod_menu.txt ----
const char* const NXM_DIR = HSML_NX_SD ":/OoT-Mods";
const char* const NXM_SETTINGS = HSML_NX_SD ":/OoT-Mods/mod_menu.txt";
void NxmHostLog(const char* t) { HSML_NX_LOG("%s %s", HSML_NX_TAG, t); }
void NxmSaveSettings() {
    char t[1536];
    int n = hsui::SettingsWrite(t, sizeof t);
    if (n < 0 || n >= static_cast<int>(sizeof t) || !(HSML_NX_SD_OK)) { NXM_LOG("settings: not saved (%s)", (HSML_NX_SD_OK) ? "too long" : "no SD card"); return; }
    hsnx::MakeDir(NXM_DIR);
    bool ok = hsnx::WriteAt(NXM_SETTINGS, t, static_cast<size_t>(n));
    NXM_LOG("settings: %s %s (%d bytes)", ok ? "saved" : "could not write", NXM_SETTINGS, n);
}

// ---- open / close (as the PC host, ui/ui.cpp) ----
u64 g_nxmOwnTick, g_nxmModTick;   // the last open / close by the menu's own gesture / by a mod's shortcut (0: none yet)
u64 g_nxLastHash;
bool g_nxmBooted;
NxSpin g_nxmBootLock;
// once, after every module's exl_main ran (the first pad read, frame or shortcut): the menu's settings and the mods
void NxmBoot() {
    if (g_nxmBooted) return;
    NxLock k(g_nxmBootLock);
    if (g_nxmBooted) return;
    static char text[2048];
    if ((HSML_NX_SD_OK) && hsnx::ReadText(NXM_SETTINGS, text, sizeof text) > 0) { hsui::SettingsParse(text); NXM_LOG("settings: read %s (size %d %%)", NXM_SETTINGS, hsui::g_set.menuSize); }
    if (!g_nxTouchInit || !g_nxTouchGet) hsui::g_set.passInput = 0;   // (no touch screen in this sdk: only the pads can work the menu)
    int pages = 0, listed = 0;
    for (int i = 0; i < g_nxmModN; i++) {
        const HsmlNxMod* m = g_nxmMods[i].mod;
#ifdef HSML_NX_NO_ENTRY
        if (m == &g_nxmSelf) continue;   // (the menu itself: its own entry, HSML Settings, is it)
#endif
        listed++;
        static char meta[1280];
        // (meta: only in a struct of 2026-11-24 or later, which is longer)
        const char* more = m->size >= offsetof(HsmlNxMod, meta) + sizeof(m->meta) && m->meta ? m->meta : "";
        snprintf(meta, sizeof meta, "name = %s\nversion = %s\nauthor = %s\nabout = %s\n%s", m->name, m->version ? m->version : "", m->author ? m->author : "", m->about ? m->about : "", more);
        hsui::ModSeen(m->name, "", meta, hsui::MOD_RUNNING);
        if (m->page && hsui::Register(m->name, m->name, m->page)) pages++;
    }
    NXM_LOG("%d mod(s) in the list, %d with a settings page", listed, pages);
    g_nxmBooted = true;
}
void NxmSetOpen(bool on, bool own) {
    if (on && (!g_nxmHostOk || !NxmMemory())) return;
    if (g_nxOpen.exchange(on) == on) return;
    u64 t = NxmTicks(); if (!t) t = 1;
    if (own) g_nxmOwnTick = t; else g_nxmModTick = t;
    if (on) hsui::Opened();
    g_nxLastHash = 0;
    NXM_LOG("%s%s", on ? "open" : "closed", g_nxApiOk ? "" : " (graphics functions not seen: nothing can be drawn)");
}
bool NxmJust(u64 tick) { return tick && NxmTicks() - tick < NxmFreq() / 2; }

// HsmlNxHost: these run in this module for every mod, on the calling mod's thread
// A mod's own shortcut: the menu at its page; closed when it already shows that page. The shortcut may be the same
// buttons as the menu's own gesture (R3 twice), which has then just opened or closed the menu itself: right after
// that the call only picks the page, and never opens again what the gesture closed
void NxmOpenPage(const char* mod) {
    NxmBoot();
    bool justOwn = NxmJust(g_nxmOwnTick);
    if (!g_nxOpen.load()) { if (!justOwn) { hsui::OpenPage(mod); NxmSetOpen(true, false); } return; }
    if (!justOwn && hsui::ShowsPage(mod)) { NxmSetOpen(false, false); return; }
    hsui::OpenPage(mod);
}
int NxmIsOpen() { return g_nxOpen.load(std::memory_order_relaxed); }
// "The controller works the menu" off (pass_input): the game and the mods keep the pads while the menu is open, and
// touch works the menu. The menu's own gesture and the mods' shortcuts open and close it either way
int NxmTakesPad() { return g_nxOpen.load(std::memory_order_relaxed) && !hsui::g_set.passInput; }
// the dot as a mod asks for it; what the dot image holds
struct NxDotKey { float size, col[4]; int scrH; u32 gen; } g_nxDotAsk, g_nxDotKey;
void NxPaintDot() {
    int scrH, stride, fmt; u32 gen;
    { NxLock k(g_nxImgLock); if (!g_nxDotOk) return; scrH = g_nxScrH; stride = g_nxDotStride; gen = g_nxDotSetup; fmt = g_nxDotFmt; }
    NxDotKey key = g_nxDotAsk; key.scrH = scrH; key.gen = gen;
    if (g_nxDotGen == gen && !__builtin_memcmp(&key, &g_nxDotKey, sizeof key)) return;
    g_nxDotKey = key;
    float r = fmaxf(key.size * 0.5f * static_cast<float>(scrH) / 1080.f, 1.f);   // px at 1080 rows
    int outer = static_cast<int>(r + 1.5f + 0.5f);
    if (outer > NX_DOT / 2 - 1) outer = NX_DOT / 2 - 1;
    static uint32_t px[NX_DOT * NX_DOT];
    const float* c = key.col;
    auto b8 = [](float v) { return static_cast<uint32_t>(fminf(fmaxf(v, 0.f), 1.f) * 255.f + 0.5f); };
    uint32_t fill = b8(c[0]) | (b8(c[1]) << 8) | (b8(c[2]) << 16) | 0xff000000u;
    for (int y = 0; y < NX_DOT; y++)
        for (int x = 0; x < NX_DOT; x++) {
            float dx = static_cast<float>(x) + 0.5f - NX_DOT / 2, dy = static_cast<float>(y) + 0.5f - NX_DOT / 2;
            px[y * NX_DOT + x] = dx * dx + dy * dy <= r * r ? fill : 0xff101010u;   // a dark rim around the dot
        }
    NxConvert(fmt, px, NX_DOT, g_nxDotPixels, stride, NX_DOT, NX_DOT);
    if (g_nxDotPoolCached && g_nxApi.poolFlush) g_nxApi.poolFlush(&g_nxDotPoolObj, 0, NX_DOT_POOL);
    NxLock k(g_nxImgLock);
    if (gen == g_nxDotSetup) { g_nxDotR = outer; g_nxDotGen = gen; }
}
void NxmDot(int wanted, float px, const float* rgba) {
    g_nxBeat.store(NxmTicks(), std::memory_order_relaxed);
    bool dot = wanted && rgba && !g_nxOpen.load(std::memory_order_relaxed);
    if (dot) { __builtin_memset(&g_nxDotAsk, 0, sizeof g_nxDotAsk); g_nxDotAsk.size = px; for (int i = 0; i < 4; i++) g_nxDotAsk.col[i] = rgba[i]; }
    g_nxDotWanted.store(dot, std::memory_order_relaxed);
    if (dot) NxPaintDot();
}
// a mod's log line through the host (2.1): the HSML module keeps it for the Log page; a mod's own copy logs it
void NxmLog(const char* mod, int level, const char* text) {
#ifdef HSML_NX_LOG_LINE
    HSML_NX_LOG_LINE(mod, level, text);
#else
    HSML_NX_LOG("%s [%s]%s %s", HSML_NX_TAG, mod ? mod : "?", level >= HSML_NX_LOG_ERROR ? " error:" : level == HSML_NX_LOG_WARN ? " warning:" : "", text ? text : "");
#endif
}
const HsmlNxHost g_nxmHost = {sizeof(HsmlNxHost), NxmOpenPage, NxmIsOpen, NxmTakesPad, NxmDot, NxmLog, NXM_RELEASE};
// the host's services for this module: its own when it hosts, else the hosting module's (null until its exl_main ran;
// a host built before 2.1 has a shorter struct: NxmHostWithLog checks the size for Log)
const HsmlNxHost* NxmHost() {
    if (g_nxmIsHost) return g_nxmHostOk ? &g_nxmHost : nullptr;
    const HsmlNxHost* h = g_nxmHostMod ? g_nxmHostMod->host : nullptr;
    return h && h->size >= HSML_NX_HOST_MIN_SIZE ? h : nullptr;
}
// the host's Log, when it has one
const HsmlNxHost* NxmHostWithLog() {
    const HsmlNxHost* h = NxmHost();
    return h && h->size >= offsetof(HsmlNxHost, Log) + sizeof(h->Log) && h->Log ? h : nullptr;
}

// ---- the HsmlApi a mod's HsmlMenuRegister gets (hsml.h version 3: the menu's fields; no loader here, the rest 0) ----
void NxmApiLog(const char*, const char* text) {
    if (const HsmlNxHost* h = NxmHostWithLog()) h->Log(g_nxmSelf.name, HSML_NX_LOG_INFO, text);
    else HSML_NX_LOG("%s %s", HSML_NX_TAG, text);
}
int NxmApiRegister(const char*, const HsmlMenuPage* page) { g_nxmSelf.page = page; return page != nullptr; }
void NxmApiOpenPage(const char*) { if (const HsmlNxHost* h = NxmHost()) h->OpenPage(g_nxmSelf.name); }
int NxmApiIsOpen() { const HsmlNxHost* h = NxmHost(); return h ? h->IsOpen() : 0; }
int NxmApiTakesPad() { const HsmlNxHost* h = NxmHost(); return h ? h->TakesPad() : 0; }
HsmlApi g_nxmApi;

// ---- the menu's frame (the host mod's thread) ----
ImGuiContext* g_nxCtx;
uipaint::Atlas g_nxAtlas;
u32 g_nxLay, g_nxStyleLay = ~0u, g_nxLayGen = ~0u;   // the layout: counts changes of the images, the panel or the scale
int g_nxLayW, g_nxLayH; float g_nxLayScale;
u64 g_nxLastTick;
u32 g_nxFrames, g_nxPaints;
float g_nxPaintMs;
float g_nxTitleH;   // the menu window's title bar height in panel pixels (0 before the first frame)

// The panel for a screen of scrH rows at the menu's Menu size: menu scale and pixels, inside the images (mw x mh).
// win_w x win_h pixels per 100 % of scale for the page (as dragged by its right / bottom edge; 0 = 768 x 534), and the
// mod list's width beside it while it is out. The scale is Menu size on a screen of 1080 rows or more and Menu size x
// rows / 1080 below
constexpr int NX_LEAST_W = 360, NX_LEAST_H = 300;   // the smallest page a drag leaves, per 100 % of menu scale
void NxPanel(int scrH, int mw, int mh, float* screenK, float* scale, int* w, int* h) {
    float k = fminf(static_cast<float>(scrH) / 1080.f, 1.f), sc = static_cast<float>(hsui::g_set.menuSize) * 0.01f * k;
    float pageW = (hsui::g_set.winW > 0 ? fmaxf(static_cast<float>(hsui::g_set.winW), NX_LEAST_W) : NX_PAGE_W) + (hsui::g_set.railIn ? 0.f : NX_LIST_W);
    float pageH = hsui::g_set.winH > 0 ? fmaxf(static_cast<float>(hsui::g_set.winH), NX_LEAST_H) : NX_PANEL_H;
    int pw = static_cast<int>(pageW * sc + 0.5f) & ~3, ph = static_cast<int>(pageH * sc + 0.5f) & ~1;
    *screenK = k; *scale = sc; *w = pw < mw ? pw : mw; *h = ph < mh ? ph : mh;
}

}  // namespace

extern "C" { __attribute__((visibility("default"), used)) HsmlNxMod* hsml_nx_mod_v1 = &g_nxmSelf; }

// ---- for the mod ----
// The buttons held on all pads (npad bits) and the left stick, on every pad read, menu open or not. Only the hosting
// module's call does something: the mods' pages see every change first (a press one of them takes is not the
// menu's), then the menu's own open gesture
void HsmlNxPad(u64 b, float lx, float ly) {
    if (!g_nxmIsHost || !g_nxmHostOk) return;
    NxmBoot();
    static u64 sent = ~0ull;
    if (b != sent) {
        sent = b;
        bool taken = hsui::Input(HSML_IN_PAD, static_cast<int>(b & 0xffffffffu), static_cast<int>(b >> 32)) != 0;
        if (taken) g_nxmMute = b != 0; else if (!b) g_nxmMute = false;
        static int lines;
        if (hsui::g_set.padLog && lines < 3000) { lines++; NXM_LOG("pad: buttons %05llx%s%s", static_cast<unsigned long long>(b), b & 0x10 ? " L3" : "", b & 0x20 ? " R3" : ""); }
    }
    g_nxPadB = b; g_nxPadLx = lx; g_nxPadLy = ly;
    bool toggle = hsui::PadGesture(b, static_cast<double>(NxmTicks()) / static_cast<double>(NxmFreq()));
    // (a mod's shortcut may be the same buttons and may have run first: then it has just opened or closed the menu)
    if (toggle && !NxmJust(g_nxmModTick)) NxmSetOpen(!g_nxOpen.load(), true);
}

// The centre dot while the menu is closed (a crosshair), through whichever module hosts. Once per view update, wanted
// or not: the dot goes a quarter second after the calls stop. px = diameter on a 1080-row screen, rgba = 4 floats 0..1
void HsmlNxDot(bool wanted, float px, const float* rgba) {
    if (const HsmlNxHost* h = NxmHost()) h->Dot(wanted ? 1 : 0, px, rgba);
}

// Once per frame of the host mod (one thread): while the menu is open one ImGui frame (at most 70 per second), painted
// and published only when its picture changed
void HsmlNxFrame() {
    if (!g_nxmIsHost || !g_nxmHostOk) return;
    NxmBoot();
    if (!g_nxOpen.load(std::memory_order_relaxed)) return;
    u64 now = NxmTicks(), fr = NxmFreq();
    if (g_nxLastTick && now - g_nxLastTick < fr / 70) return;
    int w, h, mw, mh, stride, x0, y0, scrW, scrH, fmt; u32 gen; float scale, screenK; int front;
    {
        NxLock k(g_nxImgLock);
        if (!g_nxImgOk) return;   // the first copy sets the images up (it knows the screen)
        mw = g_nxMaxW; mh = g_nxImgRows; stride = g_nxStride; gen = g_nxGen; front = g_nxFront; fmt = g_nxFmt;
        scrW = g_nxScrW; scrH = g_nxScrH;
    }
    // The panel by Menu size. A new panel (the setting, the mod list in or out, new images) is a new layout: styled
    // again, painted and converted in full
    NxPanel(scrH, mw, mh, &screenK, &scale, &w, &h);
    NxPlace(scrW, scrH, w, h, &x0, &y0);   // as NxCopy places it
    // The touch screen (1280 x 720) on the screen image. A touch that goes down on the panel's right or bottom edge (a
    // finger's width outside it, a little inside) drags that edge, the corner both: the page's size per 100 % of scale
    // goes to win_w / win_h, saved when the finger lifts; the top left stays. A touch that goes down on the title bar
    // (left of its X) moves the panel with the finger, as the PC's window; kept until the game closes, not saved. ImGui
    // gets no touch meanwhile
    int tx = 0, ty = 0;
    bool touch = NxTouch(&tx, &ty);
    float sx = static_cast<float>(tx) * static_cast<float>(scrW) / 1280.f, sy = static_cast<float>(ty) * static_cast<float>(scrH) / 720.f;
    static int drag;   // 1 the right edge, 2 the bottom edge, 3 the corner, 4 the title bar
    static float grabX, grabY;   // the finger's place on the panel when it went down on the title bar
    bool dragging = drag != 0;
    if (touch && !g_nxTouchWas) {
        float out = 28.f * static_cast<float>(scrH) / 720.f, in = 10.f * static_cast<float>(scrH) / 720.f;
        float r = static_cast<float>(x0 + w), b = static_cast<float>(y0 + h), l = static_cast<float>(x0), t = static_cast<float>(y0);
        bool nearR = sx >= r - in && sx <= r + out && sy >= t - out && sy <= b + out;
        bool nearB = sy >= b - in && sy <= b + out && sx >= l - out && sx <= r + out;
        drag = (nearR ? 1 : 0) | (nearB ? 2 : 0);
        if (!drag && g_nxTitleH > 0.f && sx >= l && sx < r - g_nxTitleH && sy >= t && sy < t + g_nxTitleH) {
            drag = 4; grabX = sx - l; grabY = sy - t;
        }
        if (drag) {   // from now on the panel stays where it is (a bottom edge under the finger, not centred)
            g_nxPosX.store(static_cast<float>(x0) / static_cast<float>(scrW), std::memory_order_relaxed);
            g_nxPosY.store(static_cast<float>(y0) / static_cast<float>(scrH), std::memory_order_relaxed);
        }
        dragging = drag != 0;
    }
    if (drag == 4 && touch) {
        g_nxPosX.store(fmaxf(sx - grabX, 0.f) / static_cast<float>(scrW), std::memory_order_relaxed);
        g_nxPosY.store(fmaxf(sy - grabY, 0.f) / static_cast<float>(scrH), std::memory_order_relaxed);
        NxPlace(scrW, scrH, w, h, &x0, &y0);
    } else if (drag && touch) {
        float rail = hsui::g_set.railIn ? 0.f : NX_LIST_W;
        if (drag & 1) {
            float v = fminf(fmaxf((sx - static_cast<float>(x0)) / scale - rail, static_cast<float>(NX_LEAST_W)), static_cast<float>(mw) / scale - rail);
            hsui::g_set.winW = static_cast<int>(v + 0.5f);
        }
        if (drag & 2) {
            float v = fminf(fmaxf((sy - static_cast<float>(y0)) / scale, static_cast<float>(NX_LEAST_H)), static_cast<float>(mh) / scale);
            hsui::g_set.winH = static_cast<int>(v + 0.5f);
        }
        NxPanel(scrH, mw, mh, &screenK, &scale, &w, &h);
        NxPlace(scrW, scrH, w, h, &x0, &y0);
    } else if (drag == 4) {
        drag = 0;
        NXM_LOG("moved: panel %dx%d at (%d, %d)", w, h, x0, y0);
    } else if (drag) {
        drag = 0;
        NXM_LOG("dragged: page %d x %d at 100 %%, panel %dx%d", hsui::g_set.winW, hsui::g_set.winH, w, h);
        NxmSaveSettings();
    }
    if (gen != g_nxLayGen || w != g_nxLayW || h != g_nxLayH || scale != g_nxLayScale) {
        g_nxLayGen = gen; g_nxLayW = w; g_nxLayH = h; g_nxLayScale = scale; g_nxLay++;
        if (!drag) NXM_LOG("size %d %%: scale %.2f, panel %dx%d at (%d, %d) on a %dx%d screen", hsui::g_set.menuSize, scale, w, h, x0, y0, scrW, scrH);
    }
    u32 lay = g_nxLay;
    if (!g_nxCtx) {
        ImGui::SetAllocatorFunctions(NxmImAlloc, NxmImFree, nullptr);
        g_nxCtx = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.ConfigNavCursorVisibleAlways = true;   // pads first: the cursor shows without a first push
        unsigned char* px; int tw, th;
        io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
        g_nxAtlas = {px, tw, th, io.Fonts->TexUvWhitePixel.x, io.Fonts->TexUvWhitePixel.y};
        NXM_LOG("imgui ready (font atlas %dx%d, %zu of its %zu bytes in use)", tw, th, g_nxmArenaUsed, NXM_ARENA);
    }
    ImGui::SetCurrentContext(g_nxCtx);
    ImGuiIO& io = ImGui::GetIO();
    if (g_nxStyleLay != lay) { hsui::ScreenScale(screenK); hsui::Style(scale, true); g_nxStyleLay = lay; }
    io.DisplaySize = ImVec2(static_cast<float>(w), static_cast<float>(h));
    float dt = g_nxLastTick ? static_cast<float>(now - g_nxLastTick) / static_cast<float>(fr) : 1.f / 60;
    io.DeltaTime = dt > 0.25f ? 0.25f : dt < 0.001f ? 0.001f : dt;
    g_nxLastTick = now;
    if (g_nxmMute || hsui::g_set.passInput) hsui::FeedPad(0, 0, 0);   // (the game keeps the controller: touch works the menu)
    else hsui::FeedPad(g_nxPadB, g_nxPadLx, g_nxPadLy);
    if (!dragging) {   // the touch screen (read above) as ImGui's mouse: on the screen image, then into the panel
        if (touch) {
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMousePosEvent(sx - static_cast<float>(x0), sy - static_cast<float>(y0));
            if (!g_nxTouchWas) io.AddMouseButtonEvent(0, true);
        } else if (g_nxTouchWas) {
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMouseButtonEvent(0, false);
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        }
    }
    g_nxTouchWas = touch;
    ImGui::NewFrame();
    hsui::Build();
    if (ImGuiWindow* win = ImGui::FindWindowByName("###hsml")) g_nxTitleH = win->TitleBarHeight;   // (the next touch's title bar)
    if (hsui::TakeClose()) NxmSetOpen(false, true);   // (the title bar's X)
    ImGui::Render();
    g_nxFrames++;
    ImDrawData* dd = ImGui::GetDrawData();
    u64 hash = uipaint::Hash(dd) ^ (static_cast<u64>(lay) << 48);
    if (hash == g_nxLastHash && g_nxPaintedGen == gen) return;   // the same picture: nothing to paint
    u64 t0 = NxmTicks();
    int next = (front + 1) % NX_IMGS;
    uint32_t* work = g_nxWork;
    uipaint::Target t = {work, w, h, w};
    uipaint::Paint(dd, t, g_nxAtlas, 0xff000000u);
    u64 t1 = NxmTicks();
    u32 no = ++g_nxPaintNo;
    bool all = g_nxRowLay != lay;   // a new layout: nothing of it in the images yet, the picture before has other rows
    if (all) { g_nxRowLay = lay; for (auto& p : g_nxImgPaint) p = 0; }
    int rows = 0;
    unsigned char* dst = g_nxPixels + static_cast<size_t>(next) * NX_SLOT;
    for (int y = 0; y < h; y++) {
        u64 rh = NxRowHash(work + static_cast<size_t>(y) * w, w);
        if (all || rh != g_nxRowHash[y]) { g_nxRowHash[y] = rh; g_nxRowPaint[y] = no; }
        if (g_nxRowPaint[y] <= g_nxImgPaint[next]) continue;   // the image has this row already
        NxConvert(fmt, work + static_cast<size_t>(y) * w, w, dst + static_cast<size_t>(y) * stride, stride, w, 1);
        rows++;
    }
    g_nxImgPaint[next] = no;
    if (g_nxPoolCached && g_nxApi.poolFlush) g_nxApi.poolFlush(&g_nxPoolObj, static_cast<ptrdiff_t>(next * NX_SLOT), g_nxImgBytes);
    {
        NxLock k(g_nxImgLock);
        if (gen != g_nxGen) return;   // the images were rebuilt meanwhile: painted again next frame
        g_nxFront = next; g_nxW = w; g_nxH = h; g_nxPaintedGen = gen;
    }
    g_nxLastHash = hash;
    g_nxPaints++;
    float ms = static_cast<float>(NxmTicks() - t0) * 1000.f / static_cast<float>(fr);
    g_nxPaintMs += (ms - g_nxPaintMs) * (g_nxPaints == 1 ? 1.f : 0.1f);
    if ((g_nxPaints & (g_nxPaints - 1)) == 0 || g_nxPaints % 600 == 0)
        NXM_LOG("paint %u of %u frames, %.2f ms this one (%.2f painting, %d of %d rows converted; %.2f ms average), %d triangles",
                g_nxPaints, g_nxFrames, ms, static_cast<float>(t1 - t0) * 1000.f / static_cast<float>(fr), rows, h, g_nxPaintMs, dd->TotalIdxCount / 3);
    if (g_nxPaints % 600 == 0) NXM_LOG("ImGui's memory: %zu bytes in use, %zu at most", g_nxmArenaUsed, g_nxmArenaPeak);
}

// exl_main, before HsmlMenuRegister: who hosts; in the hosting module the two screen hooks (the graphics table loads
// early). Returns the api for HsmlMenuRegister. No file call and no allocation here
const HsmlApi* HsmlNxInstall() {
    g_nxmApi = {};
    g_nxmApi.version = HSML_VERSION; g_nxmApi.size = sizeof(HsmlApi);
    g_nxmApi.mainBase = NxmMain(); g_nxmApi.port = "switch"; g_nxmApi.release = "nx " NXM_RELEASE_TEXT;
    g_nxmApi.Log = NxmApiLog; g_nxmApi.MenuRegister = NxmApiRegister; g_nxmApi.MenuOpenPage = NxmApiOpenPage;
    g_nxmApi.MenuIsOpen = NxmApiIsOpen; g_nxmApi.MenuTakesPad = NxmApiTakesPad;
    NxmElect();
    if (!g_nxmIsHost) {
        NXM_LOG("this module's page goes into the menu of %s (it carries menu version %u, this module %u)", g_nxmHostMod->name, g_nxmHostMod->menuVersion, g_nxmSelf.menuVersion);
        return &g_nxmApi;
    }
    g_nxmMalloc = reinterpret_cast<void* (*)(size_t)>(hsnx::MainSym("malloc"));
    g_nxmFree = reinterpret_cast<void (*)(void*)>(hsnx::MainSym("free"));
    hsui::Host host{};
    host.pc = false; host.panel = true; host.Log = NxmHostLog; host.Save = NxmSaveSettings;
    host.brand = HSML_NX_BRAND; host.brandShort = HSML_NX_BRAND_SHORT;
#ifdef HSML_NX_LOG_READ
    host.LogRead = HSML_NX_LOG_READ;   // (CopyText, ShowLogFile, OpenFolder and sharpText are PC only: left empty)
#endif
    NxTouchInit();
    host.touch = g_nxTouchInit && g_nxTouchGet;
    hsui::Init(host, NXM_RELEASE_TEXT, "Switch");
    if (!NxSiteOk(NX_GFX_LOAD) || !NxSiteOk(NX_DRAW_LAYER)) return &g_nxmApi;   // (logged; no menu for any mod, the settings files work)
    NxGfxLoadHook::InstallAtOffset(NX_GFX_LOAD.off);
    NxDrawLayerHook::InstallAtOffset(NX_DRAW_LAYER.off);
    g_nxmHostOk = true;
    g_nxmSelf.host = &g_nxmHost;
    NXM_LOG("this module hosts the Mod Menu (menu version %u)", g_nxmSelf.menuVersion);
    return &g_nxmApi;
}
// the hosting module's name, for a mod's own log line (this module's when it hosts)
const char* HsmlNxHostName() { return g_nxmHostMod ? g_nxmHostMod->name : HSML_NX_NAME; }
bool HsmlNxHosts() { return g_nxmIsHost && g_nxmHostOk; }

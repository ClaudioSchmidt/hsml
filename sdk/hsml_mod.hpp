// HSML mod runtime (mod side; the loader is ../loader, the API ../hsml.h). Everything a ported Switch mod
// needs on Hookshot: guest memory (P / Rd), guest calls with pointer arguments copied in and out (CallGuest, ToGuest,
// FromGuest; float results), detours on guest functions with the guest register context (Ctx, InHook), a log file.
// The mod defines `extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir)` and calls
// HsmlModStart there (example/example.cpp). Guest calls and ToGuest work only inside a detour, within an InHook scope.
// Windows and Linux (HSML 2.1) build the same mod source: a detour is a plain C++ function `u64 f(Ctx*, ...)`, and the
// compiler passes the context where each OS's port expects it (rcx on Windows, rdi on Linux). Only hand-written
// assembly has to know which.
#pragma once
#include <cstdint>
#include <cstddef>
#include "../hsml.h"

// HSML_EXPORT int HsmlInit(...): the export on both systems (a mod's .so is built with -fvisibility=hidden, so only
// what is exported is seen). Mods written for Windows with `extern "C" __declspec(dllexport)` compile on Linux too:
// there __declspec(x) means "exported"
#ifdef _WIN32
#define HSML_EXPORT extern "C" __declspec(dllexport)
#else
#define HSML_EXPORT extern "C" __attribute__((visibility("default")))
#ifndef __declspec
#define __declspec(x) __attribute__((visibility("default")))
#endif
#endif

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;

// The usual layout (Hookshot, Longshot, Triforce, ReLink): host = guest + HS_MEM, the game's main module at HS_MAIN.
// Mods write main's addresses this way (HS_MAIN + off, f_82b50de0). From HSML 2.1.5 a port may differ (ReKarina: guest
// base 0, main at 0x7000000000, the same game build): HsmlModStart reads this port's from the loader, and
//   - Main(), P, Rd and the guest calls follow it;
//   - Hook / HostOf / CallGuest take main's addresses in either layout (the loader moves the usual one over);
//   - a value read from the game (a ctx's lr, a vtable) is in this port's: compare it with G(the usual address).
constexpr u64 HS_MEM = 0x100000000000ull;
constexpr u64 HS_MAIN = 0x80020000ull;
constexpr u64 HS_MAIN_SIZE = 0x4ea0000ull;   // main's size in this game build
extern u64 g_hsMem, g_hsMain;                // this port's (HsmlModStart; the usual ones until then)
extern u32 g_hsCtxSp, g_hsCtxV;              // where sp and v0 sit in this port's Ctx

inline u64 HsMem() { return g_hsMem; }
inline uintptr_t Main() { return g_hsMain; }
inline u64 G(u64 a) { return a >= HS_MAIN && a < HS_MAIN + HS_MAIN_SIZE ? a - HS_MAIN + g_hsMain : a; }
template<typename T> T* P(uintptr_t a) { return a ? reinterpret_cast<T*>(a + g_hsMem) : nullptr; }
template<typename T> T Rd(uintptr_t a) { return *P<T>(a); }
// p lies where the game's heap and resources are (a plausible pointer, safe to read). The usual layout: the Switch's
// heap range. ReKarina (2.1.5): its heap sits lower (0x1xxxxxxxx in 2.0.10) between unmapped space, so below main and
// in committed, readable memory (HsGuestReadable: VirtualQuery, regions cached per thread)
bool HsGuestReadable(uintptr_t p);
inline bool GuestHeapPtr(uintptr_t p) {
    if (g_hsMem) return p >= 0x800000000 && p < 0x8000000000;
    return p >= 0x10000000 && p < g_hsMain && HsGuestReadable(p);
}

// guest register context of a game function `u64 f(Ctx*)`: x0.. at +0, fp +0xe8, lr +0xf0 in every port. sp and v0..
// differ: +0xf8 / +0x110 in the usual ports, +0x100 / +0x200 in ReKarina: SP() and S(i) (2.1.5: the sp field is gone)
struct Ctx {
    u64 x[29]; u64 fp, lr;
    u64& SP() { return *reinterpret_cast<u64*>(reinterpret_cast<u8*>(this) + g_hsCtxSp); }
    float& S(int i) { return *reinterpret_cast<float*>(reinterpret_cast<u8*>(this) + g_hsCtxV + 16 * i); }
};
typedef u64 (*GuestFn)(Ctx*, u64, u64, u64);

// start: log file <Hookshot>\<logName>; mod = name in hsml.log. false (nothing set up): no loader API, or one whose
// guest memory layout differs from HS_MEM / HS_MAIN (memBase as the port reports it from HSML 2.1 on; mainBase only
// where the port says it, see hsml_mod.cpp); HsmlInit returns 0 then
bool HsmlModStart(const HsmlApi* api, const char* mod, const char* logName);
const HsmlApi* HsmlApiGet();
void HsLog(const char* fmt, ...);   // %lx / %lu as on the Switch (64-bit): no printf format check, see hsml_mod.cpp
// detour f_<guest>: returns the function to go on with (0 on failure, logged)
GuestFn HookGuest(const char* what, u64 guest, void* detour);
u64 HostOfGuest(u64 guest);

// scope for guest calls inside a detour: scratch memory below the guest sp
struct HsScope;
struct InHook {
    explicit InHook(Ctx* c);
    ~InHook();
    InHook(const InHook&) = delete;
    struct { Ctx* ctx; u64 top, low; HsScope* prev; } sc;
};

// guest call: x0.. = args; results x0 and s0..s2 (Vec3 returns) in *ret / f
struct GuestRet { u64 x0; float s[3]; };
GuestRet HsCall(uintptr_t fn, const u64* args, int n);
template<typename... A> GuestRet CallGuest(uintptr_t fn, A... a) {
    const u64 args[] = {0, static_cast<u64>(a)...};   // ints sign-extend; the callee reads w / x as it wants
    return HsCall(fn, args + 1, static_cast<int>(sizeof...(A)));
}
uintptr_t ToGuest(const void* p, size_t n);           // copy into the scope's scratch: guest address (0 outside a hook)
void FromGuest(void* p, uintptr_t g, size_t n);      // copy back (outputs)
u64 Ticks();
u64 TickFreq();
// <game>\<name> (settings files etc.)
const char* GameDir();
// which port runs the mod: "hookshot", "longshot", "triforce", "relink", the exe's name for others, "unknown" (HSML 1.x)
const char* PortName();

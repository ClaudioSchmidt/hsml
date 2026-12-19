// HSML core, Linux: Windows x64 ABI glue for the PE back end. Calls Windows code from Linux code and the other way
// round, plus the per-thread fake TEB that DLL code reads through %gs. Windows code takes its first argument in rcx,
// 32 bytes of shadow space, rsi/rdi/xmm6-15 callee-saved; the host is System V. A call from a DLL into a SysV function
// goes through a thunk made by make_win_thunk(); a call from here into DLL code goes through win_call().
#pragma once
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace pe {

// Sets up the fake TEB of the calling thread (arch_prctl ARCH_SET_GS) when it has none yet. False: it could not
// (no memory, or the kernel refused %gs); the caller logs it.
bool teb_ensure();
// The calling thread's fake TEB, nullptr before teb_ensure().
uint8_t* teb_current();
constexpr size_t kTebStackBase = 0x08, kTebStackLimit = 0x10, kTebSelf = 0x30, kTebPid = 0x40, kTebTid = 0x48,
                 kTebTlsPtr = 0x58, kTebPeb = 0x60, kTebLastError = 0x68;
// Where the 128-entry static TLS array (what kTebTlsPtr points at) sits in the TEB, ending where the stand-in PEB starts (0x1c00).
constexpr size_t kTebTlsArray = 0x1800;
// Where TlsAlloc's 64 slots (the TEB's TlsSlots[64] on Windows) sit: 0x1480..0x1680, a range nothing else here uses.
constexpr size_t kTebTlsSlots = 0x1480, kTebTlsSlotCount = 64;
// Where the entry of every Win64->SysV thunk stores the return address of its caller (the DLL code that called the shim);
// 0x1700 is unused (TlsSlots end at 0x1680, the TLS array starts at 0x1800).
constexpr size_t kTebCaller = 0x1700;
// The return address the current shim was called from, taken (read and cleared) from the TEB. Call it first in a shim that
// needs to know which DLL called, before anything else can run DLL code or change %gs. 0: none (the thread has no TEB of
// its own, or the shim was not reached through a thunk): the caller is unknown and must be treated as untrusted.
uint64_t take_caller();

// A private, read-only page that stands in for the game exe's PE header (what GetModuleHandleW(NULL) and
// PEB.ImageBaseAddress return). Mapped once. TimeDateStamp 0 matches no real build.
uint64_t fake_main_image();

void set_last_error(uint32_t e);
uint32_t get_last_error();

// Calls a Windows-ABI function with n integer/pointer arguments (n <= 16); sets up the thread's TEB first. Returns rax
// (0 when the TEB could not be set up).
uint64_t win_call(const void* fn, const uint64_t* args, size_t n);
template <typename T>
inline uint64_t win_arg(T v) {
    if constexpr (std::is_pointer<T>::value) return reinterpret_cast<uint64_t>(v);
    else return static_cast<uint64_t>(v);
}
template <typename... A>
inline uint64_t win_callv(const void* fn, A... a) {
    uint64_t v[sizeof...(A) + 1] = {win_arg(a)..., 0};
    return win_call(fn, v, sizeof...(A));
}

// A Windows-ABI entry that calls the SysV function fn (up to 8 integer or pointer arguments, integer or pointer
// return). Keeps rsi, rdi and xmm6-15 for the Windows caller and the stack 16-byte aligned for fn. nullptr when the
// thunk pool is full. Never freed.
void* make_win_thunk(const void* fn);
// The same for a function whose arguments are all float or double (xmm0-3): they reach fn untouched and its xmm0 result goes
// back untouched (a callee-saved xmm6-15 the DLL set survives, as in make_win_thunk).
void* make_win_thunk_float(const void* fn);
// A SysV entry that calls the Windows-ABI function winFn with up to four integer or pointer arguments, after setting
// up the calling thread's TEB. Float arguments are not carried. nullptr when the pool is full.
void* make_sysv_thunk(const void* winFn);
// How many more thunks the pool holds (maps the pool first if it is not there yet; 0 with thunk_failure() set when it
// cannot be). Under 2 it also sets thunk_failure() to the "pool is full" text, for a caller that needs two thunks.
// Lets a caller that must make thunks after an act it cannot undo check the room before the act.
size_t thunk_room();
// Why the last make_win_thunk / make_sysv_thunk of this thread returned nullptr: "out of call bridges (the thunk pool is
// full)", or "call bridges unavailable (could not map the thunk pool: <errno text>)" when the pool could not be made.
const char* thunk_failure();

}  // namespace pe

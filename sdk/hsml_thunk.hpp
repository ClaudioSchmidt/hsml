// HSML: where a game import thunk leads in this build of the game. Header only, C++17, no state.
//
// On the Switch a call into the SDK module (nn::hid::GetNpadStates, ...) goes through a thunk in main
// (adrp x16 / ldr x17, [x16] / br x17). The recompilers keep that thunk as f_<thunk> and resolve its target when they
// build the exe: its host code puts the target's guest address in a register and ends in a jmp to the target's host
// function. main's thunks stay where they are, but the SDK functions behind them move when a build is made from
// another exefs (another subsdk, an exefs mod: seen on Longshot 4.x builds made by players' launchers, 2026-12, where
// f_8566b410 and three more were "not in this build" and f_8566ad20 was another function). Asking the thunk finds
// them in every build.
//
// Two shapes are known (2026-12-09, one x64 function each):
//   Hookshot / Triforce:  mov eax, <slot>; mov [rcx+0x80], rax; add rax, <target - slot>; mov [rcx+0x88], rax; jmp f
//   Longshot:             ...; mov eax, <slot>; ...; mov eax, <target>; ...; jmp f
//   ReKarina (2.0.10):    movabs rax, <the import's slot>; ...: the target is read from the slot and looked up when
//                         the thunk runs (no jmp to a fixed function). main calls the thunk, so the thunk is hooked
// HsmlThunkTarget collects every value eax/rax takes from those two instructions and returns the one whose host function
// is the jmp's target, so a shape it misreads gives 0, never a wrong function.
#pragma once
#include <stdint.h>
#include <string.h>

// The guest address the thunk f_<thunk> leads to in this build; 0 when this build has no f_<thunk>, or its code is
// not a thunk this reads. hostOf: HsmlApi::HostOf.
inline uint64_t HsmlThunkTarget(uint64_t (*hostOf)(uint64_t), uint64_t thunk) {
    if (!hostOf) return 0;
    uint64_t h = hostOf(thunk);
    if (!h) return 0;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(h);
    uint64_t val[8]; int n = 0; uint64_t rax = 0;
    for (int i = 0; i < 96;) {
        uint8_t b = p[i];
        if (b == 0xb8) {                                        // mov eax, imm32 (zero-extends into rax)
            uint32_t v; memcpy(&v, p + i + 1, 4); rax = v;
            if (n < 8) val[n++] = rax;
            i += 5; continue;
        }
        if (b == 0x48 && p[i + 1] == 0x05) {                    // add rax, simm32
            int32_t v; memcpy(&v, p + i + 2, 4); rax += static_cast<uint64_t>(static_cast<int64_t>(v));
            if (n < 8) val[n++] = rax;
            i += 6; continue;
        }
        if (b == 0xe9) {                                        // jmp rel32: the thunk's end
            int32_t r; memcpy(&r, p + i + 1, 4);
            uint64_t to = h + static_cast<uint64_t>(i + 5) + static_cast<uint64_t>(static_cast<int64_t>(r));
            for (int k = n; k-- > 0;) if (val[k] && hostOf(val[k]) == to) return val[k];
            return 0;
        }
        if (b == 0xc3 || b == 0xcc || b == 0xe8) return 0;     // ret, padding, call: not a thunk
        i++;
    }
    return 0;
}

// For a function that sits behind a thunk: the address to hook in this build.
//   - the thunk is there and leads somewhere: that address (`moved` set when it is not `known`);
//   - the thunk is there and looks its target up when it runs (ReKarina): the thunk itself (`onThunk` set);
//   - the thunk is there but this can't read it: 0 (don't guess: `known` may be another function in this build);
//   - no such thunk in this build (another port, a .map without it): `known` when this build has it, else 0.
inline uint64_t HsmlBehindThunk(uint64_t (*hostOf)(uint64_t), uint64_t thunk, uint64_t known, bool* moved = nullptr,
                                bool* onThunk = nullptr) {
    if (moved) *moved = false;
    if (onThunk) *onThunk = false;
    if (!hostOf) return 0;
    if (uint64_t h = hostOf(thunk)) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(h);
        // movabs rax, imm64: ReKarina's shape. jmp rel32 first: a thunk HSML hooked already (the menu hooks the pad reads
        // thunks before the mods load); the usual ports' thunks are never hooked (their callers skip them), start otherwise
        if ((p[0] == 0x48 && p[1] == 0xb8) || p[0] == 0xe9) {
            if (onThunk) *onThunk = true;
            return thunk;
        }
        uint64_t g = HsmlThunkTarget(hostOf, thunk);
        if (g && moved) *moved = g != known;
        return g;
    }
    return hostOf(known) ? known : 0;
}

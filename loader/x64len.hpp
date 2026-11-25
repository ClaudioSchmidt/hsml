// x86-64 instruction length decoder and relocator for HSML's detours (header only; core.cpp and the offline test).
// Decodes what compilers put at a function start: legacy prefixes, REX, the 1-byte, 0F, 0F38 and 0F3A maps, VEX and
// EVEX, ModRM / SIB / displacements and immediates. Instructions that depend on where they sit are relocated when moved
// into a trampoline: rip-relative memory operands, call rel32, jmp rel8/rel32 and jcc rel8/rel32 (rel8 forms widened
// to rel32). Refused: loop / jrcxz (rel8 only), and a function that ends (ret, int3, ud2) before 5 bytes.
#pragma once
#include <cstdint>
#include <cstring>

namespace x64 {

enum Rel : uint8_t { REL_NONE, REL_JMP8, REL_JCC8, REL_JMP32, REL_CALL32, REL_JCC32, REL_LOOP8 };

struct Insn {
    int len = 0;          // 0: not decoded
    int ripDisp = -1;     // offset of a rip-relative disp32, -1 if none
    Rel rel = REL_NONE;
    int relOff = 0;       // offset of the branch displacement
    uint8_t cc = 0;       // jcc condition (low nibble)
    bool ends = false;    // ret / int3 / ud2 / jmp: nothing after it belongs to this path
};

// modrm at p[0]; adds its length (modrm + sib + disp) to n; rip-relative disp offset (relative to the modrm byte) in rip
inline int ModRM(const uint8_t* p, int* rip) {
    uint8_t m = p[0], mod = m >> 6, rm = m & 7;
    int n = 1;
    if (mod == 3) return n;
    if (rm == 4) {   // SIB
        uint8_t base = p[1] & 7;
        n++;
        if (mod == 0 && base == 5) return n + 4;
    } else if (mod == 0 && rm == 5) { *rip = n; return n + 4; }
    return n + (mod == 1 ? 1 : mod == 2 ? 4 : 0);
}

inline Insn Decode(const uint8_t* p) {
    Insn r;
    int i = 0, opsz16 = 0, adsz32 = 0;
    bool rexW = false;
    for (;; i++) {   // legacy prefixes
        uint8_t b = p[i];
        if (b == 0x66) opsz16 = 1;
        else if (b == 0x67) adsz32 = 1;
        else if (b == 0xf0 || b == 0xf2 || b == 0xf3 || b == 0x2e || b == 0x36 || b == 0x3e || b == 0x26 || b == 0x64 || b == 0x65) {}
        else break;
        if (i > 14) return r;
    }
    if ((p[i] & 0xf0) == 0x40) { rexW = p[i] & 8; i++; }
    uint8_t op = p[i++];
    int rip = -1, imm = 0;
    auto withModRM = [&](int immLen) {
        int at = i;
        i += ModRM(p + i, &rip);
        if (rip >= 0) rip += at;
        imm = immLen;
    };
    int imm32 = opsz16 ? 2 : 4;
    (void)adsz32;
    if (op == 0xc4 || op == 0xc5 || op == 0x62) {   // VEX3 / VEX2 / EVEX (always these in 64-bit mode)
        int map;
        if (op == 0xc5) { map = 1; i += 1; }
        else if (op == 0xc4) { map = p[i] & 0x1f; i += 2; }
        else { map = p[i] & 0x07; i += 3; }
        uint8_t o = p[i++];
        if (map == 1 && o == 0x77) { r.len = i; return r; }   // vzeroupper / vzeroall
        withModRM(map == 3 ? 1 : (map == 1 && ((o >= 0x70 && o <= 0x73) || o == 0xc2 || o == 0xc4 || o == 0xc5 || o == 0xc6)) ? 1 : 0);
    } else if (op == 0x0f) {
        uint8_t o = p[i++];
        if (o == 0x38) { i++; withModRM(0); }
        else if (o == 0x3a) { i++; withModRM(1); }
        else if (o >= 0x80 && o <= 0x8f) { r.rel = REL_JCC32; r.cc = o & 0xf; r.relOff = i; i += 4; }
        else if (o == 0x0b) { r.ends = true; }   // ud2
        else if (o == 0x05 || o == 0x06 || o == 0x07 || o == 0x08 || o == 0x09 || o == 0x0e || (o >= 0x30 && o <= 0x37) ||
                 o == 0x77 || o == 0xa0 || o == 0xa1 || o == 0xa2 || o == 0xa8 || o == 0xa9 || o == 0xaa || (o >= 0xc8 && o <= 0xcf)) {}
        else if ((o >= 0x70 && o <= 0x73) || o == 0xa4 || o == 0xac || o == 0xba || o == 0xc2 || o == 0xc4 || o == 0xc5 || o == 0xc6 || o == 0x0f)
            withModRM(1);
        else withModRM(0);
    } else if (op < 0x40) {
        uint8_t lo = op & 7;
        if (op == 0x26 || op == 0x2e || op == 0x36 || op == 0x3e) return r;   // (prefixes, handled above)
        if (lo <= 3) withModRM(0);
        else if (lo == 4) imm = 1;
        else if (lo == 5) imm = imm32;
        else return r;   // push/pop seg, daa, ...: invalid in 64-bit mode
    } else if (op >= 0x50 && op <= 0x5f) {}
    else if (op == 0x63) withModRM(0);
    else if (op == 0x68) imm = imm32;
    else if (op == 0x69) withModRM(imm32);
    else if (op == 0x6a) imm = 1;
    else if (op == 0x6b) withModRM(1);
    else if (op >= 0x6c && op <= 0x6f) {}
    else if (op >= 0x70 && op <= 0x7f) { r.rel = REL_JCC8; r.cc = op & 0xf; r.relOff = i; i += 1; }
    else if (op == 0x80 || op == 0x83 || op == 0xc0 || op == 0xc1 || op == 0xc6) withModRM(1);
    else if (op == 0x81 || op == 0xc7) withModRM(imm32);
    else if (op >= 0x84 && op <= 0x8f) withModRM(0);
    else if (op >= 0x90 && op <= 0x9f && op != 0x9a) {}
    else if (op >= 0xa0 && op <= 0xa3) imm = adsz32 ? 4 : 8;
    else if ((op >= 0xa4 && op <= 0xa7) || (op >= 0xaa && op <= 0xaf)) {}
    else if (op == 0xa8) imm = 1;
    else if (op == 0xa9) imm = imm32;
    else if (op >= 0xb0 && op <= 0xb7) imm = 1;
    else if (op >= 0xb8 && op <= 0xbf) imm = rexW ? 8 : imm32;
    else if (op == 0xc2) { imm = 2; r.ends = true; }
    else if (op == 0xc3) r.ends = true;
    else if (op == 0xc8) imm = 3;
    else if (op == 0xc9) {}
    else if (op == 0xcc) r.ends = true;
    else if (op == 0xcd) imm = 1;
    else if ((op >= 0xd0 && op <= 0xd3) || (op >= 0xd8 && op <= 0xdf)) withModRM(0);
    else if (op >= 0xe0 && op <= 0xe3) { r.rel = REL_LOOP8; r.relOff = i; i += 1; }
    else if (op >= 0xe4 && op <= 0xe7) imm = 1;
    else if (op == 0xe8) { r.rel = REL_CALL32; r.relOff = i; i += 4; }
    else if (op == 0xe9) { r.rel = REL_JMP32; r.relOff = i; i += 4; r.ends = true; }
    else if (op == 0xeb) { r.rel = REL_JMP8; r.relOff = i; i += 1; r.ends = true; }
    else if (op >= 0xec && op <= 0xef) {}
    else if (op == 0xf4 || op == 0xf5 || (op >= 0xf8 && op <= 0xfd)) {}
    else if (op == 0xf6 || op == 0xf7) {
        uint8_t reg = (p[i] >> 3) & 7;
        withModRM(reg <= 1 ? (op == 0xf6 ? 1 : imm32) : 0);
    }
    else if (op == 0xfe || op == 0xff) {
        uint8_t reg = (p[i] >> 3) & 7;
        withModRM(0);
        if (op == 0xff && (reg == 4 || reg == 5)) r.ends = true;   // jmp [mem] / jmp far
    }
    else return r;
    i += imm;
    if (i > 15) return r;
    r.len = i;
    r.ripDisp = rip;
    return r;
}

// What moving the first >= `need` bytes of `fn` into a trampoline takes. ok = false with why set when it can't.
struct Plan {
    bool ok = false;
    int len = 0;          // bytes stolen (whole instructions)
    int outLen = 0;       // bytes the relocated copy takes (rel8 branches widen)
    const char* why = "";
    uint8_t badByte = 0; int badAt = 0;
    int n = 0; Insn ins[8];
};

inline Plan PlanSteal(const uint8_t* fn, int need = 5) {
    Plan pl;
    while (pl.len < need) {
        if (pl.n == 8) { pl.why = "too many instructions"; return pl; }
        Insn in = Decode(fn + pl.len);
        if (!in.len) { pl.why = "unknown instruction"; pl.badByte = fn[pl.len]; pl.badAt = pl.len; return pl; }
        if (in.rel == REL_LOOP8) { pl.why = "loop / jrcxz in the first bytes"; pl.badByte = fn[pl.len]; pl.badAt = pl.len; return pl; }
        pl.ins[pl.n++] = in;
        pl.outLen += in.rel == REL_JMP8 ? 5 : in.rel == REL_JCC8 ? 6 : in.len;
        pl.len += in.len;
        if (in.ends && pl.len < need) { pl.why = "function shorter than 5 bytes"; pl.badAt = pl.len; return pl; }
    }
    // a branch in the stolen bytes back into them can't be moved
    int at = 0;
    for (int k = 0; k < pl.n; k++) {
        const Insn& in = pl.ins[k];
        if (in.rel != REL_NONE) {
            int64_t d = (in.rel == REL_JMP8 || in.rel == REL_JCC8) ? static_cast<int8_t>(fn[at + in.relOff])
                                                                    : static_cast<int64_t>(*reinterpret_cast<const int32_t*>(fn + at + in.relOff));
            int64_t t = at + in.len + d;
            if (t > 0 && t < pl.len) { pl.why = "branch into the first bytes"; pl.badAt = at; return pl; }
        }
        at += in.len;
    }
    pl.ok = true;
    return pl;
}

// write the relocated copy of fn's stolen bytes to `out` (which will run at address `out`); false if a target is out
// of rel32 reach from there
inline bool Relocate(const Plan& pl, const uint8_t* fn, uint8_t* out) {
    int at = 0, o = 0;
    auto fits = [](int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; };
    for (int k = 0; k < pl.n; k++) {
        const Insn& in = pl.ins[k];
        const uint8_t* src = fn + at;
        uint64_t srcEnd = reinterpret_cast<uint64_t>(src) + in.len;
        if (in.rel == REL_JMP8 || in.rel == REL_JCC8) {
            uint64_t t = srcEnd + static_cast<int8_t>(src[in.relOff]);
            int nl = in.rel == REL_JMP8 ? 5 : 6;
            int64_t d = static_cast<int64_t>(t) - static_cast<int64_t>(reinterpret_cast<uint64_t>(out + o) + nl);
            if (!fits(d)) return false;
            if (in.rel == REL_JMP8) out[o] = 0xe9; else { out[o] = 0x0f; out[o + 1] = static_cast<uint8_t>(0x80 | in.cc); }
            int32_t d32 = static_cast<int32_t>(d); memcpy(out + o + nl - 4, &d32, 4);
            o += nl;
        } else {
            memcpy(out + o, src, in.len);
            int fix = in.rel != REL_NONE ? in.relOff : in.ripDisp;
            if (fix >= 0 && (in.rel != REL_NONE || in.ripDisp >= 0)) {
                int32_t old; memcpy(&old, src + fix, 4);
                uint64_t t = srcEnd + old;
                int64_t d = static_cast<int64_t>(t) - static_cast<int64_t>(reinterpret_cast<uint64_t>(out + o) + in.len);
                if (!fits(d)) return false;
                int32_t d32 = static_cast<int32_t>(d); memcpy(out + o + fix, &d32, 4);
            }
            o += in.len;
        }
        at += in.len;
    }
    return true;
}

}  // namespace x64

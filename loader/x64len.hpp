// x86-64 instruction length decoder and relocator for HSML's detours (header only; core.cpp and the offline test).
// Decodes what compilers put at a function start: legacy prefixes, REX, the 1-byte, 0F, 0F38 and 0F3A maps, VEX and
// EVEX, ModRM / SIB / displacements and immediates. Instructions that depend on where they sit are relocated when moved
// into a trampoline: rip-relative memory operands, call rel32, jmp rel8/rel32, jcc rel8/rel32 (rel8 forms widened
// to rel32) and xbegin rel32. A jmp / jcc in the moved bytes back to the function's first byte goes to the trampoline's
// first byte (the loop stays in the moved copy instead of running the detour again). Refused: loop / jrcxz (rel8 only),
// a 66-prefixed (16-bit) branch, a rip-relative operand with the 67 prefix (32-bit address: the result is cut to 32
// bits, which a move would change), and a function that ends (ret, int3, ud2) before 5 bytes.
#pragma once
#include <cstdint>
#include <cstring>

namespace x64 {

enum Rel : uint8_t { REL_NONE, REL_JMP8, REL_JCC8, REL_JMP32, REL_CALL32, REL_JCC32, REL_LOOP8, REL_XBEGIN32, REL_16 };

struct Insn {
    int len = 0;          // 0: not decoded
    int ripDisp = -1;     // offset of a rip-relative disp32, -1 if none
    Rel rel = REL_NONE;
    int relOff = 0;       // offset of the branch displacement
    uint8_t cc = 0;       // jcc condition (low nibble)
    bool ends = false;    // ret / int3 / ud2 / jmp: nothing after it belongs to this path
    bool addr32 = false;  // 67 prefix: a rip-relative operand is then eip-relative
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
    int imm32 = opsz16 && !rexW ? 2 : 4;   // REX.W wins over 66: the immediate stays 32 bits
    r.addr32 = adsz32;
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
        else if (o >= 0x80 && o <= 0x8f) { r.rel = opsz16 ? REL_16 : REL_JCC32; r.cc = o & 0xf; r.relOff = i; i += 4; }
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
    else if (op == 0xc7 && p[i] == 0xf8) {   // xbegin: its abort address is relative
        if (opsz16) { r.rel = REL_16; r.relOff = i + 1; i += 3; }
        else { r.rel = REL_XBEGIN32; r.relOff = i + 1; i += 5; }
    }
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
    else if (op == 0xe8) { r.rel = opsz16 ? REL_16 : REL_CALL32; r.relOff = i; i += 4; }   // (66: rel16 on AMD, ignored on Intel)
    else if (op == 0xe9) { r.rel = opsz16 ? REL_16 : REL_JMP32; r.relOff = i; i += 4; r.ends = true; }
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
        if (pl.n == 8) { pl.why = "too many instructions"; pl.badByte = fn[pl.len]; pl.badAt = pl.len; return pl; }
        Insn in = Decode(fn + pl.len);
        auto bad = [&](const char* why) { pl.why = why; pl.badByte = fn[pl.len]; pl.badAt = pl.len; return pl; };
        if (!in.len) return bad("unknown instruction");
        if (in.rel == REL_LOOP8) return bad("loop / jrcxz in the first bytes");
        if (in.rel == REL_16) return bad("16-bit (66-prefixed) branch in the first bytes");
        if (in.addr32 && in.ripDisp >= 0) return bad("32-bit address (67) rip-relative operand in the first bytes");
        if (in.ends && pl.len + in.len < need) return bad("function shorter than 5 bytes");   // (the byte: what ends it)
        pl.ins[pl.n++] = in;
        pl.outLen += in.rel == REL_JMP8 ? 5 : in.rel == REL_JCC8 ? 6 : in.len;
        pl.len += in.len;
    }
    // a branch in the stolen bytes into them can't be moved, except a jmp / jcc to +0 (Relocate sends it to the
    // trampoline's start). A call to +0 stays a call of the function, detour included, as before the hook
    int at = 0;
    for (int k = 0; k < pl.n; k++) {
        const Insn& in = pl.ins[k];
        if (in.rel != REL_NONE) {
            int64_t d = (in.rel == REL_JMP8 || in.rel == REL_JCC8) ? static_cast<int8_t>(fn[at + in.relOff])
                                                                    : static_cast<int64_t>(*reinterpret_cast<const int32_t*>(fn + at + in.relOff));
            int64_t t = at + in.len + d;
            if ((t > 0 && t < pl.len) || (t == 0 && in.rel == REL_XBEGIN32)) { pl.why = "branch into the first bytes"; pl.badByte = fn[at]; pl.badAt = at; return pl; }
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
    // a jmp / jcc back to the function's first byte: to the copy's first byte, so a loop there stays in the copy
    auto dest = [&](uint64_t t, Rel rel) {
        bool jump = rel == REL_JMP8 || rel == REL_JCC8 || rel == REL_JMP32 || rel == REL_JCC32;
        return jump && t == reinterpret_cast<uint64_t>(fn) ? reinterpret_cast<uint64_t>(out) : t;
    };
    for (int k = 0; k < pl.n; k++) {
        const Insn& in = pl.ins[k];
        const uint8_t* src = fn + at;
        uint64_t srcEnd = reinterpret_cast<uint64_t>(src) + in.len;
        if (in.rel == REL_JMP8 || in.rel == REL_JCC8) {
            uint64_t t = dest(srcEnd + static_cast<int8_t>(src[in.relOff]), in.rel);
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
                uint64_t t = dest(srcEnd + old, in.rel);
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

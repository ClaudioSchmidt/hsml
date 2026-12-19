// See unwind.hpp. Written from Microsoft's documentation of the x64 exception-handling data and the Rtl* functions.
#include "unwind.hpp"

#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "shims.hpp"
#include "winabi.hpp"

namespace pe {
namespace {

constexpr int kMaxImages = 64;
constexpr size_t kMaxSecs = 96;
constexpr uint32_t kMaxFuncs = 1u << 18;   // .pdata entries per image
constexpr unsigned kMaxFrames = 10000;     // frames of one walk
constexpr unsigned kMaxChain = 32;         // chained unwind infos of one function

const char* const kOutside = "no handler accepted it: the call chain leaves the DLL images";

// ---- Win64 CONTEXT / EXCEPTION_RECORD / DISPATCHER_CONTEXT ----
struct alignas(16) Ctx {
    uint64_t home[6];
    uint32_t flags, mxcsr;
    uint16_t seg[6];
    uint32_t eflags;
    uint64_t dr[6];
    uint64_t gpr[16];   // rax rcx rdx rbx rsp rbp rsi rdi r8-r15: the unwind register numbers
    uint64_t rip;
    uint8_t flt[0x200]; // XMM_SAVE_AREA32; xmm0-15 at +0xa0
    uint8_t vec[0x1a0];
    uint64_t dbg[6];
};
static_assert(sizeof(Ctx) == 0x4d0, "CONTEXT");
static_assert(offsetof(Ctx, gpr) == 0x78 && offsetof(Ctx, rip) == 0xf8 && offsetof(Ctx, flt) == 0x100, "CONTEXT");
static_assert(offsetof(Ctx, mxcsr) == 0x34 && offsetof(Ctx, eflags) == 0x44, "CONTEXT");
constexpr size_t kXmm = 0xa0;   // xmm0 within flt

struct Exc {
    uint32_t code, flags;
    uint64_t chain, addr;
    uint32_t nparams, pad;
    uint64_t info[15];
};
static_assert(sizeof(Exc) == 0x98, "EXCEPTION_RECORD");

struct DC {
    uint64_t controlPc, imageBase, functionEntry, establisher, targetIp, context, handler, handlerData, history;
    uint32_t scopeIndex, pad;
};
static_assert(sizeof(DC) == 0x50, "DISPATCHER_CONTEXT");

constexpr uint32_t kNoncontinuable = 1, kUnwinding = 2, kTargetUnwind = 0x20;
constexpr uint32_t kStatusNoncontinuable = 0xC0000025, kStatusUnwind = 0xC0000027;

// ---- the registry of loaded DLL images ----
struct Sec { uint32_t va; uint64_t dataEnd, codeEnd; bool exec; };
struct Img {
    std::atomic<bool> ok{false};   // written last on publish: a reader that sees it sees the rest
    uint8_t* base = nullptr;
    uint64_t size = 0;
    size_t ns = 0;
    Sec secs[kMaxSecs];
    uint32_t pdRva = 0, pdCount = 0;
    const char* bad = nullptr;     // why this image's function table cannot be used (a string literal)
    char path[512] = {0};
};
Img g_img[kMaxImages];

const Img* find_img(uint64_t a) {
    for (const Img& im : g_img)
        if (im.ok.load(std::memory_order_acquire) && a >= (uint64_t)im.base && a - (uint64_t)im.base < im.size) return &im;
    return nullptr;
}

// the section holding [rva, rva+n) (its mapped extent)
const Sec* sec_of(const Img& im, uint64_t rva, uint64_t n) {
    for (size_t i = 0; i < im.ns; i++) {
        const Sec& s = im.secs[i];
        if (rva >= s.va && rva < s.dataEnd && n <= s.dataEnd - rva) return &s;
    }
    return nullptr;
}
bool in_code(const Img& im, uint64_t rva) {
    for (size_t i = 0; i < im.ns; i++)
        if (im.secs[i].exec && rva >= im.secs[i].va && rva < im.secs[i].codeEnd) return true;
    return false;
}
bool rd(const Img& im, uint64_t rva, uint64_t n, void* out) {
    if (!sec_of(im, rva, n)) return false;
    memcpy(out, im.base + rva, n);
    return true;
}

// ---- reading the stack (only the current thread's, inside its TEB bounds) ----
const char* const kStack = "unwind data points outside the stack";
const char* rd_stack(uint64_t a, void* out, uint64_t n) {
    const uint8_t* t = teb_current();
    uint64_t base = 0, lim = 0;
    if (t) { memcpy(&base, t + 0x08, 8); memcpy(&lim, t + 0x10, 8); }
    if (base && lim) { if (a < lim || n > base || a > base - n) return kStack; }
    else if (a < 0x10000 || a > UINT64_MAX - n) return kStack;
    memcpy(out, reinterpret_cast<const void*>(a), n);
    return nullptr;
}
const char* pop64(Ctx& c, uint64_t& v) {
    if (const char* w = rd_stack(c.gpr[4], &v, 8)) return w;
    c.gpr[4] += 8;
    return nullptr;
}

// ---- unwind info ----
struct Info {
    uint8_t flags, prolog, cnt, freg, foff;
    uint8_t codes[510];
    uint64_t extra;   // RVA of what follows the (even-rounded) codes
};
const char* read_info(const Img& im, uint64_t rva, Info& f) {
    if (rva & 3) return "unwind info is misaligned";
    uint8_t h[4];
    if (!rd(im, rva, 4, h)) return "unwind info points outside the image";
    if ((h[0] & 7) != 1) return "unsupported unwind info version";
    f.flags = h[0] >> 3; f.prolog = h[1]; f.cnt = h[2]; f.freg = h[3] & 15; f.foff = h[3] >> 4;
    if (f.cnt && !rd(im, rva + 4, 2u * f.cnt, f.codes)) return "unwind code count runs past the end of its section";
    f.extra = rva + 4 + 2u * ((f.cnt + 1u) & ~1u);
    return nullptr;
}

struct Step { uint64_t establisher = 0, handler = 0, handlerData = 0; };

// Epilogue detection (Microsoft's documented forms): [add rsp,imm | lea rsp,[reg+disp]] pop* (ret | jmp out). found: the
// context was advanced past the whole frame.
const char* epilogue(Ctx& c, const Img& im, uint64_t pc, uint64_t fnBegin, uint64_t fnEnd, bool& found) {
    found = false;
    uint64_t rva = pc - (uint64_t)im.base;
    auto B = [&](size_t k) -> int { return rva + k < fnEnd ? im.base[rva + k] : -1; };
    Ctx t = c;
    size_t k = 0;
    if (B(0) == 0x48 && B(1) == 0x83 && B(2) == 0xC4 && B(3) >= 0) { t.gpr[4] += (int64_t)(int8_t)B(3); k = 4; }
    else if (B(0) == 0x48 && B(1) == 0x81 && B(2) == 0xC4 && B(6) >= 0) {
        int32_t d; uint8_t q[4] = {(uint8_t)B(3), (uint8_t)B(4), (uint8_t)B(5), (uint8_t)B(6)}; memcpy(&d, q, 4);
        t.gpr[4] += (int64_t)d; k = 7;
    } else if ((B(0) == 0x48 || B(0) == 0x49) && B(1) == 0x8D && B(2) >= 0 && (B(2) & 7) != 4 && ((B(2) & 0xF8) == 0x60 || (B(2) & 0xF8) == 0xA0)) {
        int reg = (B(2) & 7) | ((B(0) & 1) << 3);
        int64_t d = 0;
        if ((B(2) & 0xF8) == 0x60) { if (B(3) < 0) return nullptr; d = (int8_t)B(3); k = 4; }
        else {
            if (B(6) < 0) return nullptr;
            int32_t d32; uint8_t q[4] = {(uint8_t)B(3), (uint8_t)B(4), (uint8_t)B(5), (uint8_t)B(6)}; memcpy(&d32, q, 4);
            d = d32; k = 7;
        }
        t.gpr[4] = t.gpr[reg] + d;
    }
    for (;;) {
        int b = B(k), reg = -1;
        if (b >= 0x58 && b <= 0x5F) { reg = b - 0x58; k += 1; }
        else if (b == 0x41 && B(k + 1) >= 0x58 && B(k + 1) <= 0x5F) { reg = B(k + 1) - 0x58 + 8; k += 2; }
        else break;
        if (reg == 4) return nullptr;
        uint64_t v;
        if (const char* w = pop64(t, v)) return w;
        t.gpr[reg] = v;
    }
    int b = B(k);
    bool done = false;
    if (b == 0xC3 || (b == 0xF3 && B(k + 1) == 0xC3)) done = true;
    else if (b == 0xFF && B(k + 1) == 0x25) done = true;
    else if (b == 0xFF && B(k + 1) >= 0xE0 && B(k + 1) <= 0xE7) done = true;
    else if ((b == 0x48 || b == 0x49) && B(k + 1) == 0xFF && B(k + 2) >= 0xE0 && B(k + 2) <= 0xE7) done = true;
    else if ((b == 0xE9 && B(k + 4) >= 0) || (b == 0xEB && B(k + 1) >= 0)) {
        int64_t d, len;
        if (b == 0xEB) { d = (int8_t)B(k + 1); len = 2; }
        else { int32_t d32; uint8_t q[4] = {(uint8_t)B(k + 1), (uint8_t)B(k + 2), (uint8_t)B(k + 3), (uint8_t)B(k + 4)}; memcpy(&d32, q, 4); d = d32; len = 5; }
        int64_t tgt = (int64_t)(rva + k) + len + d;
        done = tgt < (int64_t)fnBegin || tgt >= (int64_t)fnEnd;   // a jump out of the function is a tail call
    }
    if (!done) return nullptr;
    uint64_t ra;
    if (const char* w = pop64(t, ra)) return w;
    t.rip = ra;
    c = t;
    found = true;
    return nullptr;
}

// RtlVirtualUnwind: one frame. rfp: the RUNTIME_FUNCTION inside im, or null for a leaf (no unwind data). nullptr: ok.
const char* virt_unwind(Ctx& c, const Img* im, const uint8_t* rfp, uint64_t pc, uint32_t htype, Step& st) {
    st = Step{};
    uint64_t& rsp = c.gpr[4];
    if (!rfp) {
        st.establisher = rsp;
        uint64_t ra;
        if (const char* w = pop64(c, ra)) return w;
        c.rip = ra;
        return nullptr;
    }
    uint32_t b, e, u;
    memcpy(&b, rfp, 4); memcpy(&e, rfp + 4, 4); memcpy(&u, rfp + 8, 4);
    uint64_t pcRva = pc - (uint64_t)im->base;
    if (pc < (uint64_t)im->base || pcRva < b || pcRva >= e) return "the control address is outside its function entry";
    if (u & 1) return "indirect unwind data is not supported";
    uint64_t off = pcRva - b;
    Info inf;
    if (const char* w = read_info(*im, u, inf)) return w;
    const uint64_t origRsp = rsp;
    const bool inProlog = off < inf.prolog;
    if (!inProlog) {
        bool found;
        if (const char* w = epilogue(c, *im, pc, b, e, found)) return w;
        if (found) { st.establisher = origRsp; return nullptr; }
    }
    bool first = true, fpSet = false, mach = false;
    uint64_t fpEstab = 0;
    unsigned steps = 0;
    for (;;) {
        for (unsigned i = 0; i < inf.cnt;) {
            uint8_t co = inf.codes[2 * i], op = inf.codes[2 * i + 1] & 15, info = inf.codes[2 * i + 1] >> 4;
            unsigned n;
            switch (op) {
                case 0: case 2: case 3: n = 1; break;
                case 1: n = info == 0 ? 2 : info == 1 ? 3 : 0; break;
                case 4: case 8: n = 2; break;
                case 5: case 9: n = 3; break;
                case 10: n = info <= 1 ? 1 : 0; break;
                default: n = 0;
            }
            if (!n) return "invalid unwind code";
            if (i + n > inf.cnt) return "unwind code runs past its count";
            const uint8_t* s = &inf.codes[2 * i + 2];   // the operand slots
            bool apply = !(first && inProlog && co > off);
            i += n;
            if (!apply) continue;
            uint64_t v = 0;
            switch (op) {
                case 0:
                    if (info == 4) return "unwind code pushes rsp";
                    if (const char* w = pop64(c, v)) return w;
                    c.gpr[info] = v;
                    break;
                case 1: {
                    uint64_t sz;
                    if (info == 0) { uint16_t q; memcpy(&q, s, 2); sz = (uint64_t)q * 8; }
                    else { uint32_t q; memcpy(&q, s, 4); sz = q; }
                    if (sz > UINT64_MAX - rsp) return kStack;
                    rsp += sz;
                    break;
                }
                case 2: rsp += (uint64_t)info * 8 + 8; break;
                case 3:
                    if (!inf.freg || inf.freg == 4) return "unwind info has no usable frame register";
                    rsp = c.gpr[inf.freg] - (uint64_t)inf.foff * 16;
                    if (!fpSet) { fpSet = true; fpEstab = rsp; }
                    break;
                case 4: case 5: {
                    uint64_t o;
                    if (op == 4) { uint16_t q; memcpy(&q, s, 2); o = (uint64_t)q * 8; } else { uint32_t q; memcpy(&q, s, 4); o = q; }
                    if (info == 4) return "unwind code saves rsp";
                    if (o > UINT64_MAX - rsp) return kStack;
                    if (const char* w = rd_stack(rsp + o, &v, 8)) return w;
                    c.gpr[info] = v;
                    break;
                }
                case 8: case 9: {
                    uint64_t o;
                    if (op == 8) { uint16_t q; memcpy(&q, s, 2); o = (uint64_t)q * 16; } else { uint32_t q; memcpy(&q, s, 4); o = q; }
                    if (o > UINT64_MAX - rsp) return kStack;
                    if (const char* w = rd_stack(rsp + o, c.flt + kXmm + 16 * info, 16)) return w;
                    break;
                }
                case 10: {
                    if (info == 1) rsp += 8;   // the error code
                    uint64_t ip, sp;
                    if (const char* w = rd_stack(rsp, &ip, 8)) return w;
                    if (const char* w = rd_stack(rsp + 24, &sp, 8)) return w;
                    c.rip = ip; rsp = sp; mach = true;
                    break;
                }
            }
        }
        if (inf.flags & 4) {   // CHAININFO: a RUNTIME_FUNCTION follows
            uint32_t r[3];
            if (!rd(*im, inf.extra, 12, r)) return "chained function entry points outside the image";
            if (++steps > kMaxChain) return "chained unwind info is too long (a loop?)";
            if (r[0] >= r[1]) return "chained function entry is empty";
            if (r[2] & 1) return "indirect unwind data is not supported";
            if (const char* w = read_info(*im, r[2], inf)) return w;
            first = false;
            continue;
        }
        if (inf.flags & htype & 3) {
            uint32_t h;
            if (!rd(*im, inf.extra, 4, &h)) return "handler RVA points outside the image";
            if (!in_code(*im, h)) return "handler is not in the image's code";
            st.handler = (uint64_t)im->base + h;
            st.handlerData = (uint64_t)im->base + inf.extra + 4;
        }
        break;
    }
    st.establisher = fpSet ? fpEstab : rsp;
    if (!mach) {
        uint64_t ra;
        if (const char* w = pop64(c, ra)) return w;
        c.rip = ra;
    }
    return nullptr;
}

const uint8_t* find_rf(const Img& im, uint64_t rva) {
    const uint8_t* t = im.base + im.pdRva;
    size_t lo = 0, hi = im.pdCount;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        uint32_t b, e;
        memcpy(&b, t + 12 * mid, 4); memcpy(&e, t + 12 * mid + 4, 4);
        if (rva < b) hi = mid;
        else if (rva >= e) lo = mid + 1;
        else return t + 12 * mid;
    }
    return nullptr;
}

// ---- the end of an unhandled exception (Behaviour 3) ----
[[noreturn]] void fatal(uint32_t code, uint64_t addr, const char* why) {
    const Img* im = find_img(addr);
    char mod[96] = "hsml", dll[96] = "?";
    uint64_t off = addr;
    if (im) {
        off = addr - (uint64_t)im->base;
        // <...>/mods/<folder>/hsml/<dll>
        const char* p = im->path;
        const char* s1 = strrchr(p, '/');
        if (s1) {
            snprintf(dll, sizeof dll, "%s", s1 + 1);
            const char* s2 = s1; 
            while (s2 > p && s2[-1] != '/') s2--;
            if (s2 > p) {
                const char* s3 = s2 - 1;
                while (s3 > p && s3[-1] != '/') s3--;
                if (s3 > p) {
                    const char* s4 = s3 - 1;
                    while (s4 > p && s4[-1] != '/') s4--;
                    size_t n = (size_t)(s3 - 1 - s4);
                    if (n && n < sizeof mod) { memcpy(mod, s4, n); mod[n] = 0; }
                }
            }
        }
    }
    char line[800];
    snprintf(line, sizeof line, "%s: unhandled C++/SEH exception 0x%08x raised at %s+0x%llx; on Linux it cannot pass into HSML or the game (%s)",
             mod, code, dll, (unsigned long long)off, why);
    LogRaw(line);
    // end like a fault the crash guard did not catch: default action of SIGSEGV (not the guard's jump back into the loader)
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    for (int s : {SIGSEGV, SIGILL, SIGBUS, SIGFPE}) sigaction(s, &sa, nullptr);
    sigset_t all;
    sigemptyset(&all);
    sigaddset(&all, SIGSEGV);
    sigprocmask(SIG_UNBLOCK, &all, nullptr);
    raise(SIGSEGV);
    _exit(139);
}

// The handler calls running on this thread, in thread-local memory (never on the C stack: a stack frame that a longjmp
// left behind is overwritten by later calls, and what it held must never be read). One record per handler call:
//   anchor  the stack pointer of the call into the handler (rsp just before the call), and
//   ret     the address the call returns to, both measured by hsml_call_handler's own call instruction,
//   resume  the context the dispatch's walk goes on from when a nested walk (one started by the handler, through
//           RaiseException or RtlUnwindEx) reaches the end of its own frames: the context the dispatch was entered with (the
//           raise context, or the context of the RtlUnwindEx call). That is the real call chain beyond the handler's
//           dispatcher, as on Windows, so frames already unwound are still on it.
// The records are in order of strictly falling anchor (index 0 is the outermost). A record is live only when a frame walk
// reaches it: a walk that leaves the DLL images at stack pointer sp, address ip, goes on at the record with anchor == sp
// and ret == ip, which only a handler call that is really on the chain can have produced (see frame_walk). The nesting
// depth is the number of records a walk crosses, not a counter.
// A handler may leave by a jump (longjmp, RtlRestoreContext): that leaves records behind. They are dropped by every
// later push (all records at or below the new anchor are dead stack), by the end of a handler call, by RtlRestoreContext
// and by every fresh raise and unwind (records at or below the caller's stack pointer). A record left above all of those
// cannot be matched: a live handler call at its anchor would have dropped it. When the array is full the oldest (outermost)
// record is dropped: a walk through more than kRecs nested calls then ends at the ordinary "leaves the DLL images" reason,
// never in a wrong resume, and a raise never fails because the array holds old records.
constexpr unsigned kMaxNest = 64;   // dispatches inside handlers of dispatches
constexpr unsigned kRecs = 72;      // a few above kMaxNest
struct Rec { uint64_t anchor, ret; Ctx resume; };
struct Anchor { uint64_t sp, ret; };
struct Fill { Rec* slot; Anchor* loc; };
// The records are made at the thread's first push (about 90 KB: most threads never dispatch an exception) and given back by
// unwind_thread_exit() when a thread started by DLL code ends; the guard frees them for any other thread.
thread_local Rec* t_rec = nullptr;
thread_local unsigned t_nrec = 0;
struct RecGuard { ~RecGuard() { free(t_rec); t_rec = nullptr; t_nrec = 0; } };
thread_local RecGuard t_recGuard;
const char* const kNested = "exceptions raised inside handlers are nested more than 64 deep";

void prune(uint64_t sp) { while (t_nrec && t_rec[t_nrec - 1].anchor <= sp) t_nrec--; }

extern "C" {
__attribute__((visibility("hidden"))) void hsml_RtlCaptureContext();
__attribute__((visibility("hidden"))) void hsml_RtlRestoreContext();
__attribute__((visibility("hidden"))) void hsml_RaiseException();
__attribute__((visibility("hidden"))) void hsml_RtlUnwindEx();
__attribute__((visibility("hidden"))) void hsml_setjmp();
__attribute__((visibility("hidden"))) void hsml_longjmp();
__attribute__((visibility("hidden"))) [[noreturn]] void hsml_restore_ctx(const Ctx* c);
// Calls the Windows-ABI handler fn(rec, est, ctx, dc) and, right before the call, writes the call's rsp and return address
// to f->slot and f->loc. Returns eax.
__attribute__((visibility("hidden"))) uint32_t hsml_call_handler(const void* fn, void* rec, uint64_t est, void* ctx, void* dc, Fill* f);
__attribute__((visibility("hidden"), used)) [[noreturn]] void hsml_restore_c(const Ctx* c);
__attribute__((visibility("hidden"), used)) void hsml_longjmp_prune(uint64_t sp);
__attribute__((visibility("hidden"), used)) void hsml_longjmp_prune(uint64_t sp) { prune(sp); }   // the dispatches whose handlers ran below the target's stack are over

void hsml_raise_c(const Ctx* ctx, uint64_t code, uint64_t flags, uint64_t nargs, const uint64_t* args);
__attribute__((visibility("hidden"), used)) [[noreturn]] void hsml_unwind_c(const Ctx* ctx, uint64_t target, uint64_t ip, Exc* rec, uint64_t ret);
}

}  // namespace

// ---- registry ----
void unwind_publish(int slot, const Mapped& m, const char* path) {
    if (slot < 0 || slot >= kMaxImages || m.secs.size() > kMaxSecs) return;
    Img& im = g_img[slot];
    im.ok.store(false, std::memory_order_release);
    im.base = m.base; im.size = m.size; im.ns = m.secs.size(); im.bad = nullptr; im.pdRva = 0; im.pdCount = 0;
    snprintf(im.path, sizeof im.path, "%s", path);
    for (size_t i = 0; i < im.ns; i++) {
        const Section& sc = m.secs[i];
        uint64_t de = (uint64_t)sc.va + sc.extent, ce = (uint64_t)sc.va + (sc.vsize ? sc.vsize : sc.rawSize);
        if (de > m.size) de = m.size;
        if (ce > de) ce = de;
        im.secs[i] = Sec{sc.va, de, ce, (sc.chars & 0x20000000u) != 0};
    }
    uint32_t r = m.dirRva[3], sz = m.dirSize[3];
    if (r || sz) {
        if (sz % 12 || (r & 3) || sz / 12 > kMaxFuncs) im.bad = "the exception directory is malformed";
        else if (!sec_of(im, r, sz)) im.bad = "the exception directory is outside the image";
        else {
            uint32_t n = sz / 12, prevEnd = 0;
            for (uint32_t i = 0; i < n && !im.bad; i++) {
                uint32_t f[3];
                memcpy(f, im.base + r + 12ull * i, 12);
                bool inCode = false;
                for (size_t k = 0; k < im.ns; k++)
                    if (im.secs[k].exec && f[0] >= im.secs[k].va && f[1] <= im.secs[k].codeEnd) inCode = true;
                if (f[0] >= f[1] || !inCode) im.bad = "a function table entry is empty or outside the code";
                else if (f[2] & 3) im.bad = "a function table entry has indirect or misaligned unwind data";
                else if (!sec_of(im, f[2], 4)) im.bad = "a function table entry's unwind data is outside the image";
                else if (f[0] < prevEnd) im.bad = "function table entries overlap or are not sorted";
                prevEnd = f[1];
            }
            if (!im.bad) { im.pdRva = r; im.pdCount = n; }
        }
    }
    im.ok.store(true, std::memory_order_release);
}

void unwind_withdraw(int slot) {
    if (slot >= 0 && slot < kMaxImages) g_img[slot].ok.store(false, std::memory_order_release);
}

bool unwind_lookup(uint64_t pc, uint64_t* imageBase, uint64_t* rf) {
    const Img* im = find_img(pc);
    if (!im) return false;
    const uint8_t* e = im->bad ? nullptr : find_rf(*im, pc - (uint64_t)im->base);
    if (!e) return false;   // no function entry here (data, a gap, bad .pdata): the caller answers NULL with a zero image base
    if (imageBase) *imageBase = (uint64_t)im->base;
    *rf = (uint64_t)e;
    return true;
}

void* unwind_raw(const char* n) {
    if (!strcmp(n, "RtlCaptureContext")) return reinterpret_cast<void*>(&hsml_RtlCaptureContext);
    if (!strcmp(n, "RtlRestoreContext")) return reinterpret_cast<void*>(&hsml_RtlRestoreContext);
    if (!strcmp(n, "RaiseException")) return reinterpret_cast<void*>(&hsml_RaiseException);
    if (!strcmp(n, "RtlUnwindEx")) return reinterpret_cast<void*>(&hsml_RtlUnwindEx);
    return nullptr;
}

// setjmp/longjmp as the CRT imports them (mingw g++: __intrinsic_setjmpex; clang: __intrinsic_setjmp; std::thread uses them). Raw entries: they must
// keep and restore rsi, rdi and xmm6-15 exactly, which a thunk to the System V ABI does not.
void* setjmp_raw(const char* n) {
    if (!strcmp(n, "__intrinsic_setjmpex") || !strcmp(n, "__intrinsic_setjmp")) return reinterpret_cast<void*>(&hsml_setjmp);
    if (!strcmp(n, "longjmp")) return reinterpret_cast<void*>(&hsml_longjmp);
    return nullptr;
}

uint64_t sh_rtl_virtual_unwind(uint64_t htype, uint64_t imageBase, uint64_t pc, uint64_t rfp, uint64_t ctx, uint64_t hdata,
                               uint64_t estab, uint64_t ptrs) {
    if (ptrs) fatal(0, pc, "RtlVirtualUnwind: ContextPointers are not supported");
    if (!ctx) fatal(0, pc, "RtlVirtualUnwind: no context");
    const Img* im = nullptr;
    if (rfp) {
        im = find_img(imageBase);
        if (!im || (uint64_t)im->base != imageBase) fatal(0, pc, "RtlVirtualUnwind: not a loaded DLL image");
        if (im->bad) fatal(0, pc, im->bad);
        uint64_t t = (uint64_t)im->base + im->pdRva;
        if (rfp < t || rfp - t >= 12ull * im->pdCount || (rfp - t) % 12) fatal(0, pc, "RtlVirtualUnwind: not an entry of the DLL's function table");
    }
    Step st;
    if (const char* w = virt_unwind(*reinterpret_cast<Ctx*>(ctx), im, reinterpret_cast<const uint8_t*>(rfp), pc, (uint32_t)htype, st)) fatal(0, pc, w);
    if (hdata) memcpy(reinterpret_cast<void*>(hdata), &st.handlerData, 8);
    if (estab) memcpy(reinterpret_cast<void*>(estab), &st.establisher, 8);
    return st.handler;
}

uint64_t sh_rtl_pc_to_file_header(uint64_t pc, uint64_t* base) {
    const Img* im = find_img(pc);
    uint64_t b = im ? (uint64_t)im->base : 0;
    if (base) *base = b;
    return b;
}

namespace {

// One frame of a walk; the context is advanced past it. rf: the RUNTIME_FUNCTION or 0.
const char* frame_step(Ctx& cur, uint32_t htype, Step& st, uint64_t& rf, const Img*& im) {
    uint64_t pc = cur.rip;
    im = find_img(pc);
    if (!im || !in_code(*im, pc - (uint64_t)im->base)) return kOutside;
    if (im->bad) return im->bad;
    const uint8_t* e = find_rf(*im, pc - (uint64_t)im->base);
    rf = (uint64_t)e;
    return virt_unwind(cur, im, e, pc, htype, st);
}

struct Walk { Ctx cur; size_t lvl; unsigned nest; Ctx at; };   // at: the context of the frame the last step returned

// frame_step, but a walk that leaves the DLL images continues at the enclosing dispatch (see Rec) when it left through a
// handler call that is on the chain: the walk stands where that handler's frame was unwound to, which is exactly the
// call's anchor and return address. Records are searched from w.lvl downwards (the outer ones; anchors rise); the walk's
// own stack pointer only rises, so a record below it can never match again.
const char* frame_walk(Walk& w, uint32_t htype, Step& st, uint64_t& rf, const Img*& im) {
    for (;;) {
        w.at = w.cur;
        const char* r = frame_step(w.cur, htype, st, rf, im);
        if (r != kOutside) return r;
        const uint64_t sp = w.cur.gpr[4], ip = w.cur.rip;
        size_t i = w.lvl, hit = (size_t)-1;
        while (i) {
            const Rec& e = t_rec[i - 1];
            if (e.anchor > sp) break;
            if (e.anchor == sp && e.ret == ip) { hit = i - 1; break; }
            i--;
        }
        if (hit == (size_t)-1) return r;
        if (++w.nest >= kMaxNest) return kNested;
        w.cur = t_rec[hit].resume;
        w.lvl = hit;
    }
}

// The depth check of a fresh dispatch: how many dispatches the chain from ctx runs through (a walk without handlers).
void check_nesting(const Ctx& start, uint32_t htype, uint32_t code, uint64_t raddr) {
    if (!t_nrec) return;
    Walk w{start, t_nrec, 0, start};
    for (unsigned n = 0; n < kMaxFrames; n++) {
        Step st;
        uint64_t rf;
        const Img* im;
        const char* r = frame_walk(w, htype, st, rf, im);
        if (r == kNested) fatal(code, raddr, r);
        if (r) return;
    }
}

uint32_t call_handler(const Ctx* resume, const Step& s, const Img* im, uint64_t rf, Exc* rec, Ctx* before, uint64_t target) {
    DC dc = {before->rip, (uint64_t)im->base, rf, s.establisher, target, (uint64_t)before, s.handler, s.handlerData, 0, 0, 0};
    if (!teb_ensure()) return 0;
    // (this frame is live: records at or below its address are dead, and the new anchor is below it, so the order holds)
    prune((uint64_t)__builtin_frame_address(0));
    if (!t_rec) {
        t_rec = static_cast<Rec*>(aligned_alloc(16, sizeof(Rec) * kRecs));
        if (!t_rec) return 0;   // (no memory: the handler is not run, as when the TEB cannot be made)
        t_nrec = 0;
        (void)&t_recGuard;   // (constructs the guard, so the array is freed with the thread)
    }
    if (t_nrec == kRecs) {   // full of live or left-behind records: the outermost goes (see Rec)
        memmove(&t_rec[0], &t_rec[1], sizeof(Rec) * (kRecs - 1));
        t_nrec--;
    }
    Rec& slot = t_rec[t_nrec++];
    slot.anchor = 0; slot.ret = 0;   // (filled in by the call's own instruction below; no walk runs before that)
    slot.resume = *resume;
    Anchor loc;
    Fill f{&slot, &loc};
    uint32_t d = hsml_call_handler(reinterpret_cast<const void*>(s.handler), rec, s.establisher, before, &dc, &f);
    prune(loc.sp);   // the call returned: it and every record below it are over
    return d;
}

}  // namespace

extern "C" {

void hsml_restore_c(const Ctx* c) {
    prune(c->gpr[4]);   // the handler calls below the new stack pointer are over
    hsml_restore_ctx(c);
}

void hsml_raise_c(const Ctx* ctx, uint64_t code, uint64_t flags, uint64_t nargs, const uint64_t* args) {
    const uint64_t raddr = ctx->rip;
    // A raise from inside a handler (a cleanup that throws, a catch handler rethrowing) is a fresh dispatch: its walk
    // goes through the handler's frames and then on through the enclosing dispatches' frames, as on Windows.
    prune(ctx->gpr[4]);
    check_nesting(*ctx, 1, (uint32_t)code, raddr);
    Exc rec, rec2;
    memset(&rec, 0, sizeof rec);
    rec.code = (uint32_t)code; rec.flags = (uint32_t)flags & kNoncontinuable; rec.addr = raddr;
    rec.nparams = nargs > 15 ? 15 : (uint32_t)nargs;
    if (rec.nparams && args) memcpy(rec.info, args, 8ull * rec.nparams);
    Exc* r = &rec;
    for (int attempt = 0; attempt < 2; attempt++) {
        Walk wk{*ctx, t_nrec, 0, *ctx};
        for (unsigned n = 0;; n++) {
            if (n >= kMaxFrames) fatal(r->code, raddr, "frame cap (10000 frames) reached");
            Ctx before;
            Step s;
            uint64_t rf;
            const Img* im;
            if (const char* w = frame_walk(wk, 1, s, rf, im)) fatal(r->code, raddr, w);
            before = wk.at;
            if (!s.handler) continue;
            uint32_t d = call_handler(ctx, s, im, rf, r, &before, 0);
            if (d == 1 || d == 2 || d == 3) continue;
            if (d != 0) fatal(r->code, raddr, "a handler returned an invalid disposition");
            if (!(r->flags & kNoncontinuable)) hsml_restore_c(ctx);
            if (attempt == 0 && r->code != kStatusNoncontinuable) {
                memset(&rec2, 0, sizeof rec2);
                rec2.code = kStatusNoncontinuable; rec2.flags = kNoncontinuable; rec2.chain = (uint64_t)&rec; rec2.addr = raddr;
                r = &rec2;
                break;   // search again for a handler of the new exception
            }
            fatal(r->code, raddr, "a handler continued a non-continuable exception");
        }
    }
    fatal(r->code, raddr, "a handler continued a non-continuable exception");
}

void hsml_unwind_c(const Ctx* ctx, uint64_t target, uint64_t ip, Exc* rec, uint64_t ret) {
    const uint64_t raddr = ctx->rip;
    Exc local;
    if (!rec) {
        memset(&local, 0, sizeof local);
        local.code = kStatusUnwind; local.addr = ip;
        rec = &local;
    }
    // Called from a handler during a search (the usual catch) or during an unwind (a cleanup landing pad): the walk
    // starts at the handler's own frames and goes on through the enclosing dispatches' (see Rec).
    prune(ctx->gpr[4]);
    check_nesting(*ctx, 2, rec->code, raddr);
    Walk wk{*ctx, t_nrec, 0, *ctx};
    Ctx before;
    rec->flags |= kUnwinding;
    if (!target) fatal(rec->code, raddr, "RtlUnwindEx: an exit unwind (no target frame) is not supported");
    {
        const Img* ti = find_img(ip);
        if (!ti || !in_code(*ti, ip - (uint64_t)ti->base)) fatal(rec->code, raddr, "RtlUnwindEx: the target address is not in the DLL images' code");
    }
    for (unsigned n = 0;; n++) {
        if (n >= kMaxFrames) fatal(rec->code, raddr, "frame cap (10000 frames) reached");
        Step s;
        uint64_t rf;
        const Img* im;
        if (const char* w = frame_walk(wk, 2, s, rf, im)) fatal(rec->code, raddr, w == kOutside ? "RtlUnwindEx: the target frame was not found in the DLL images" : w);
        before = wk.at;
        const bool isTarget = s.establisher == target;
        if (s.handler) {
            uint32_t saved = rec->flags;
            if (isTarget) rec->flags |= kTargetUnwind;
            uint32_t d = call_handler(ctx, s, im, rf, rec, &before, ip);
            rec->flags = saved;
            if (d != 1 && d != 2 && d != 3 && d != 0) fatal(rec->code, raddr, "a handler returned an invalid disposition");
        }
        if (isTarget) {
            before.rip = ip;
            before.gpr[0] = ret;
            hsml_restore_c(&before);
        }
    }
}

}  // extern "C"

// CAP stores every register a CONTEXT holds (except rsp and rip, which each stub knows) relative to a base register;
// rax is the scratch, after it was stored. RtlRestoreContext does not restore EFlags (documented).
extern "C" {
// The MXCSR bits this CPU accepts (fxsave's MXCSR_MASK, 0 meaning the architectural default 0xffbf).
__attribute__((visibility("hidden"), used)) uint32_t hsml_mxcsr_mask = [] {
    alignas(16) uint8_t b[512] = {0};
    __asm__ volatile("fxsave %0" : "=m"(b));
    uint32_t v;
    memcpy(&v, b + 28, 4);
    return v ? v : 0xffbfu;
}();
}

__asm__(R"(
.text
.intel_syntax noprefix
.macro CAP b
  mov [\b+0x78], rax
  mov [\b+0x80], rcx
  mov [\b+0x88], rdx
  mov [\b+0x90], rbx
  mov [\b+0xa0], rbp
  mov [\b+0xa8], rsi
  mov [\b+0xb0], rdi
  mov [\b+0xb8], r8
  mov [\b+0xc0], r9
  mov [\b+0xc8], r10
  mov [\b+0xd0], r11
  mov [\b+0xd8], r12
  mov [\b+0xe0], r13
  mov [\b+0xe8], r14
  mov [\b+0xf0], r15
  movups [\b+0x1a0], xmm0
  movups [\b+0x1b0], xmm1
  movups [\b+0x1c0], xmm2
  movups [\b+0x1d0], xmm3
  movups [\b+0x1e0], xmm4
  movups [\b+0x1f0], xmm5
  movups [\b+0x200], xmm6
  movups [\b+0x210], xmm7
  movups [\b+0x220], xmm8
  movups [\b+0x230], xmm9
  movups [\b+0x240], xmm10
  movups [\b+0x250], xmm11
  movups [\b+0x260], xmm12
  movups [\b+0x270], xmm13
  movups [\b+0x280], xmm14
  movups [\b+0x290], xmm15
  stmxcsr [\b+0x34]
  mov eax, [\b+0x34]
  mov [\b+0x118], eax
  mov ax, cs
  mov [\b+0x38], ax
  mov ax, ss
  mov [\b+0x42], ax
  pushfq
  pop rax
  mov [\b+0x44], eax
  mov dword ptr [\b+0x30], 0x10000f
.endm

.globl hsml_RtlCaptureContext
.hidden hsml_RtlCaptureContext
.type hsml_RtlCaptureContext,@function
hsml_RtlCaptureContext:
  CAP rcx
  lea rax, [rsp+8]
  mov [rcx+0x98], rax
  mov rax, [rsp]
  mov [rcx+0xf8], rax
  mov rax, [rcx+0x78]
  ret
.size hsml_RtlCaptureContext, .-hsml_RtlCaptureContext

.globl hsml_RaiseException
.hidden hsml_RaiseException
.type hsml_RaiseException,@function
hsml_RaiseException:
  sub rsp, 0x4d8
  mov r10, rsp
  CAP r10
  lea rax, [rsp+0x4e0]
  mov [rsp+0x98], rax
  mov rax, [rsp+0x4d8]
  mov [rsp+0xf8], rax
  mov rsi, rcx
  mov rcx, r8
  mov r8, r9
  mov rdi, rsp
  cld
  call hsml_raise_c
  ud2
.size hsml_RaiseException, .-hsml_RaiseException

.globl hsml_RtlUnwindEx
.hidden hsml_RtlUnwindEx
.type hsml_RtlUnwindEx,@function
hsml_RtlUnwindEx:
  sub rsp, 0x4d8
  mov r10, rsp
  CAP r10
  lea rax, [rsp+0x4e0]
  mov [rsp+0x98], rax
  mov rax, [rsp+0x4d8]
  mov [rsp+0xf8], rax
  mov rsi, rcx
  mov rcx, r8
  mov r8, r9
  mov rdi, rsp
  cld
  call hsml_unwind_c
  ud2
.size hsml_RtlUnwindEx, .-hsml_RtlUnwindEx

.globl hsml_RtlRestoreContext
.hidden hsml_RtlRestoreContext
.type hsml_RtlRestoreContext,@function
hsml_RtlRestoreContext:
  mov rdi, rcx
  sub rsp, 8
  cld
  call hsml_restore_c
  ud2
.size hsml_RtlRestoreContext, .-hsml_RtlRestoreContext

// _JUMP_BUFFER: Frame 0, Rbx 8, Rsp 0x10, Rbp 0x18, Rsi 0x20, Rdi 0x28, R12-R15 0x30-0x48, Rip 0x50, MxCsr 0x58, FpCsr 0x5c,
// Xmm6-15 0x60-0xf0. Returns 0. The frame argument (rdx) is kept but no unwind handlers run on a longjmp (documented).
.globl hsml_setjmp
.hidden hsml_setjmp
.type hsml_setjmp,@function
hsml_setjmp:
  mov [rcx], rdx
  mov [rcx+0x8], rbx
  lea rax, [rsp+8]
  mov [rcx+0x10], rax
  mov [rcx+0x18], rbp
  mov [rcx+0x20], rsi
  mov [rcx+0x28], rdi
  mov [rcx+0x30], r12
  mov [rcx+0x38], r13
  mov [rcx+0x40], r14
  mov [rcx+0x48], r15
  mov rax, [rsp]
  mov [rcx+0x50], rax
  stmxcsr [rcx+0x58]
  fnstcw [rcx+0x5c]
  movups [rcx+0x60], xmm6
  movups [rcx+0x70], xmm7
  movups [rcx+0x80], xmm8
  movups [rcx+0x90], xmm9
  movups [rcx+0xa0], xmm10
  movups [rcx+0xb0], xmm11
  movups [rcx+0xc0], xmm12
  movups [rcx+0xd0], xmm13
  movups [rcx+0xe0], xmm14
  movups [rcx+0xf0], xmm15
  xor eax, eax
  ret
.size hsml_setjmp, .-hsml_setjmp

.globl hsml_longjmp
.hidden hsml_longjmp
.type hsml_longjmp,@function
hsml_longjmp:
  mov r12, rcx
  mov r13d, edx
  test r13d, r13d
  jnz 1f
  mov r13d, 1
1:
  mov rdi, [r12+0x10]
  sub rsp, 8
  cld
  call hsml_longjmp_prune
  mov rax, r12
  mov ecx, [rax+0x58]
  and ecx, [rip+hsml_mxcsr_mask]
  mov [rsp-8], ecx
  ldmxcsr [rsp-8]
  fldcw [rax+0x5c]
  movups xmm6, [rax+0x60]
  movups xmm7, [rax+0x70]
  movups xmm8, [rax+0x80]
  movups xmm9, [rax+0x90]
  movups xmm10, [rax+0xa0]
  movups xmm11, [rax+0xb0]
  movups xmm12, [rax+0xc0]
  movups xmm13, [rax+0xd0]
  movups xmm14, [rax+0xe0]
  movups xmm15, [rax+0xf0]
  mov rbx, [rax+0x8]
  mov rbp, [rax+0x18]
  mov rsi, [rax+0x20]
  mov rdi, [rax+0x28]
  mov r12, [rax+0x30]
  mov r14, [rax+0x40]
  mov r15, [rax+0x48]
  mov r10, [rax+0x10]
  mov r11, [rax+0x50]
  mov edx, r13d
  mov r13, [rax+0x38]
  mov eax, edx
  mov rsp, r10
  push r11
  ret
.size hsml_longjmp, .-hsml_longjmp

.globl hsml_call_handler
.hidden hsml_call_handler
.type hsml_call_handler,@function
hsml_call_handler:
  push rbp
  mov rbp, rsp
  sub rsp, 32
  mov r10, rdi
  mov r11, r9
  mov rax, rcx
  mov rcx, rsi
  mov r9, r8
  mov r8, rax
  mov rax, [r11]
  mov [rax], rsp
  lea rdi, [rip+1f]
  mov [rax+8], rdi
  mov rax, [r11+8]
  mov [rax], rsp
  mov [rax+8], rdi
  cld
  xor eax, eax
  call r10
1:
  leave
  ret
.size hsml_call_handler, .-hsml_call_handler

.globl hsml_restore_ctx
.hidden hsml_restore_ctx
.type hsml_restore_ctx,@function
hsml_restore_ctx:
  mov rax, rdi
1:
  mov ecx, [rax+0x34]
  mov edx, [rip+hsml_mxcsr_mask]
  and ecx, edx
  mov [rsp-8], ecx
  ldmxcsr [rsp-8]
  movups xmm0, [rax+0x1a0]
  movups xmm1, [rax+0x1b0]
  movups xmm2, [rax+0x1c0]
  movups xmm3, [rax+0x1d0]
  movups xmm4, [rax+0x1e0]
  movups xmm5, [rax+0x1f0]
  movups xmm6, [rax+0x200]
  movups xmm7, [rax+0x210]
  movups xmm8, [rax+0x220]
  movups xmm9, [rax+0x230]
  movups xmm10, [rax+0x240]
  movups xmm11, [rax+0x250]
  movups xmm12, [rax+0x260]
  movups xmm13, [rax+0x270]
  movups xmm14, [rax+0x280]
  movups xmm15, [rax+0x290]
  mov rcx, [rax+0x80]
  mov rdx, [rax+0x88]
  mov rbx, [rax+0x90]
  mov rbp, [rax+0xa0]
  mov rsi, [rax+0xa8]
  mov rdi, [rax+0xb0]
  mov r8, [rax+0xb8]
  mov r9, [rax+0xc0]
  mov r12, [rax+0xd8]
  mov r13, [rax+0xe0]
  mov r14, [rax+0xe8]
  mov r15, [rax+0xf0]
  mov r10, [rax+0x98]
  mov r11, [rax+0xf8]
  mov rax, [rax+0x78]
  mov rsp, r10
  push r11
  ret
.size hsml_restore_ctx, .-hsml_restore_ctx
.att_syntax prefix
)");

void unwind_thread_exit() {
    free(t_rec);
    t_rec = nullptr;
    t_nrec = 0;
}

}  // namespace pe

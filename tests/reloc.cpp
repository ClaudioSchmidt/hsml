// sh build.sh test-reloc (T16 and more): the core's own hook code (loader/core.cpp, included) on hand-made functions
// (reloc_fns.S), one per instruction kind the relocator rewrites. Each is called before the hook, through its detour
// and trampoline, chained behind a second mod's detour, and after both mods were taken out (as for a failed
// HsmlInit): every result must equal the unhooked one, and each detour must run exactly once per call. Then: Hook after
// start-up is refused, the hook memory's protections, xbegin relocation, and decoder edge cases (review problem 9).
// Linux (build.sh linux test-reloc): the same file and the same reloc_fns.S, whose functions take x in ecx (the
// Windows x64 convention): there they are declared ms_abi, and so are the detours that stand in for them (MSABI, a
// no-op on Windows, where it is the default).
#define HS_CORE_ONLY
#include "../loader/core.cpp"
#define MSABI __attribute__((ms_abi))

extern "C" int MSABI t_rip(int), t_call(int), t_jmp32(int), t_jmp8(int), t_jcc8(int), t_jcc32(int), t_loop0(int);
extern "C" void t_xbegin();

namespace {
typedef int (MSABI *Fn1)(int);
constexpr int N = 7;
Fn1 g_next[N], g_next2[N];
int g_calls[N], g_calls2[N];
template<int K> int MSABI D(int x) { g_calls[K]++; return g_next[K](x); }
template<int K> int MSABI D2(int x) { g_calls2[K]++; return g_next2[K](x); }
struct Case { const char* name; Fn1 f; x64::Rel kind; bool rip; void* d; void* d2; };
const Case kCases[N] = {
    {"rip-relative operand", t_rip, x64::REL_NONE, true, (void*)D<0>, (void*)D2<0>},
    {"call rel32", t_call, x64::REL_CALL32, false, (void*)D<1>, (void*)D2<1>},
    {"jmp rel32", t_jmp32, x64::REL_JMP32, false, (void*)D<2>, (void*)D2<2>},
    {"jmp rel8", t_jmp8, x64::REL_JMP8, false, (void*)D<3>, (void*)D2<3>},
    {"jcc rel8", t_jcc8, x64::REL_JCC8, false, (void*)D<4>, (void*)D2<4>},
    {"jcc rel32", t_jcc32, x64::REL_JCC32, false, (void*)D<5>, (void*)D2<5>},
    {"jcc rel8 back to +0 (a loop)", t_loop0, x64::REL_JCC8, false, (void*)D<6>, (void*)D2<6>},
};
const int kIn[] = {-3, 0, 1, 5, 77};
constexpr int NIN = sizeof kIn / sizeof *kIn;
int g_want[N][NIN], g_fail;
void Check(bool ok, const char* what, ...) {
    char b[300]; va_list a; va_start(a, what); vsnprintf(b, sizeof b, what, a); va_end(a);
    printf("%s %s\n", ok ? "ok  " : "FAIL", b);
    g_fail += !ok;
}
// every case called with every input: results as unhooked, and how often each mod's detour ran per call
void Round(const char* label, int per1, int per2) {
    for (int k = 0; k < N; k++) {
        int c1 = g_calls[k], c2 = g_calls2[k], bad = 0;
        for (int i = 0; i < NIN; i++) bad += kCases[k].f(kIn[i]) != g_want[k][i];
        Check(!bad && g_calls[k] - c1 == per1 * NIN && g_calls2[k] - c2 == per2 * NIN, "%s: %s (%d wrong results; detours ran %d / %d times for %d calls, want %d / %d)",
              label, kCases[k].name, bad, g_calls[k] - c1, g_calls2[k] - c2, NIN, per1 * NIN, per2 * NIN);
    }
}
#ifdef _WIN32
bool IsRW(const void* p) { MEMORY_BASIC_INFORMATION m{}; VirtualQuery(p, &m, sizeof m); return m.Protect == PAGE_READWRITE; }
bool IsRX(const void* p) { MEMORY_BASIC_INFORMATION m{}; VirtualQuery(p, &m, sizeof m); return m.Protect == PAGE_EXECUTE_READ; }
#else
std::string Perms(const void* p) {   // "rw-p", "r-xp", ... from /proc/self/maps
    u64 a = reinterpret_cast<u64>(p);
    FILE* f = fopen("/proc/self/maps", "r");
    char line[512], perm[8] = "";
    unsigned long long lo, hi;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, "%llx-%llx %7s", &lo, &hi, perm) == 3 && a >= lo && a < hi) break; else perm[0] = 0;
    if (f) fclose(f);
    return perm;
}
bool IsRW(const void* p) { return Perms(p).compare(0, 3, "rw-") == 0; }
bool IsRX(const void* p) { return Perms(p).compare(0, 3, "r-x") == 0; }
#endif
}  // namespace

int main() {
    g_log = stdout; g_logLock.Init(); g_hookLock.Init();
    ImageOf(os::MainBase());
    // 1. each case really starts with its kind of instruction
    for (int k = 0; k < N; k++) {
        x64::Plan pl = x64::PlanSteal(reinterpret_cast<const u8*>(kCases[k].f));
        bool has = false;
        for (int i = 0; i < pl.n; i++) has |= kCases[k].rip ? pl.ins[i].ripDisp >= 0 : pl.ins[i].rel == kCases[k].kind;
        Check(pl.ok && has, "plan: %s (%d bytes moved, %d instructions%s)", kCases[k].name, pl.len, pl.n, pl.ok ? "" : pl.why);
        for (int i = 0; i < NIN; i++) g_want[k][i] = kCases[k].f(kIn[i]);
    }
    // 1b. a jmp out of the exe at a function's start is named (another tool's hook); a jmp within it is not
    {
        static u8 stub[16] = {0xff, 0x25, 0, 0, 0, 0};
        u64 out = 0x12345678ull;   // (outside this exe's image)
        memcpy(stub + 6, &out, 8);
        Check(ForeignJmp(stub) == out && ForeignJmp(reinterpret_cast<const u8*>(t_jmp32)) == 0, "jmp out of the exe named, jmp within it not");
    }
    // 2. hooked by mod 0: the trampolines run the moved code
    g_owners = {"first", "second"};
    g_owner = 0;
    for (int k = 0; k < N; k++) Check((g_next[k] = reinterpret_cast<Fn1>(HookHost("first", reinterpret_cast<u64>(kCases[k].f), kCases[k].d))) != nullptr, "hook: %s", kCases[k].name);
    Round("hooked", 1, 0);
    // 3. mod 1 chains in front: both run
    g_owner = 1;
    for (int k = 0; k < N; k++) Check((g_next2[k] = reinterpret_cast<Fn1>(HookHost("second", reinterpret_cast<u64>(kCases[k].f), kCases[k].d2))) == reinterpret_cast<Fn1>(kCases[k].d), "chain: %s goes on to the first detour", kCases[k].name);
    Round("chained", 1, 1);
    // 4. mod 1 failed: its links leave, mod 0's stay
    Check(Unchain(1) == N, "mod 'second' taken out: %d links", N);
    Round("second out", 1, 0);
    // 5. mod 0 failed too: calls go through the trampolines alone
    Check(Unchain(0) == N, "mod 'first' taken out: %d links", N);
    Round("both out", 0, 0);
    // 6. memory: slots 8-byte aligned in a read-write page, code read + execute
    bool aligned = true, rw = true, rx = true;
    for (const Fn& f : g_fns) {
        aligned &= reinterpret_cast<u64>(f.slot) % 8 == 0;
        rw &= IsRW(f.slot);
        rx &= IsRX(f.tramp);
    }
    Check(aligned && rw && rx, "hook memory: slots 8-byte aligned %s, slot pages read-write %s, code pages read+execute %s", aligned ? "yes" : "NO", rw ? "yes" : "NO", rx ? "yes" : "NO");
    // 7. after start-up: refused
    g_owner = -1; g_startDone = 1;
    Check(HookHost("late", reinterpret_cast<u64>(t_rip), reinterpret_cast<void*>(D<0>)) == nullptr, "Hook after start-up refused");
    Round("after the refused hook", 0, 0);
    // 8. xbegin: relocated, its abort address still the original one
    {
        const u8* fn = reinterpret_cast<const u8*>(t_xbegin);
        x64::Plan pl = x64::PlanSteal(fn);
        u8* out = AllocNear(reinterpret_cast<u64>(fn));
        bool ok = pl.ok && pl.n >= 1 && pl.ins[0].rel == x64::REL_XBEGIN32 && out && x64::Relocate(pl, fn, out);
        int32_t d0, d1;
        if (ok) { memcpy(&d0, fn + 2, 4); memcpy(&d1, out + 2, 4); ok = fn + 6 + d0 == out + 6 + d1 && out[0] == 0xc7 && out[1] == 0xf8; }
        Check(ok, "xbegin: relocated with its abort address kept");
    }
    // 9. decoder edge cases (review problem 9)
    {
        const u8 movW[] = {0x66, 0x48, 0xc7, 0xc0, 1, 2, 3, 4, 0xc3};   // 66 + REX.W: imm32 stays 4 bytes
        Check(x64::Decode(movW).len == 8, "66 + REX.W mov: 8 bytes (got %d)", x64::Decode(movW).len);
        const u8 addW[] = {0x66, 0x48, 0x81, 0xc1, 1, 2, 3, 4, 0xc3};
        Check(x64::Decode(addW).len == 8, "66 + REX.W add imm32: 8 bytes (got %d)", x64::Decode(addW).len);
        const u8 mov16[] = {0x66, 0xc7, 0xc0, 1, 2, 0xc3};             // 66 alone: imm16
        Check(x64::Decode(mov16).len == 5, "66 mov imm16: 5 bytes (got %d)", x64::Decode(mov16).len);
        const u8 rip67[] = {0x67, 0x48, 0x8b, 0x05, 0, 0, 0, 0, 0xc3};
        x64::Plan p = x64::PlanSteal(rip67);
        Check(!p.ok && strstr(p.why, "67") && p.badAt == 0 && p.badByte == 0x67, "67 rip-relative refused (%s, byte %02x at +%d)", p.why, p.badByte, p.badAt);
        const u8 shortFn[] = {0x31, 0xc0, 0xc3, 0xcc, 0xcc, 0xcc};
        p = x64::PlanSteal(shortFn);
        Check(!p.ok && p.badByte == 0xc3 && p.badAt == 2, "short function: the ret named (%s, byte %02x at +%d)", p.why, p.badByte, p.badAt);
        const u8 jmp16[] = {0x66, 0xe9, 0, 0, 0, 0, 0xc3};
        p = x64::PlanSteal(jmp16);
        Check(!p.ok && strstr(p.why, "16-bit"), "66 jmp refused (%s)", p.why);
        const u8 into[] = {0x74, 0x01, 0x90, 0x90, 0x90, 0x90, 0xc3};  // jz to +3: into the moved bytes
        p = x64::PlanSteal(into);
        Check(!p.ok && p.badAt == 0 && p.badByte == 0x74, "branch into the moved bytes refused (%s, byte %02x at +%d)", p.why, p.badByte, p.badAt);
    }
    printf("test-reloc: %s (%d failed)\n", g_fail ? "FAILED" : "ok", g_fail);
    return g_fail ? 1 : 0;
}

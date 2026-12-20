// sh build.sh linux test-pe: the call bridges of loader/linux/pe/winabi.cpp on their own, with Windows x64 code written
// here in assembly (no DLL, no mingw). A hook gives a DLL's detour to the core through make_sysv_thunk (a System V
// caller, the game's code, calls a Windows x64 function) and the core's trampoline to the DLL through make_win_thunk.
//   1  make_sysv_thunk (four arguments here; the 5th to 8th through a real hook: test-pe's APIDLL, hos_sum8): the four arguments arrive in rcx, rdx, r8, r9; the callee sees its stack the way a Windows
//      callee must (rsp + 8 a multiple of 16 at entry, 32 bytes of shadow space above the return address); the
//      result comes back; the caller's System V callee-saved registers (rbx, rbp, r12-r15) are as it left them.
//   2  a detour that holds rsi, rdi and xmm6-15 across a call of its trampoline (make_win_thunk of a System V function
//      that clobbers all of them) finds them intact: the whole hook round trip.
//   3  the negative cases: the checks above must notice a callee that clobbers rbx and r12, and a trampoline that is
//      the bare System V function (no thunk): without them, a check that never fails would pass.
// Exit 0: all of it held; every line is "ok ..." or "FAIL ...".
#include "../../../loader/linux/pe/tls.hpp"
#include "../../../loader/linux/pe/winabi.hpp"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <thread>

extern "C" {
// the Windows x64 callee of test 1: records what it was given. (Hidden: reached from the assembly below by name.)
__attribute__((visibility("hidden"))) uint64_t probe_regs[4], probe_rsp_mod16, probe_shadow_ok;
__attribute__((visibility("hidden"))) uint64_t after_regs[6], ret_rax;
__attribute__((visibility("hidden"))) uint64_t det_rsi_after, det_rdi_after;
__attribute__((visibility("hidden"))) uint8_t xmm_before[10][16], xmm_after[10][16];
__attribute__((visibility("hidden"))) const void* tramp_ptr;
uint64_t win_probe(uint64_t, uint64_t, uint64_t, uint64_t);   // (Windows x64: only reached through a thunk)
uint64_t win_trash(uint64_t, uint64_t, uint64_t, uint64_t);   // (Windows x64, and breaks the rules: clobbers rbx, r12)
uint64_t win_detour(uint64_t);                                // (Windows x64: holds rsi, rdi, xmm6-15 over its trampoline call)
uint64_t sysv_trash(uint64_t);                                // (System V: clobbers rsi, rdi, xmm6-15, returns arg + 1)
uint64_t call_marked(const void* fn);                         // (System V: markers in rbx, rbp, r12-r15, calls fn(11, 22, 33, 44))
}

asm(R"(
    .text
    .globl win_probe
    .type win_probe,@function
win_probe:                                  # Windows x64: rcx, rdx, r8, r9
    mov %rcx, probe_regs+0(%rip)
    mov %rdx, probe_regs+8(%rip)
    mov %r8, probe_regs+16(%rip)
    mov %r9, probe_regs+24(%rip)
    lea 8(%rsp), %rax
    and $15, %eax
    mov %rax, probe_rsp_mod16(%rip)         # (rsp + 8 at entry: 0 when the stack was aligned before the call)
    movabs $0x7777777777777777, %rax        # (the shadow space is the callee's to use: write all of it, a caller's data would break)
    mov %rax, 8(%rsp)
    mov %rax, 16(%rsp)
    mov %rax, 24(%rsp)
    mov %rax, 32(%rsp)
    movq $1, probe_shadow_ok(%rip)
    mov $0x5151, %eax
    ret
    .globl win_trash
    .type win_trash,@function
win_trash:                                  # breaks the Windows x64 rules on purpose (the negative case)
    mov $0xdead, %rbx
    mov $0xbeef, %r12
    mov $0x6161, %eax
    ret
    .globl sysv_trash
    .type sysv_trash,@function
sysv_trash:                                 # System V: clobbers what Windows code keeps (rsi, rdi, xmm6-15)
    lea 1(%rdi), %rax
    xor %esi, %esi
    xor %edi, %edi
    pxor %xmm6, %xmm6
    pxor %xmm7, %xmm7
    pxor %xmm8, %xmm8
    pxor %xmm9, %xmm9
    pxor %xmm10, %xmm10
    pxor %xmm11, %xmm11
    pxor %xmm12, %xmm12
    pxor %xmm13, %xmm13
    pxor %xmm14, %xmm14
    pxor %xmm15, %xmm15
    ret
    .globl win_detour
    .type win_detour,@function
win_detour:                                 # Windows x64: a detour, argument in rcx; calls tramp_ptr(rcx)
    sub $40, %rsp                           # (32 bytes of shadow space, and the stack aligned for the call)
    movabs $0xaaaa1111aaaa1111, %rsi
    movabs $0xbbbb2222bbbb2222, %rdi
    lea xmm_before(%rip), %r10
    movdqu 0(%r10), %xmm6
    movdqu 16(%r10), %xmm7
    movdqu 32(%r10), %xmm8
    movdqu 48(%r10), %xmm9
    movdqu 64(%r10), %xmm10
    movdqu 80(%r10), %xmm11
    movdqu 96(%r10), %xmm12
    movdqu 112(%r10), %xmm13
    movdqu 128(%r10), %xmm14
    movdqu 144(%r10), %xmm15
    mov tramp_ptr(%rip), %rax
    call *%rax
    mov %rsi, det_rsi_after(%rip)
    mov %rdi, det_rdi_after(%rip)
    lea xmm_after(%rip), %r10
    movdqu %xmm6, 0(%r10)
    movdqu %xmm7, 16(%r10)
    movdqu %xmm8, 32(%r10)
    movdqu %xmm9, 48(%r10)
    movdqu %xmm10, 64(%r10)
    movdqu %xmm11, 80(%r10)
    movdqu %xmm12, 96(%r10)
    movdqu %xmm13, 112(%r10)
    movdqu %xmm14, 128(%r10)
    movdqu %xmm15, 144(%r10)
    add $40, %rsp
    ret
    .globl call_marked
    .type call_marked,@function
call_marked:                                # System V: after its six pushes and a sub, the stack is aligned for the call
    push %rbx
    push %rbp
    push %r12
    push %r13
    push %r14
    push %r15
    sub $8, %rsp
    mov %rdi, %rax
    movabs $0x1111000000000001, %rbx
    movabs $0x2222000000000002, %rbp
    movabs $0x3333000000000003, %r12
    movabs $0x4444000000000004, %r13
    movabs $0x5555000000000005, %r14
    movabs $0x6666000000000006, %r15
    mov $11, %edi
    mov $22, %esi
    mov $33, %edx
    mov $44, %ecx
    call *%rax
    mov %rax, ret_rax(%rip)
    mov %rbx, after_regs+0(%rip)
    mov %rbp, after_regs+8(%rip)
    mov %r12, after_regs+16(%rip)
    mov %r13, after_regs+24(%rip)
    mov %r14, after_regs+32(%rip)
    mov %r15, after_regs+40(%rip)
    add $8, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbp
    pop %rbx
    ret
)");

extern "C" {
__attribute__((visibility("hidden"))) uint64_t tls_cb_reasons;   // 1 per reason-1 call, 0x100 per reason-2 call
uint64_t win_tls_cb(uint64_t, uint64_t, uint64_t);               // (Windows x64 TLS callback; only reached through win_callv)
}
asm(R"(
    .text
    .globl win_tls_cb
    .type win_tls_cb,@function
win_tls_cb:                                 # rcx = image base, rdx = reason, r8 = reserved
    cmp $1, %edx
    jne 1f
    addq $1, tls_cb_reasons(%rip)
    jmp 2f
1:  cmp $2, %edx
    jne 2f
    addq $0x100, tls_cb_reasons(%rip)
2:  mov $1, %eax
    ret
)");

namespace {
// A TLS callback (through make_win_thunk) that changes the registry during a sync and then re-enters the sync by hand
uint64_t g_re_before = 0, g_re_after = 0, g_re_calls = 0;
int g_re_slot = -1;
uint64_t reenter_cb(uint64_t, uint64_t reason, uint64_t) {
    if (reason != 2 || g_re_calls++) return 1;
    std::string e;
    const uint8_t t1[1] = {1};
    std::vector<uint64_t> c{reinterpret_cast<uint64_t>(&win_tls_cb)};
    g_re_slot = pe::tls_register(t1, 1, 0, 16, c, 0, e);
    pe::tls_activate(g_re_slot);
    g_re_before = tls_cb_reasons;
    pe::tls_sync_thread(pe::teb_current() + pe::kTebTlsArray);   // re-entry: must do nothing, the outer sync picks the change up
    g_re_after = tls_cb_reasons;
    return 1;
}
int g_fail = 0;
void ok(bool good, const char* what) { printf("%s %s\n", good ? "ok  " : "FAIL", what); if (!good) g_fail = 1; }

const uint64_t kMark[6] = {0x1111000000000001ull, 0x2222000000000002ull, 0x3333000000000003ull,
                           0x4444000000000004ull, 0x5555000000000005ull, 0x6666000000000006ull};
// bit i set: after_regs[i] (rbx, rbp, r12, r13, r14, r15) is not what call_marked set
unsigned Changed() { unsigned m = 0; for (int i = 0; i < 6; i++) if (after_regs[i] != kMark[i]) m |= 1u << i; return m; }
}  // namespace

int main() {
    if (!pe::teb_ensure()) { printf("FAIL cannot set up the fake TEB\n"); return 1; }
    // 1: arguments, stack, result, callee-saved registers
    memset(probe_regs, 0, sizeof probe_regs); probe_rsp_mod16 = 99; probe_shadow_ok = 0;
    void* t = pe::make_sysv_thunk(reinterpret_cast<const void*>(&win_probe));
    ok(t != nullptr, "make_sysv_thunk made a thunk");
    if (!t) return 1;
    uint64_t r = call_marked(t);
    ok(probe_regs[0] == 11 && probe_regs[1] == 22 && probe_regs[2] == 33 && probe_regs[3] == 44,
       "make_sysv_thunk: the four arguments arrive in rcx, rdx, r8, r9, in order");
    ok(probe_rsp_mod16 == 0, "make_sysv_thunk: the callee's stack is aligned as a Windows callee needs (rsp + 8 a multiple of 16)");
    ok(probe_shadow_ok == 1 && ret_rax == 0x5151 && r == 0x5151, "make_sysv_thunk: the callee ran to its ret (it used its shadow space), and its result comes back in rax");
    ok(Changed() == 0, "make_sysv_thunk: rbx, rbp, r12-r15 are as the System V caller left them");
    // 3a (negative): a callee that breaks the rules is seen
    void* tt = pe::make_sysv_thunk(reinterpret_cast<const void*>(&win_trash));
    call_marked(tt);
    ok(Changed() == ((1u << 0) | (1u << 2)), "negative: a callee that clobbers rbx and r12 is seen by the check (bits for rbx and r12 only)");
    // 2: the hook round trip: detour (Windows) holds rsi, rdi, xmm6-15 over the trampoline (a Windows-callable System V function)
    for (int i = 0; i < 10; i++) for (int j = 0; j < 16; j++) xmm_before[i][j] = static_cast<uint8_t>(0x10 * (i + 1) + j + 1);
    void* tramp = pe::make_win_thunk(reinterpret_cast<const void*>(&sysv_trash));
    void* det = pe::make_sysv_thunk(reinterpret_cast<const void*>(&win_detour));
    ok(tramp && det, "make_win_thunk and make_sysv_thunk made the pair");
    if (!tramp || !det) return 1;
    tramp_ptr = tramp;
    memset(xmm_after, 0, sizeof xmm_after); det_rsi_after = det_rdi_after = 0;
    uint64_t rr = reinterpret_cast<uint64_t (*)(uint64_t)>(det)(41);
    ok(rr == 42, "hook round trip: the argument reaches the trampoline and the result comes back (41 -> 42)");
    ok(det_rsi_after == 0xaaaa1111aaaa1111ull && det_rdi_after == 0xbbbb2222bbbb2222ull, "hook round trip: rsi and rdi are intact after the trampoline call");
    ok(memcmp(xmm_after, xmm_before, sizeof xmm_after) == 0, "hook round trip: xmm6-15 are intact after the trampoline call");
    // 3b (negative): the bare System V function as the "trampoline" clobbers them, and the check sees it
    tramp_ptr = reinterpret_cast<const void*>(&sysv_trash);
    memset(xmm_after, 0xee, sizeof xmm_after); det_rsi_after = det_rdi_after = 1;
    reinterpret_cast<uint64_t (*)(uint64_t)>(det)(41);
    ok(det_rsi_after == 0 && det_rdi_after == 0 && memcmp(xmm_after, xmm_before, sizeof xmm_after) != 0,
       "negative: without make_win_thunk the trampoline clobbers rsi, rdi and xmm6-15, and the check sees it");
    // 5: static TLS on its own (loader/linux/pe/tls.cpp): what Load's validation never lets reach tls_register is refused
    // there too (checked here directly), and a thread gets its attach callback once however often the registry changes
    {
        std::string e;
        std::vector<uint64_t> none, many(pe::kTlsMaxCallbacks + 1, 1);
        const uint8_t tm[4] = {1, 2, 3, 4};
        ok(pe::tls_register(tm, pe::kTlsMaxBlock + 1, 0, 16, none, 0, e) == -1 && e == "thread-local data is too large", "tls_register: a template over 1 MiB is refused");
        e.clear();
        ok(pe::tls_register(tm, 4, SIZE_MAX, 16, none, 0, e) == -1 && e == "thread-local data is too large", "tls_register: a zero fill that overflows the sum is refused");
        e.clear();
        ok(pe::tls_register(tm, 4, 0, 16, many, 0, e) == -1 && e == "too many TLS callbacks", "tls_register: 17 callbacks are refused");
        for (size_t bad : {size_t(0), size_t(3), size_t(16384)}) {
            e.clear();
            ok(pe::tls_register(tm, 4, 0, bad, none, 0, e) == -1 && e == "bad TLS alignment", "tls_register: an alignment of 0, 3 or 16384 is refused");
        }
        std::vector<uint64_t> cb{reinterpret_cast<uint64_t>(&win_tls_cb)};
        std::vector<uint64_t> cb16(pe::kTlsMaxCallbacks, reinterpret_cast<uint64_t>(&win_tls_cb));
        e.clear();
        int s16 = pe::tls_register(tm, 4, 0, 16, cb16, 0, e);
        ok(s16 >= 0, "tls_register: 16 callbacks and an alignment of 16 are accepted");
        pe::tls_release(s16);
        int slot = pe::tls_register(tm, 4, 12, 4096, cb, 0, e);
        ok(slot >= 0, "tls_register: a template with an alignment of 4096 is accepted");
        tls_cb_reasons = 0;
        pe::tls_process_attach(slot);   // (this thread: reason 1 only)
        ok(tls_cb_reasons == 1, "tls_process_attach: the callback runs once, with reason 1");
        pe::tls_activate(slot);
        pe::teb_ensure();
        ok(tls_cb_reasons == 1, "tls_activate: the loading thread never gets a thread-attach as well");
        uint64_t seen = 0, again = 0, aligned = 0, fresh = 0;
        std::thread th([&] {
            pe::teb_ensure();
            seen = tls_cb_reasons;
            std::string e2;
            int other = pe::tls_register(tm, 4, 0, 16, none, 0, e2);   // (the registry changes: this thread syncs again)
            pe::teb_ensure();
            again = tls_cb_reasons;
            { uint64_t a2, p2; memcpy(&a2, pe::teb_current() + pe::kTebTlsPtr, 8); memcpy(&p2, reinterpret_cast<uint8_t*>(a2) + 8 * other, 8); fresh = p2 != 0; }
            pe::tls_release(other);
            pe::teb_ensure();
            uint64_t arr, p;
            memcpy(&arr, pe::teb_current() + pe::kTebTlsPtr, 8);
            memcpy(&p, reinterpret_cast<uint8_t*>(arr) + 8 * slot, 8);
            aligned = (p % 4096 == 0 && p != 0 && memcmp(reinterpret_cast<void*>(p), tm, 4) == 0) ? 1 : 0;
        });
        th.join();
        ok(seen == 0x101, "tls sync: a new thread gets one thread-attach callback at its first entry");
        ok(again == 0x101, "tls sync: it does not get it again when the registry changes later");
        ok(fresh == 1, "tls sync: a slot registered after the thread's first sync gets its block at the thread's next entry");
        ok(aligned == 1, "tls sync: the thread's block is aligned to 4096 and starts with the template");
        pe::tls_release(slot);
        // a released slot that another registration reuses before the thread syncs again: the thread's old block (modified)
        // must not survive, the new registration's template must be there
        {
            const uint8_t ta[4] = {0xaa, 0xaa, 0xaa, 0xaa}, tb[4] = {0xbb, 0xbb, 0xbb, 0xbb};
            uint64_t first = 0, second = 0, same = 0;
            std::thread t2([&] {
                std::string e3;
                int a = pe::tls_register(ta, 4, 0, 16, none, 0, e3);
                pe::teb_ensure();
                uint64_t arr, p;
                memcpy(&arr, pe::teb_current() + pe::kTebTlsPtr, 8);
                memcpy(&p, reinterpret_cast<uint8_t*>(arr) + 8 * a, 8);
                memcpy(&first, reinterpret_cast<void*>(p), 4);
                memset(reinterpret_cast<void*>(p), 0x5c, 4);   // A's thread-local state, modified
                pe::tls_release(a);
                int b = pe::tls_register(tb, 4, 0, 16, none, 0, e3);   // (no sync in between)
                same = (b == a);
                pe::teb_ensure();
                memcpy(&p, reinterpret_cast<uint8_t*>(arr) + 8 * b, 8);
                memcpy(&second, reinterpret_cast<void*>(p), 4);
                pe::tls_release(b);
            });
            t2.join();
            ok(same == 1 && first == 0xaaaaaaaaull, "tls reuse: the second registration gets the slot the first one released");
            ok(second == 0xbbbbbbbbull, "tls reuse: the thread's block for a reused slot is rebuilt from the new template, not A's old state");
        }
        // a callback that registers a slot during the sync and re-enters it: the re-entry does nothing, the outer sync
        // then runs the new slot's callback once
        {
            std::vector<uint64_t> rc{reinterpret_cast<uint64_t>(pe::make_win_thunk(reinterpret_cast<const void*>(&reenter_cb)))};
            std::string e4;
            int rs = pe::tls_register(tm, 4, 0, 16, rc, 0, e4);
            pe::tls_activate(rs);
            tls_cb_reasons = 0;
            std::thread t3([] { pe::teb_ensure(); });
            t3.join();
            ok(rc[0] != 0 && g_re_calls == 1 && g_re_slot >= 0, "tls re-entry: the callback ran once, in the new thread's first sync");
            ok(g_re_after == g_re_before, "tls re-entry: a sync started from inside a sync runs no callbacks of its own");
            ok(tls_cb_reasons == 0x100, "tls re-entry: the slot the callback registered gets its one thread-attach from the outer sync");
            pe::tls_release(g_re_slot);
            pe::tls_release(rs);
        }
    }
    // 4: thunk_room tells how many thunks are left, so a caller can check before an act it cannot undo; at the end the
    // pool is full, thunk_room is 0 and the next make fails with the "full" text
    size_t room = pe::thunk_room();
    ok(room > 1000, "thunk_room: a fresh pool has room for a thousand thunks and more");
    void* one = pe::make_win_thunk(reinterpret_cast<const void*>(&sysv_trash));
    ok(one && pe::thunk_room() == room - 1, "thunk_room: one thunk made, one fewer of room");
    size_t made = 0;
    while (pe::make_win_thunk(reinterpret_cast<const void*>(&sysv_trash))) made++;
    ok(made == room - 1 && pe::thunk_room() == 0, "thunk_room: the pool ran out after exactly the room it had said, and room is 0 then");
    ok(strstr(pe::thunk_failure(), "full") != nullptr && pe::make_sysv_thunk(reinterpret_cast<const void*>(&win_probe)) == nullptr,
       "negative: with the pool full a make fails, with the pool-full text");
    printf(g_fail ? "abitest: FAILED\n" : "abitest: ok\n");
    return g_fail;
}

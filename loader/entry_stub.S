# HSML proxy: where the exe's entry point jumps while the proxy's 14-byte patch is on it (proxy.cpp, PatchEntry).
# Runs on the main thread exactly as Windows enters the exe (rcx = PEB, rsp 8 below a 16-byte boundary), outside the
# loader lock. Keeps every register and the flags, calls hsml_entry_c (puts the entry's bytes back, starts the core),
# then jumps to the entry point as if nothing had happened.
    .text
    .p2align 4
    .globl hsml_entry_stub
hsml_entry_stub:
    pushfq
    push %rax
    push %rcx
    push %rdx
    push %r8
    push %r9
    push %r10
    push %r11
    push %rbx
    mov %rsp, %rbx                 # rbx is kept by the C code; it holds where the pushes end
    and $-16, %rsp                 # (aligned whatever the caller did)
    sub $0x80, %rsp                # 32 bytes home space for the call, xmm0..5 above it
    movdqu %xmm0, 0x20(%rsp)
    movdqu %xmm1, 0x30(%rsp)
    movdqu %xmm2, 0x40(%rsp)
    movdqu %xmm3, 0x50(%rsp)
    movdqu %xmm4, 0x60(%rsp)
    movdqu %xmm5, 0x70(%rsp)
    call hsml_entry_c
    movdqu 0x20(%rsp), %xmm0
    movdqu 0x30(%rsp), %xmm1
    movdqu 0x40(%rsp), %xmm2
    movdqu 0x50(%rsp), %xmm3
    movdqu 0x60(%rsp), %xmm4
    movdqu 0x70(%rsp), %xmm5
    mov %rbx, %rsp
    pop %rbx
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdx
    pop %rcx
    pop %rax
    popfq
    jmp *hsml_entry_to(%rip)       # the entry point, its own bytes back in place

/* Hand-made frames for sehdll.cpp. Every unwind-code kind is made by the assembler's .seh_* directives
   (push reg, small and large alloc, frame pointer, saved reg, saved xmm). Win64 calls: rcx rdx r8 r9, 32 bytes of shadow space. */
.text

.macro NONVOL_SET
    mov $0x1001, %rbx
    mov $0x1002, %rbp
    mov $0x1003, %rsi
    mov $0x1004, %rdi
    mov $0x1005, %r12
    mov $0x1006, %r13
    mov $0x1007, %r14
    mov $0x1008, %r15
    .irp n, 6,7,8,9,10,11,12,13,14,15
    mov $(0x2000 + \n), %rax
    movq %rax, %xmm\n
    .endr
.endm

.macro NONVOL_JUNK
    mov $0xbad0, %rbx
    mov $0xbad1, %rbp
    mov $0xbad2, %rsi
    mov $0xbad3, %rdi
    mov $0xbad4, %r12
    mov $0xbad5, %r13
    mov $0xbad6, %r14
    mov $0xbad7, %r15
    .irp n, 6,7,8,9,10,11,12,13,14,15
    mov $(0xbad00 + \n), %rax
    movq %rax, %xmm\n
    .endr
.endm

/* top3: the frame that accepts. It saves the caller's xmm6-15 (savexmm), sets known values, calls g_callee, and lands at top3_land. */
.globl top3
.globl top3_land
.seh_proc top3
top3:
    .seh_handler h_accept, @except
    push %rbx
    .seh_pushreg %rbx
    push %rbp
    .seh_pushreg %rbp
    push %rsi
    .seh_pushreg %rsi
    push %rdi
    .seh_pushreg %rdi
    push %r12
    .seh_pushreg %r12
    push %r13
    .seh_pushreg %r13
    push %r14
    .seh_pushreg %r14
    push %r15
    .seh_pushreg %r15
    sub $200, %rsp
    .seh_stackalloc 200
    .irp n, 6,7,8,9,10,11,12,13,14,15
    movups %xmm\n, (32 + 16 * (\n - 6))(%rsp)
    .seh_savexmm %xmm\n, (32 + 16 * (\n - 6))
    .endr
    .seh_endprologue
    NONVOL_SET
    mov g_callee(%rip), %rax
    call *%rax
    lea m_back(%rip), %rcx
    call seh_log
top3_land:
    lea m_landed(%rip), %rcx
    call seh_log
    xor %eax, %eax
    cmp $0x1001, %rbx
    jne 9f
    cmp $0x1002, %rbp
    jne 9f
    cmp $0x1003, %rsi
    jne 9f
    cmp $0x1004, %rdi
    jne 9f
    cmp $0x1005, %r12
    jne 9f
    cmp $0x1006, %r13
    jne 9f
    cmp $0x1007, %r14
    jne 9f
    cmp $0x1008, %r15
    jne 9f
    .irp n, 6,7,8,9,10,11,12,13,14,15
    movq %xmm\n, %rax
    cmp $(0x2000 + \n), %rax
    jne 9f
    .endr
    lea m_regs_ok(%rip), %rcx
    jmp 8f
9:  lea m_regs_bad(%rip), %rcx
8:  call seh_log
    .irp n, 6,7,8,9,10,11,12,13,14,15
    movups (32 + 16 * (\n - 6))(%rsp), %xmm\n
    .endr
    add $200, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    ret
.seh_endproc

/* top_nh: a frame without a handler. */
.globl top_nh
.seh_proc top_nh
top_nh:
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    mov g_callee(%rip), %rax
    call *%rax
    nop   /* a call that ends a function body needs a nop: the return address must not look like an epilogue */
    add $40, %rsp
    ret
.seh_endproc

/* mid2: eight pushes, a large alloc, a frame pointer, ten saved xmm; a termination handler. Clobbers everything. */
.globl mid2
.seh_proc mid2
mid2:
    .seh_handler h_term2, @unwind
    push %rbx
    .seh_pushreg %rbx
    push %rbp
    .seh_pushreg %rbp
    push %rsi
    .seh_pushreg %rsi
    push %rdi
    .seh_pushreg %rdi
    push %r12
    .seh_pushreg %r12
    push %r13
    .seh_pushreg %r13
    push %r14
    .seh_pushreg %r14
    push %r15
    .seh_pushreg %r15
    sub $0x2028, %rsp
    .seh_stackalloc 0x2028
    lea 0x20(%rsp), %rbp
    .seh_setframe %rbp, 0x20
    .irp n, 6,7,8,9,10,11,12,13,14,15
    movups %xmm\n, (0x40 + 16 * (\n - 6))(%rsp)
    .seh_savexmm %xmm\n, (0x40 + 16 * (\n - 6))
    .endr
    .seh_endprologue
    NONVOL_JUNK
    mov $0x1008, %rbx     /* rbx is junk-ed too: the unwind must give top3's back */
    mov $0xbad0, %rbx
    lea 0x20(%rsp), %rbp   /* the frame register must stay valid; the unwind gives top3's rbp back from the push */
    call mid1
    movups (0x40)(%rsp), %xmm6
    lea 0x2028(%rsp), %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    ret
.seh_endproc

/* mid1: a small alloc and a saved register (savereg); a termination handler. */
.globl mid1
.seh_proc mid1
mid1:
    .seh_handler h_term1, @unwind
    sub $56, %rsp
    .seh_stackalloc 56
    mov %rbx, 32(%rsp)
    .seh_savereg %rbx, 32
    mov %r12, 40(%rsp)
    .seh_savereg %r12, 40
    .seh_endprologue
    mov $0xbad8, %rbx
    mov $0xbad9, %r12
    call raiser
    mov 32(%rsp), %rbx
    mov 40(%rsp), %r12
    add $56, %rsp
    ret
.seh_endproc

.globl raiser
.seh_proc raiser
raiser:
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    mov $0xE0000001, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_RaiseException(%rip)
    nop
    add $40, %rsp
    ret
.seh_endproc

/* frameB: a cleanup frame. Its handler (first call) goes to frameB_land, which raises again (what _Unwind_Resume does). */
.globl frameB
.globl frameB_land
.seh_proc frameB
frameB:
    .seh_handler h_cleanup, @unwind
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call raiser
    lea m_back(%rip), %rcx
    call seh_log
frameB_land:
    lea m_landB(%rip), %rcx
    call seh_log
    call raiser
    nop
    add $40, %rsp
    ret
.seh_endproc

.globl frameC
.seh_proc frameC
frameC:
    .seh_handler h_inner, @except
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call raiser
    nop
    add $40, %rsp
    ret
.seh_endproc

.globl frameL
.seh_proc frameL
frameL:
    .seh_handler h_lj, @except
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call raiser
    nop
    add $40, %rsp
    ret
.seh_endproc

.globl frameD
.seh_proc frameD
frameD:
    .seh_handler h_always, @except
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call raiser
    nop
    add $40, %rsp
    ret
.seh_endproc

/* recn(n): n frames, then raiser. */
.globl recn
.seh_proc recn
recn:
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    test %ecx, %ecx
    jz 1f
    dec %ecx
    call recn
    jmp 2f
1:  call raiser
    nop
2:  add $40, %rsp
    ret
.seh_endproc


#if defined(S_NEST)
/* ---- S_NEST: nestt (accepts) -> nestm (a termination handler that starts the next unwind) -> raiser ---- */
.globl nestt
.globl nestt_land
.seh_proc nestt
nestt:
    .seh_handler h_acc2, @except
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call nestm
    nop
nestt_land:
    lea m_landed(%rip), %rcx
    call seh_log
    add $40, %rsp
    ret
.seh_endproc

.seh_proc nestm
nestm:
    .seh_handler h_nest, @unwind
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call raiser
    nop
    add $40, %rsp
    ret
.seh_endproc

#endif

#if defined(S_FRR) || defined(S_FRU)
/* ---- S_FRR / S_FRU: topc -> FR_N+1 frames of recn -> raiser. The handler of topc continues (FRR) or unwinds to topc_land (FRU). ---- */
.globl topc
.globl topc_land
.seh_proc topc
topc:
#if defined(S_FRR)
    .seh_handler h_cont, @except
#else
    .seh_handler h_accept, @except
#endif
    sub $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    mov $FR_N, %ecx
    call recn
    nop
topc_land:
    lea m_landed(%rip), %rcx
    call seh_log
    add $40, %rsp
    ret
.seh_endproc

#endif

#if defined(S_CODES)
#ifndef MACH
#define MACH 0
#endif
/* ---- S_CODES: unwind data written by hand (.xdata/.pdata below) for the four codes the assembler's .seh_ directives do not
   make here. Every frame changes registers that top3 checks after the landing; a wrongly decoded code gives "regs BAD". ----
   fxA: push rdi; ALLOC_LARGE (info 1: a 32-bit size) 0x10040, rdi := junk */
.globl fxA
fxA:
    push %rdi
fxA_o1:
    sub $0x10040, %rsp
fxA_o2:
    mov $0xbad3, %edi
    call fxB
    nop
    add $0x10040, %rsp
    pop %rdi
    ret
fxA_end:
/* fxB: ALLOC_LARGE (16-bit form) 0x1028; SAVE_NONVOL_FAR r12 at 0x800(rsp); r12 := junk */
fxB:
    sub $0x1028, %rsp
fxB_o1:
    mov %r12, 0x800(%rsp)
fxB_o2:
    mov $0xbad4, %r12d
    call fxC
    nop
    mov 0x800(%rsp), %r12
    add $0x1028, %rsp
    ret
fxB_end:
/* fxC: ALLOC_LARGE 0x1028; SAVE_XMM128_FAR xmm6 at 0x800(rsp); xmm6 := junk */
fxC:
    sub $0x1028, %rsp
fxC_o1:
    movups %xmm6, 0x800(%rsp)
fxC_o2:
    mov $0xbad06, %eax
    movq %rax, %xmm6
    call fxD
    nop
    movups 0x800(%rsp), %xmm6
    add $0x1028, %rsp
    ret
fxC_end:
/* fxD: builds a machine frame (SS, RSP, RFLAGS, CS, RIP; with MACH=1 an error code below it) whose RIP is its own return
   address and whose RSP is the caller's rsp after the return, then PUSH_MACHFRAME; unwinding it must give both back. */
fxD:
    lea 8(%rsp), %rdx
    mov (%rsp), %rax
    push $0
    push %rdx
    push $0x202
    push $0x33
    push %rax
#if MACH
    push $0x77
#endif
fxD_o1:
#if MACH
    sub $0x28, %rsp
#else
    sub $0x20, %rsp
#endif
fxD_o2:
    call raiser
    nop
#if MACH
    add $0x28, %rsp
    add $0x30, %rsp
#else
    add $0x20, %rsp
    add $0x28, %rsp
#endif
    ret
fxD_end:

.section .xdata$fx, "dr"
.balign 4
fxA_x:
    .byte 1, fxA_o2-fxA, 4, 0
    .byte fxA_o2-fxA, 0x11 ; .long 0x10040       /* ALLOC_LARGE, info 1 */
    .byte fxA_o1-fxA, 0x70                        /* PUSH_NONVOL rdi */
fxB_x:
    .byte 1, fxB_o2-fxB, 5, 0
    .byte fxB_o2-fxB, 0x05 | (12 << 4) ; .long 0x800   /* SAVE_NONVOL_FAR r12 */
    .byte fxB_o1-fxB, 0x01 ; .word 0x1028 / 8          /* ALLOC_LARGE, info 0 */
    .word 0
fxC_x:
    .byte 1, fxC_o2-fxC, 5, 0
    .byte fxC_o2-fxC, 0x09 | (6 << 4) ; .long 0x800    /* SAVE_XMM128_FAR xmm6 */
    .byte fxC_o1-fxC, 0x01 ; .word 0x1028 / 8
    .word 0
fxD_x:
    .byte 1, fxD_o2-fxD, 2, 0
#if MACH
    .byte fxD_o2-fxD, 0x02 | (4 << 4)             /* ALLOC_SMALL 0x28 */
    .byte fxD_o1-fxD, 0x0a | (1 << 4)             /* PUSH_MACHFRAME with an error code */
#else
    .byte fxD_o2-fxD, 0x02 | (3 << 4)             /* ALLOC_SMALL 0x20 */
    .byte fxD_o1-fxD, 0x0a                        /* PUSH_MACHFRAME */
#endif

.section .pdata, "dr"
.balign 4
    .rva fxA, fxA_end, fxA_x
    .rva fxB, fxB_end, fxB_x
    .rva fxC, fxC_end, fxC_x
    .rva fxD, fxD_end, fxD_x
.text
#endif

.section .rdata,"dr"
m_back:    .asciz "BUG: the call returned"
m_landed:  .asciz "landed"
m_regs_ok: .asciz "regs ok"
m_regs_bad:.asciz "regs BAD"
m_landB:   .asciz "landing pad B"

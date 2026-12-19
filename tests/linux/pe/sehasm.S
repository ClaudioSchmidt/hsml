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

.section .rdata,"dr"
m_back:    .asciz "BUG: the call returned"
m_landed:  .asciz "landed"
m_regs_ok: .asciz "regs ok"
m_regs_bad:.asciz "regs BAD"
m_landB:   .asciz "landing pad B"

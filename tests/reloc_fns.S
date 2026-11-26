# test-reloc (tests/reloc.cpp): hand-made functions `int f(int x)` (x in ecx, result in eax), each with one kind of
# instruction the relocator rewrites in its first 5+ bytes. reloc.cpp checks that each really starts with that kind.
    .data
    .p2align 3
reloc_data:
    .quad 1000

    .text
# rip-relative operand: mov rax, [rip + reloc_data]
    .p2align 4
    .globl t_rip
t_rip:
    movq reloc_data(%rip), %rax
    add %ecx, %eax
    ret

# call rel32 first: x * 2 + 7
    .p2align 4
    .globl t_call
t_call:
    call t_call_helper
    add $7, %eax
    ret
t_call_helper:
    lea (%rcx,%rcx), %eax
    ret

# jmp rel32 first (written out: the target is close, the assembler would pick rel8): x + 3
    .p2align 4
    .globl t_jmp32
t_jmp32:
    .byte 0xe9
    .long t_jmp32_to - . - 4
    int3
    int3
    int3

# jmp rel8 ending at +5 (one before it: a jmp ends the moved bytes): x + 4
    .p2align 4
    .globl t_jmp8
t_jmp8:
    lea 4(%rcx), %eax
    jmp 1f
    int3
    int3
1:  ret

# jcc rel8 in the first bytes: x == 0 -> -1, else x + 10
    .p2align 4
    .globl t_jcc8
t_jcc8:
    test %ecx, %ecx
    jz 1f
    lea 10(%rcx), %eax
    ret
1:  mov $-1, %eax
    ret

# jcc rel32 in the first bytes (target > 127 bytes away): x == 0 -> -2, else x + 20
    .p2align 4
    .globl t_jcc32
t_jcc32:
    test %ecx, %ecx
    jz 2f
    lea 20(%rcx), %eax
    ret
    .skip 200, 0xcc
2:  mov $-2, %eax
    ret

# a loop back to +0 inside the moved bytes: counts x down to 0 (x <= 0: x - 1). Moved, the loop must stay in the
# trampoline: the detour runs once per call, not once per round
    .p2align 4
    .globl t_loop0
t_loop0:
    sub $1, %ecx
    jg t_loop0
    mov %ecx, %eax
    ret

# xbegin first (not run: the CPU may lack TSX); only planned and relocated, its abort address checked
    .p2align 4
    .globl t_xbegin
t_xbegin:
    xbegin 1f
    xend
    ret
1:  ret

    .p2align 4
t_jmp32_to:
    lea 3(%rcx), %eax
    ret

#ifdef __ELF__
# (Linux: the stack is not executable; without this note the linker warns)
    .section .note.GNU-stack,"",@progbits
#endif

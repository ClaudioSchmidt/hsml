/* A function in two parts. Part B's unwind info is chained to part A's (flag 4, version byte 0x21), written by hand.
   chn pushes rbx, allocates 32, clobbers rbx and jumps to part B, which calls raiser. */
.text
.globl chn
chn:
    push %rbx
    sub $32, %rsp
    mov $0x1111, %ebx
    jmp chn_b
chn_a_end:
    nop
chn_b:
    call raiser
    nop
    add $32, %rsp
    pop %rbx
    ret
chn_b_end:

.section .xdata$chn, "dr"
.balign 4
chn_xa:
    .byte 1, 5, 2, 0
    .byte 5, 0x32          /* offset 5: alloc small 32 */
    .byte 1, 0x30          /* offset 1: push rbx */
chn_xb:
    .byte 0x21, 0, 0, 0
    .rva chn, chn_a_end, chn_xa

.section .pdata, "dr"
.balign 4
    .rva chn, chn_a_end, chn_xa
    .rva chn_b, chn_b_end, chn_xb

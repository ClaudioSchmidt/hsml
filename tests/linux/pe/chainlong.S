/* A function whose unwind info is chained CHL_N times (build.sh: 32 is the most the loader follows, 33 is refused). The
   chained infos are hand-written, 16 bytes each (header + one RUNTIME_FUNCTION), each pointing at the next; the last one is
   a plain info like chain.S's chn_xa. chl pushes rbx, allocates 32 and calls raiser; its unwinding must give rbx back. */
.text
.globl chl
chl:
    push %rbx
    sub $32, %rsp
    mov $0x1111, %ebx
    call raiser
    nop
    add $32, %rsp
    pop %rbx
    ret
chl_end:

.section .xdata$chl, "dr"
.balign 4
cl_x0:
.rept CHL_N
    .byte 0x21, 0, 0, 0
    .rva chl, chl_end, 1f
1:
.endr
    .byte 1, 5, 2, 0
    .byte 5, 0x32          /* offset 5: alloc small 32 */
    .byte 1, 0x30          /* offset 1: push rbx */

.section .pdata, "dr"
.balign 4
    .rva chl, chl_end, cl_x0

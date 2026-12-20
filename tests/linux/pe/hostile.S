/* (HZ_UNSORT: the linker sorts .pdata, so build.sh swaps the last two entries in the finished DLL.)
   The unwind data of hz_raise, wrong in the way HZ_<n> says: sehdll.cpp S_HZ raises through it and the loader must end the
   process with that reason (check.sh, hostile-seh.tsv). Written by hand (.pdata/.xdata), GNU as syntax. */
.text
.globl hz_raise
hz_raise:
    sub $0x28, %rsp
    xor %ecx, %ecx
    mov $0xE0000001, %ecx
    xor %edx, %edx
    xor %r8d, %r8d
    xor %r9d, %r9d
    call *__imp_RaiseException(%rip)
    nop
    add $0x28, %rsp
    ret
hz_end:
hz_other:                  /* a second function, for the table cases */
    ret
hz_other_end:

#define GOOD_CODES .byte 4, 0x42 ; .word 0   /* one code (alloc 0x28 at offset 4), padded to an even count */
.section .hzx, "dr"   /* its own section: the end of the section is the end of the data (HZ_CNT) */
.balign 4
hz_good:
    .byte 1, 4, 1, 0
    GOOD_CODES
#if defined(HZ_CNT)
    .space 4080            /* hz_info is the last 8 bytes of its page */
#elif defined(HZ_HDRD)
    .space 4084            /* hz_info is the last 4 bytes of its page */
#elif defined(HZ_CHRD)
    .space 4076            /* hz_info is the last 12 bytes of its page */
#endif
hz_info:
#if defined(HZ_CNT)
    .byte 1, 4, 255, 0      /* 255 codes announced, the section ends first */
#elif defined(HZ_HDRD)
    .byte 9, 4, 0, 0       /* EHANDLER, no codes: its 4-byte handler RVA starts where the section ends (build.sh makes .hzx the last section, so
                              nothing is mapped there) */
#elif defined(HZ_CHRD)
    .byte 0x21, 0, 0, 0    /* chained: the 12-byte entry would run 8 bytes over the end of the page */
    .space 8
#elif defined(HZ_VER)
    .byte 2, 4, 1, 0
    GOOD_CODES
#elif defined(HZ_OP)
    .byte 1, 4, 1, 0
    .byte 4, 0x06          /* opcode 6: not an unwind code */
    .word 0
#elif defined(HZ_RSP)
    .byte 1, 4, 1, 0
    .byte 1, 0x40          /* push rsp (register 4) */
    .word 0
#elif defined(HZ_SAVRSP)
    .byte 1, 4, 2, 0
    .byte 4, 0x44          /* SAVE_NONVOL of register 4 (rsp) */
    .word 0
#elif defined(HZ_FPREG)
    .byte 1, 4, 1, 0       /* frame register 0 */
    .byte 4, 0x03          /* SET_FPREG */
    .word 0
#elif defined(HZ_RUN)
    .byte 1, 4, 1, 0
    .byte 4, 0x01          /* ALLOC_LARGE: needs a second slot, there is only one */
    .word 0
#elif defined(HZ_HOUT)
    .byte 9, 4, 1, 0       /* version 1, EHANDLER */
    GOOD_CODES
    .long 0x7ff00000
#elif defined(HZ_HDATA)
    .byte 9, 4, 1, 0
    GOOD_CODES
    .rva hz_info           /* a handler that is data */
#elif defined(HZ_LOOP)
    .byte 0x21, 0, 0, 0    /* chained, to its own entry */
    .rva hz_raise
    .rva hz_end
    .rva hz_info
#elif defined(HZ_CHOUT)
    .byte 0x21, 0, 0, 0
    .long 0x7ff00000, 0x7ff00010, 0x7ff00020
#elif defined(HZ_CHEMPTY)
    .byte 0x21, 0, 0, 0
    .rva hz_raise
    .rva hz_raise
    .rva hz_good
#elif defined(HZ_CHIND)
    .byte 0x21, 0, 0, 0
    .rva hz_raise
    .rva hz_end
    .rva hz_good + 1       /* the chained entry's unwind data has the indirect bit set */
#elif defined(HZ_CHMIS)
    .byte 0x21, 0, 0, 0
    .rva hz_raise
    .rva hz_end
    .rva hz_good + 2       /* misaligned unwind info of the chained entry */
#elif defined(HZ_CHINFOOUT)
    .byte 0x21, 0, 0, 0
    .rva hz_raise
    .rva hz_end
    .long 0x7ff00000
#else
    .byte 1, 4, 1, 0
    GOOD_CODES
#endif

#if defined(HZ_TAMPER)
.section .pdata, "dw"   /* writable: the DLL edits its own table after the loader checked it (S_TAMPER) */
#else
.section .pdata, "dr"
#endif
.balign 4
#if defined(HZ_RVA)
    .rva hz_raise, hz_end
    .long 0x40000000
#elif defined(HZ_INDIRECT)
    .rva hz_raise, hz_end
    .rva hz_info + 1
#elif defined(HZ_MISALIGN)
    .rva hz_raise, hz_end
    .rva hz_info + 2
#elif defined(HZ_EMPTY)
    .rva hz_raise, hz_raise
    .rva hz_info
#elif defined(HZ_OUTCODE)
    .rva hz_raise
    .long 0x01000000
    .rva hz_info
#elif defined(HZ_UNSORT)
    .rva hz_other, hz_other_end
    .rva hz_good
    .rva hz_raise, hz_end
    .rva hz_info
#elif defined(HZ_OVERLAP)
    .rva hz_raise, hz_end
    .rva hz_info
    .rva hz_raise + 8, hz_other_end
    .rva hz_good
#else
    .rva hz_raise, hz_end
    .rva hz_info
#endif

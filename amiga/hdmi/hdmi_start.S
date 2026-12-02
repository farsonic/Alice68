/* SPDX-License-Identifier: GPL-2.0-only
 * videocoreiv.buffer: entry, ROMTag, auto-init table and the register -> C
 * (stack) stubs. Every C function is called as f(base, a0, d0, d1, a1, d2, d3,
 * d4) and returns its answer in d0; gcc keeps d2-d7/a2-a6 as AmigaOS wants. */
        .section .text.start, "ax"
        .globl  _start
_start:
        moveq   #-1, %d0                /* not runnable */
        rts

romtag:
        .short  0x4afc                  /* RTC_MATCHWORD */
        .long   romtag
        .long   endskip
        .byte   0x80                    /* RTF_AUTOINIT */
        .byte   1                       /* version */
        .byte   9                       /* NT_LIBRARY */
        .byte   0                       /* priority */
        .long   lib_name
        .long   lib_idstring
        .long   lib_inittab

/* d0 = library base, a0 = seglist, a6 = SysBase */
        .globl  stub_init
stub_init:
        move.l  %a0, -(%sp)
        move.l  %d0, -(%sp)
        jsr     lib_init
        addq.l  #8, %sp
        rts

.macro  STUB name, cfunc
        .globl  \name
\name:
        move.l  %d4, -(%sp)
        move.l  %d3, -(%sp)
        move.l  %d2, -(%sp)
        move.l  %a1, -(%sp)
        move.l  %d1, -(%sp)
        move.l  %d0, -(%sp)
        move.l  %a0, -(%sp)
        move.l  %a6, -(%sp)
        jsr     \cfunc
        lea     32(%sp), %sp
        rts
.endm

        STUB    stub_open, lib_open
        STUB    stub_close, lib_close
        STUB    stub_expunge, lib_expunge
        STUB    stub_null, lib_null
        STUB    stub_fbopen, fb_open
        STUB    stub_fbclose, fb_close
        STUB    stub_fbgetmode, fb_getmode
        STUB    stub_fbshow, fb_show
        STUB    stub_fbsetpalette, fb_setpalette
        STUB    stub_fbsetvblank, fb_setvblank
        STUB    stub_fbwaitvblank, fb_waitvblank
        STUB    stub_fbsetcursor, fb_setcursor
        STUB    stub_fbmovecursor, fb_movecursor
        STUB    stub_fbflush, fb_flush
        STUB    stub_fbgetdisplay, fb_getdisplay
        STUB    stub_fbsetpower, fb_setpower
        STUB    stub_fbfill, fb_fill
        STUB    stub_fbcopy, fb_copy
        STUB    stub_fbsync, fb_sync
        STUB    stub_fbshowplanes, fb_showplanes
        STUB    stub_fbblend, fb_blend
        STUB    stub_fbblur, fb_blur
        STUB    stub_fbres, fb_res

        .globl  endskip
endskip:

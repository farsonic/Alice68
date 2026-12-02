/* SPDX-License-Identifier: GPL-2.0-only
   C:HDMILog - a Shell command: a0 = the argument string, d0 = its length (dos's convention) */
        .section .text.start, "ax"
        .globl  _start
_start:
        movem.l %d2-%d7/%a2-%a6, -(%sp)
        move.l  %d0, -(%sp)
        move.l  %a0, -(%sp)
        jsr     hdmilog_main
        addq.l  #8, %sp
        movem.l (%sp)+, %d2-%d7/%a2-%a6
        rts

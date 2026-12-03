// SPDX-License-Identifier: GPL-2.0-only
//
// se_scsi.h - the Macintosh SE's NCR 5380 as a SCSI initiator, for the SE board's
// SCSI card (alice_scsi.h). Host-independent: the register accesses and the clock
// come from the caller, so the PC tests drive it against a model of the chip
// (tools/se-test/scsi_test.c). docs/SE-BRINGUP.md, step 23.

#ifndef SE_SCSI_H
#define SE_SCSI_H

#include <stdint.h>

struct SeScsiIo {
    uint8_t (*rd)(int reg);                 // the 5380's register 0-7, read
    void (*wr)(int reg, uint8_t value);     // and written
    uint64_t (*now_us)(void);
};

struct SeScsiCmd {
    int target, lun;
    const uint8_t *cdb;
    int cdb_len;
    int dir;                                // AS_DIR_*
    uint8_t *data;                          // AS_DIR_IN: filled; AS_DIR_OUT: sent
    uint32_t len;
    uint32_t timeout_ms;                    // the longest wait for a REQ (0: 10 s)
    // results
    uint32_t actual;
    int status, message;
    uint32_t us;
    int reset;                              // 1: the bus was reset to end the command
};

// 1 if the bus floats (BSY or SEL asserted at every one of eight reads, 250 us apart, with
// our own 5380 driving nothing), as Aurora68's psmac_board_se.c scsi_bus_floats decides.
// It writes only the mode register and the initiator command register, both 0.
int seScsiBusFloats(const struct SeScsiIo *io, uint8_t *csbs, uint8_t *bsr);

// 1 if the command cannot change a disk (stage 1: read-only)
int seScsiAllowed(const uint8_t *cdb, int cdb_len, int dir);

// Runs one command: arbitration (ID 7), selection without ATN, the phases by programmed
// I/O, until bus free. Returns AS_OK or AS_E_*.
int seScsiRun(const struct SeScsiIo *io, struct SeScsiCmd *c);

#endif

// SPDX-License-Identifier: GPL-2.0-only
//
// alice_scsi.h - Alice68's SCSI card on the SE board: the Macintosh SE's own NCR
// 5380 and the disks on its bus, for AmigaOS (amiga/scsi/alice68scsi.c).
//
// A 64 KB Zorro II I/O board, manufacturer 0x6d73, product 0x6d, serial "SCSI",
// uncached on both sides. The 5380 is on the SE's bus, which only core 2 drives
// (alice_se.c); the board carries one request at a time: the driver writes struct
// as_req and the data to send in the data window, then adds one to req_seq; core 2
// runs the command on the bus (se_scsi.c), writes the results and the data read,
// then sets done_seq to req_seq.
//
// Stage 1 is read-only (the owner's decision, 3 December 2026): the kernel runs
// only commands that cannot change a disk (se_scsi.c seScsiAllowed) and answers
// every other one AS_E_REFUSED without touching the bus. write_ok in the header
// says so, so that a driver can say it before trying.
//
// Shared with the 68k: 32-bit fields only (and the CDB's bytes), in the byte order
// both sides use (Emu68's kernel is big-endian, like the 68k). Version 1.
// docs/SE-BRINGUP.md, step 23.

#ifndef ALICE_SCSI_H
#define ALICE_SCSI_H

#define AS_MANUFACTURER   0x6d73
#define AS_PRODUCT        0x6d
#define AS_BOARD_BYTES    0x10000
#define AS_MAGIC          0x53435349u      // "SCSI"
#define AS_VERSION        1

#define AS_OFF_REQ        0x40             // struct as_req
#define AS_OFF_DATA       0x1000           // the data window
#define AS_DATA_MAX       0x8000           // its size; the kernel takes at most xfer_max of it a request

// the bus (struct as_hdr bus)
#define AS_BUS_UNKNOWN    0                // not looked at yet (the SE's bus is not up)
#define AS_BUS_FREE       1                // terminated and free: the 5380 is used
#define AS_BUS_FLOATING   2                // BSY or SEL read asserted with nobody there: nothing on the
                                           // bus, or no terminator; the 5380 is left alone
#define AS_BUS_OFF        3                // se.scsi=off
#define AS_BUS_NONE       4                // no SE bus (the QEMU bench)

// direction (struct as_req dir)
#define AS_DIR_NONE       0
#define AS_DIR_IN         1                // from the device into the data window
#define AS_DIR_OUT        2                // from the data window to the device

// result (struct as_req result)
#define AS_OK             0                // the command ran; status has the device's status byte
#define AS_E_NOTARGET     1                // nothing answered the selection at that ID
#define AS_E_BUSY         2                // the bus could not be won (arbitration)
#define AS_E_TIMEOUT      3                // the device stopped in the middle (no REQ): the bus was reset
#define AS_E_PHASE        4                // the device asked for a phase the command does not have
                                           // (data out on a read): the bus was reset
#define AS_E_REFUSED      5                // not run: the command could change the disk (read-only stage)
#define AS_E_BUS          6                // not run: the bus is not usable (struct as_hdr bus says why)
#define AS_E_PARAM        7                // not run: a bad target, CDB length, direction or length

struct as_hdr {                             // at 0
    unsigned int magic;                     // AS_MAGIC, written last when the board is ready
    unsigned int version;                   // AS_VERSION
    unsigned int bus;                       // AS_BUS_*
    unsigned int xfer_max;                  // most data bytes one request may move
    unsigned int write_ok;                  // 0: read-only (commands that write are refused)
    unsigned int our_id;                    // the SE's SCSI ID on the bus (7)
    unsigned int commands;                  // commands run on the bus
    unsigned int errors;                    // of those, the ones that did not end with AS_OK
    unsigned int req_seq;                   // the driver: one more when a request is in struct as_req
    unsigned int done_seq;                  // the kernel: = req_seq when that request is done
    unsigned int resets;                    // bus resets the kernel made (after a device stopped)
    unsigned int pad[5];
};

struct as_req {                             // at AS_OFF_REQ
    unsigned int target;                    // SCSI ID 0-7, not our_id
    unsigned int lun;                       // 0-7 (in the CDB's byte 1 as well, as SCSI-1 wants)
    unsigned int cdb_len;                   // 6, 10 or 12
    unsigned char cdb[16];
    unsigned int dir;                       // AS_DIR_*
    unsigned int len;                       // data bytes, at most xfer_max
    unsigned int timeout_ms;                // the longest wait for the device's REQ; 0: 10 s
    // results, written by the kernel before done_seq
    unsigned int result;                    // AS_OK or AS_E_*
    unsigned int status;                    // the status byte (AS_OK only): 0 good, 2 check condition, 8 busy
    unsigned int actual;                    // data bytes moved
    unsigned int message;                   // the last message in (0: command complete)
    unsigned int us;                        // microseconds from selection to bus free
    unsigned int pad[3];
};

#endif

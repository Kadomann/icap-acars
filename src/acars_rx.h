/* SPDX-License-Identifier: GPL-3.0-or-later
 * acars_rx.h - ACARS (ARINC 618, VHF "plain old ACARS") receiver for 8 kHz AM audio:
 * 2400 bit/s MSK demodulator (1200 / 2400 Hz tones), frame sync, odd parity, CRC-16 and
 * small-error correction.  Freestanding C, float, no allocation.
 * Copyright (c) 2026 ACARS app contributors.
 *
 * The demodulator follows the coherent MSK receiver described for acarsdec by Thierry Leconte
 * (carrier PLL at 1800 Hz, bit clock derived from the carrier phase, half-cosine matched filter),
 * re-implemented here for an 8000 Hz input with a table oscillator. */
#ifndef ACARS_RX_H
#define ACARS_RX_H
#include <stdint.h>

#define ACARS_FS      8000
#define ACARS_MAXBLK  252            /* bytes between SOH and the CRC (incl. the final ETX/ETB) */
#define ACARS_FLEN    ((ACARS_FS / 1200) + 1)
#define ACARS_OVS     12
#define ACARS_HLEN    (ACARS_FLEN * ACARS_OVS + 1)

typedef struct {
    uint8_t txt[ACARS_MAXBLK + 1];   /* parity stripped, NUL terminated; txt[len-1] = ETX/ETB */
    int     len;
    int     fixed;                   /* number of corrected bytes (0 = clean)               */
    int     lvl_db;                  /* signal level, dB (relative, matched-filter output)   */
} acars_blk_t;

typedef void (*acars_blk_cb)(void *ctx, const acars_blk_t *blk);

typedef struct {
    /* demodulator */
    float   ph, clk, df;             /* NCO phase, bit clock phase (rad), PLL correction (rad/sample) */
    float   ire[ACARS_FLEN], iim[ACARS_FLEN];
    int     idx;
    unsigned sym, sgn;               /* MSK bit counters: I/Q axis alternation, sign pattern   */
    uint16_t hunt[4];                /* SYN search in the other axis / sign assignments        */
    float   lvlsum; int lvlcnt;
    /* framer */
    uint8_t outbits; int nbits; int state; int perr;
    uint8_t raw[ACARS_MAXBLK + 2];
    int     rlen;
    uint8_t crc[2];
    /* statistics */
    uint32_t n_ok, n_crc, n_sync;
    acars_blk_cb cb; void *ctx;
} acars_rx_t;

void acars_rx_init(acars_rx_t *rx, acars_blk_cb cb, void *ctx);
void acars_rx_feed(acars_rx_t *rx, const int16_t *s, int n);

/* The bit clock is tied to the carrier loop, whose lock points are 90 degrees apart = 1/3 bit of
 * timing; a steady pre-key tone cannot tell them apart.  acars_dec runs ACARS_NDEM receivers whose
 * clocks start 1/4 of a bit apart, so one of them samples near the bit centre, and passes each block
 * on once: of the copies the receivers produce, the one with the fewest repaired bytes. */
#define ACARS_NDEM 4
typedef struct {
    acars_rx_t  rx[ACARS_NDEM];
    uint32_t    nsamp;               /* samples fed so far                                   */
    acars_blk_t pend;                /* best copy of the latest block, passed on after 100 ms */
    uint32_t    pend_t; int have;
    uint32_t    n_ok, n_dup;
    uint32_t    n_burst;             /* transmissions whose SYN SYN SOH was found (decoded or not) */
    uint32_t    sync_seen, burst_t;
    acars_blk_cb cb; void *ctx;
} acars_dec_t;

void acars_dec_init(acars_dec_t *d, acars_blk_cb cb, void *ctx);
void acars_dec_feed(acars_dec_t *d, const int16_t *s, int n);
/* 1 while one of the receivers is inside a block (keep SD-card work out of that time) */
int  acars_dec_busy(const acars_dec_t *d);

/* CRC-16 used by ACARS (reflected 0x8408, init 0) - exported for the tests / encoder */
uint16_t acars_crc(const uint8_t *p, int n, uint16_t crc);

#endif

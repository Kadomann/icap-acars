/* SPDX-License-Identifier: GPL-3.0-or-later
 * acars_rx.c - ACARS MSK demodulator, framer and error correction for 8 kHz audio.
 * Copyright (c) 2026 ACARS app contributors.  See acars_rx.h. */
#include "acars_rx.h"
#include "util.h"

#define SYN  0x16
#define SOH  0x01
#define ETX  0x83          /* with odd parity bit */
#define ETB  0x97
#define DEL  0x7f
#define MAXPERR 2          /* bytes with a parity error that are repaired (8^n CRC trials) */

enum { S_WSYN, S_SYN2, S_SOH, S_TXT, S_CRC1, S_CRC2, S_END };

/* ---- tables (shared by all receivers, built once) ------------------------- */
#define NCO_BITS 10
#define NCO_N    (1 << NCO_BITS)
static float    cos_tab[NCO_N];
static float    hflt[ACARS_HLEN];
static uint16_t crc_tab[256];
static uint16_t syn_tab[(ACARS_MAXBLK + 2) * 8];
static int      tabs_ready;

/* carrier loop, updated once per bit: PLLGA while searching for SYN SYN, PLLG inside a block
 * (tuned with test/gen_acars.py over SNR 8..20 dB, 2.7..3.4 kHz AF bandwidth, +-300 ppm) */
#ifdef ACARS_TUNE
float acars_pllg = 0.0025f, acars_pllc = 0.52f, acars_pllga = 0.004f;
#define PLLG acars_pllg
#define PLLC acars_pllc
#define PLLGA acars_pllga
#else
#define PLLG  0.0025f
#define PLLC  0.52f
#define PLLGA 0.004f
#endif

static uint16_t crc_byte(uint16_t crc, uint8_t c) { return (uint16_t)((crc >> 8) ^ crc_tab[(crc ^ c) & 0xffu]); }

uint16_t acars_crc(const uint8_t *p, int n, uint16_t crc)
{
    while (n-- > 0) crc = crc_byte(crc, *p++);
    return crc;
}

static void build_tables(void)
{
    for (int i = 0; i < NCO_N; i++) cos_tab[i] = m_cos(2.0f * M_PIf * (float)i / NCO_N);
    for (int i = 0; i < ACARS_HLEN; i++) {
        float t = (float)(i - (ACARS_HLEN - 1) / 2) / (float)(ACARS_FS * ACARS_OVS);
        float h = m_cos(2.0f * M_PIf * 600.0f * t);
        hflt[i] = h > 0.0f ? h : 0.0f;
    }
    for (int i = 0; i < 256; i++) {
        uint16_t c = (uint16_t)i;
        for (int b = 0; b < 8; b++) c = (c & 1u) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1);
        crc_tab[i] = c;
    }
    /* syndrome of a single bit error: bit i of a byte followed by d more bytes (CRC bytes included) */
    for (int d = 0; d < ACARS_MAXBLK + 2; d++)
        for (int i = 0; i < 8; i++) {
            uint16_t c = crc_byte(0, (uint8_t)(1u << i));
            for (int k = 0; k < d; k++) c = crc_byte(c, 0);
            syn_tab[d * 8 + i] = c;
        }
    tabs_ready = 1;
}

static int parity_odd(uint8_t c)
{
    c ^= c >> 4; c ^= c >> 2; c ^= c >> 1;
    return c & 1;
}

/* ---- error correction ----------------------------------------------------- */

static int crc_residual_ok(uint16_t crc)
{
    if (!crc) return 1;
    for (int i = 0; i < 16; i++) if (syn_tab[i] == crc) return 1;   /* single bit error in the CRC bytes */
    return 0;
}

/* flip one bit in each byte with a parity error (positions pr[0..pn-1]); recursive, at most 8^3 tries */
static int fix_parity(uint8_t *t, int len, uint16_t crc, const int *pr, int pn)
{
    if (pn == 0) return crc == 0;                 /* repaired bytes: the CRC must match exactly */
    int d = len - pr[0] + 1;
    for (int i = 0; i < 8; i++)
        if (fix_parity(t, len, (uint16_t)(crc ^ syn_tab[d * 8 + i]), pr + 1, pn - 1)) {
            t[pr[0]] ^= (uint8_t)(1u << i);
            return 1;
        }
    return 0;
}

/* no parity error but a CRC error: a double bit error inside one byte */
static int fix_double(uint8_t *t, int len, uint16_t crc)
{
    if (crc_residual_ok(crc)) return 1;
    for (int k = 0; k < len; k++) {
        int d = (len - k + 1) * 8;
        for (int i = 0; i < 8; i++)
            for (int j = i + 1; j < 8; j++)
                if ((crc ^ syn_tab[d + i] ^ syn_tab[d + j]) == 0) {
                    t[k] ^= (uint8_t)((1u << i) | (1u << j));
                    return 1;
                }
    }
    return 0;
}

static void block_done(acars_rx_t *rx)
{
    acars_blk_t b;
    int len = rx->rlen, pn = 0, pr[MAXPERR];
    if (len < 13) return;
    memcpy(b.txt, rx->raw, (size_t)len);
    /* byte 12 is STX or ETX: force the bits they share, the rest decides */
    b.txt[12] &= (uint8_t)(ETX | 0x02);
    b.txt[12] |= (uint8_t)(ETX & 0x02);
    for (int i = 0; i < len; i++)
        if (!parity_odd(b.txt[i])) { if (pn < MAXPERR) pr[pn] = i; pn++; }
    if (pn > MAXPERR) { rx->n_crc++; return; }
    uint16_t crc = acars_crc(b.txt, len, 0);
    crc = crc_byte(crc, rx->crc[0]);
    crc = crc_byte(crc, rx->crc[1]);
    int ok = pn ? fix_parity(b.txt, len, crc, pr, pn) : fix_double(b.txt, len, crc);
    if (!ok) { rx->n_crc++; return; }
    int fixed = pn ? pn : (crc ? 1 : 0);
    for (int i = 0; i < len; i++) {
        if (!parity_odd(b.txt[i])) { rx->n_crc++; return; }
        b.txt[i] &= 0x7fu;
    }
    b.txt[len] = 0;
    b.len = len;
    b.fixed = fixed;
    {
        float m = rx->lvlcnt ? rx->lvlsum / (float)rx->lvlcnt : 1e-9f;
        /* 10*log10(m) without libm: log2 from the float exponent + mantissa polynomial */
        union { float f; uint32_t u; } v = { m > 1e-12f ? m : 1e-12f };
        float e = (float)((int)((v.u >> 23) & 0xffu) - 127);
        v.u = (v.u & 0x007fffffu) | 0x3f800000u;
        float x = v.f;                                      /* 1..2 */
        float l2 = e + (-1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * x) * x) * x) * x);
        b.lvl_db = (int)(3.0103f * l2 + (l2 < 0 ? -0.5f : 0.5f));
    }
    rx->n_ok++;
    if (rx->cb) rx->cb(rx->ctx, &b);
}

static void frame_reset(acars_rx_t *rx)
{
    rx->state = S_WSYN;
    rx->df = 0.0f;
    rx->nbits = 8;
    for (int h = 0; h < 4; h++) rx->hunt[h] = 0;
}

static void frame_byte(acars_rx_t *rx)
{
    uint8_t r = rx->outbits;
    switch (rx->state) {
    case S_WSYN:                                           /* SYN SYN is searched in acars_rx_feed */
        rx->nbits = 1;
        return;
    case S_SYN2:
        if (r == SYN) { rx->state = S_SOH; rx->nbits = 8; return; }
        if (r == (uint8_t)~SYN) { rx->sgn ^= 2u; rx->nbits = 8; return; }
        frame_reset(rx);
        return;
    case S_SOH:
        if (r == SOH) {
            rx->state = S_TXT; rx->rlen = 0; rx->perr = 0; rx->nbits = 8;
            rx->lvlsum = 0.0f; rx->lvlcnt = 0; rx->n_sync++;
            return;
        }
        frame_reset(rx);
        return;
    case S_TXT:
        rx->raw[rx->rlen++] = r;
        if (!parity_odd(r) && ++rx->perr > MAXPERR + 2) { rx->n_crc++; frame_reset(rx); return; }
        if (r == ETX || r == ETB) { rx->state = S_CRC1; rx->nbits = 8; return; }
        if (rx->rlen > 20 && r == DEL) {                   /* missed the (damaged) ETX: ... xTX CRC CRC DEL */
            rx->rlen -= 3;                                 /* the damaged ETX stays the last byte; the */
            rx->crc[0] = rx->raw[rx->rlen];                /* parity / CRC repair may still fix it      */
            rx->crc[1] = rx->raw[rx->rlen + 1];
            block_done(rx);
            rx->state = S_END; rx->nbits = 8;
            return;
        }
        if (rx->rlen >= ACARS_MAXBLK) { rx->n_crc++; frame_reset(rx); return; }
        rx->nbits = 8;
        return;
    case S_CRC1:
        rx->crc[0] = r; rx->state = S_CRC2; rx->nbits = 8;
        return;
    case S_CRC2:
        rx->crc[1] = r;
        block_done(rx);
        rx->state = S_END; rx->nbits = 8;
        return;
    default:
        frame_reset(rx);
        rx->nbits = 8;
        return;
    }
}

#ifdef ACARS_DEBUG_BITS
#include <stdio.h>
#endif
static void put_bit(acars_rx_t *rx, float v)
{
#ifdef ACARS_DEBUG_BITS
    putchar(v > 0.0f ? '1' : '0');
#endif
    rx->outbits >>= 1;
    if (v > 0.0f) rx->outbits |= 0x80u;
    if (--rx->nbits <= 0) frame_byte(rx);
}

void acars_rx_init(acars_rx_t *rx, acars_blk_cb cb, void *ctx)
{
    if (!tabs_ready) build_tables();
    memset(rx, 0, sizeof *rx);
    rx->cb = cb; rx->ctx = ctx;
    rx->nbits = 8;
    rx->state = S_WSYN;
}

void acars_rx_feed(acars_rx_t *rx, const int16_t *s, int n)
{
    const float w0 = 2.0f * M_PIf * 1800.0f / ACARS_FS;
    const float twopi = 2.0f * M_PIf, k_idx = (float)NCO_N / (2.0f * M_PIf);
    const float t32 = 1.5f * M_PIf;
    float ph = rx->ph;
    int idx = rx->idx;

    for (int i = 0; i < n; i++) {
        float st = w0 + rx->df;
        ph += st;
        if (ph >= twopi) ph -= twopi;
        if (ph < 0.0f) ph += twopi;

        /* mix down by the 1800 Hz NCO: in * exp(-j ph) */
        float in = (float)s[i] * (1.0f / 32768.0f);
        int ti = (int)(ph * k_idx) & (NCO_N - 1);
        rx->ire[idx] = in * cos_tab[ti];
        rx->iim[idx] = -in * cos_tab[(ti - NCO_N / 4) & (NCO_N - 1)];   /* -sin */
        idx = idx + 1 == ACARS_FLEN ? 0 : idx + 1;

        /* bit clock: one bit per 3/4 cycle of the 1800 Hz carrier */
        rx->clk += st;
        if (rx->clk >= t32 - 0.5f * st) {
            rx->clk -= t32;
            int o = (int)((float)ACARS_OVS * (rx->clk / st + 0.5f));
            if (o > ACARS_OVS) o = ACARS_OVS;
            if (o < 0) o = 0;
            float vr = 0.0f, vi = 0.0f;
            for (int j = 0, k = idx; j < ACARS_FLEN; j++, o += ACARS_OVS) {
                vr += hflt[o] * rx->ire[k];
                vi += hflt[o] * rx->iim[k];
                k = k + 1 == ACARS_FLEN ? 0 : k + 1;
            }
            float lvl = m_sqrt(vr * vr + vi * vi);
            float inv = 1.0f / (lvl + 1e-8f);
            vr *= inv; vi *= inv;
            rx->lvlsum += lvl * lvl * 0.25f; rx->lvlcnt++;

            /* bit decision: the axis (I/Q) alternates every bit, the sign every second bit */
            float vo, dphi;
            if (rx->sym & 1u) { vo = vi; dphi = vo >= 0.0f ? -vr : vr; }
            else              { vo = vr; dphi = vo >= 0.0f ? vi : -vi; }
            if (rx->state == S_WSYN) {
                /* search SYN SYN (16 bits, either polarity) in all four axis / sign assignments: the
                 * carrier loop can also rest at +-90 degrees, where the data sit on the other axis.
                 * The first assignment that shows SYN SYN is taken; the loop then pulls in on it. */
                rx->nbits = 8;
                for (unsigned h = 0; h < 4; h++) {
                    unsigned da = h & 1u, ds = h >> 1;
                    float v = ((rx->sym + da) & 1u) ? vi : vr;
                    if ((rx->sgn + ds) & 2u) v = -v;
                    uint16_t r = rx->hunt[h] = (uint16_t)((rx->hunt[h] >> 1) | (v > 0.0f ? 0x8000u : 0u));
                    if (r == 0x1616u || r == (uint16_t)~0x1616u) {
                        if (r != 0x1616u) rx->sgn ^= 2u;
                        rx->sym += da; rx->sgn += ds;
                        rx->state = S_SOH;
                        break;
                    }
                }
            } else {
                put_bit(rx, (rx->sgn & 2u) ? -vo : vo);
            }
            rx->sym++; rx->sgn++;
            rx->df = PLLC * rx->df + (1.0f - PLLC) * (rx->state == S_WSYN ? PLLGA : PLLG) * dphi;
        }
    }
    rx->ph = ph;
    rx->idx = idx;
}

/* ---- several receivers with staggered clocks; of the copies of one block the cleanest is kept --- */
#define DEC_SAME  (ACARS_FS / 10)        /* blocks that end within 100 ms are the same transmission */

static void dec_flush(acars_dec_t *d)
{
    if (!d->have) return;
    d->have = 0;
    d->n_ok++;
    if (d->cb) d->cb(d->ctx, &d->pend);
}

static void dec_blk(void *ctx, const acars_blk_t *b)
{
    acars_dec_t *d = ctx;
    if (d->have && d->nsamp - d->pend_t < DEC_SAME) {
        d->n_dup++;
        if (b->fixed < d->pend.fixed) d->pend = *b;   /* fewer repaired bytes wins */
        return;
    }
    dec_flush(d);
    d->pend = *b;
    d->pend_t = d->nsamp;
    d->have = 1;
}

void acars_dec_init(acars_dec_t *d, acars_blk_cb cb, void *ctx)
{
    memset(d, 0, sizeof *d);
    d->cb = cb; d->ctx = ctx;
    d->burst_t = 0x80000000u;
    for (int i = 0; i < ACARS_NDEM; i++) {
        acars_rx_init(&d->rx[i], dec_blk, d);
        d->rx[i].clk = (float)i * (1.5f * M_PIf / ACARS_NDEM);
    }
}

void acars_dec_feed(acars_dec_t *d, const int16_t *s, int n)
{
    while (n > 0) {                                    /* small chunks: block end times are judged per chunk */
        int m = n > 40 ? 40 : n;
        d->nsamp += (uint32_t)m;
        uint32_t sy = 0;
        for (int i = 0; i < ACARS_NDEM; i++) { acars_rx_feed(&d->rx[i], s, m); sy += d->rx[i].n_sync; }
        if (sy != d->sync_seen) {                      /* a receiver found SYN SYN SOH */
            if (d->nsamp - d->burst_t > ACARS_FS / 5) d->n_burst++;
            d->burst_t = d->nsamp;
            d->sync_seen = sy;
        }
        s += m; n -= m;
        if (d->have && d->nsamp - d->pend_t >= DEC_SAME) dec_flush(d);
    }
}

int acars_dec_busy(const acars_dec_t *d)
{
    for (int i = 0; i < ACARS_NDEM; i++) if (d->rx[i].state >= S_TXT && d->rx[i].state <= S_CRC2) return 1;
    return d->have;
}

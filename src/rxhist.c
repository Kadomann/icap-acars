/* SPDX-License-Identifier: GPL-3.0-or-later
 * rxhist.c - aircraft into the radio's RX History via @DVHDR / @DVSD (see rxhist.h).
 * Copyright (c) 2026 ACARS app contributors. */
#include "icap.h"
#include "rxhist.h"
#include "util.h"

#define QN 8

typedef struct {
    char call[9];              /* D-STAR caller field (8, blank padded) */
    char line[120];            /* complete D-PRS line incl. "$$CRCxxxx," and CR, or "" */
} rxh_item_t;

static rxh_item_t q[QN];
static int qh, qn;                         /* head index, count */
static int st;                             /* 0 idle, 1 header sent - wait, 2 sending slow data */
static int sent;                           /* bytes of q[qh].line already given to @DVSD */
static unsigned t_st;

/* one virtual-file transaction: open (the open itself acts), read the answer line */
static int vf(const char *name, char *ans, int cap)
{
    int fd = icap_open(name, ICAP_O_READ);
    if (fd < 0) { ans[0] = 0; return fd; }
    int n = icap_read(fd, ans, (uint32_t)(cap - 1));
    icap_close(fd);
    ans[n > 0 ? n : 0] = 0;
    return n > 0 ? n : 0;
}

int rxh_probe(void)
{
    char b[96];
    return vf("@RADIO", b, sizeof b) > 0;
}

/* CRC-CCITT as used by D-PRS: reflected 0x8408, init 0xFFFF, result inverted */
static uint16_t dprs_crc(const char *s)
{
    uint16_t c = 0xffffu;
    for (; *s; s++) {
        c ^= (uint8_t)*s;
        for (int i = 0; i < 8; i++) c = (c & 1u) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

/* degrees -> APRS "DDMM.mmN" / "DDDMM.mmE" */
static char *aprs_coord(char *d, float v, int lon)
{
    char h = lon ? (v < 0 ? 'W' : 'E') : (v < 0 ? 'S' : 'N');
    if (v < 0) v = -v;
    int deg = (int)v;
    int hm = (int)((v - (float)deg) * 6000.0f + 0.5f);    /* hundredths of minutes */
    if (hm >= 6000) { deg++; hm -= 6000; }
    d = u_decw(d, (uint32_t)deg, lon ? 3 : 2, '0');
    d = u_decw(d, (uint32_t)(hm / 100), 2, '0');
    *d++ = '.';
    d = u_decw(d, (uint32_t)(hm % 100), 2, '0');
    *d++ = h; *d = 0;
    return d;
}

void rxh_queue(const char *id, const char *comment, int has_pos, float lat, float lon, int alt_ft)
{
    char call[9];
    int k = 0;
    for (const char *p = id; *p && k < 8; p++)          /* D-STAR / APRS call: letters and digits only */
        if ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')) call[k++] = *p;
    if (!k) return;
    call[k] = 0;
    /* replace an entry of the same aircraft that was not handed over yet */
    int slot = -1;
    for (int i = 0; i < qn; i++) {
        int j = (qh + i) % QN;
        if ((i || st == 0) && !u_strncmp(q[j].call, call, 9)) { slot = j; break; }
    }
    if (slot < 0) {
        if (qn == QN) { qh = (qh + 1) % QN; qn--; if (st) { st = 0; } }   /* full: drop the oldest */
        slot = (qh + qn) % QN;
        qn++;
    }
    rxh_item_t *e = &q[slot];
    u_cpy(e->call, call);
    e->line[0] = 0;
    if (has_pos) {
        char body[100], *p = body;
        p = u_cpy(p, call);
        p = u_cpy(p, ">API705,DSTAR*:!");
        p = aprs_coord(p, lat, 0);
        *p++ = '/';
        p = aprs_coord(p, lon, 1);
        *p++ = '^';                                       /* symbol: large aircraft */
        if (alt_ft >= 0 && alt_ft < 999999) { p = u_cpy(p, "/A="); p = u_decw(p, (uint32_t)alt_ft, 6, '0'); }
        if (comment && *comment) { *p++ = ' '; p = u_ncpy(p, comment, 40); }
        *p++ = '\r'; *p = 0;
        char *l = u_cpy(e->line, "$$CRC");
        l = u_hex(l, dprs_crc(body), 4);
        *l++ = ',';
        u_cpy(l, body);
    }
}

int rxh_pending(void) { return qn; }

static int radio_free(void)
{
    char b[96];
    if (vf("@RADIO", b, sizeof b) <= 0) return -1;
    if (u_field(b, "dv", 0)) return 0;                   /* MAIN in DV: the D-STAR path is the radio's */
    return u_field(b, "dvhdr", 0) ? 0 : 1;               /* previous header still pending */
}

void rxh_poll(unsigned now)
{
    char name[16 + 2 * 99 + 4], ans[48];
    if (!qn) return;
    rxh_item_t *e = &q[qh];
    if (st == 0) {
        if (radio_free() != 1) return;
        /* caller 8 + note 4, RPT1 8, RPT2 8, called 8 = 36 characters */
        char *p = u_cpy(name, "@DVHDR ");
        char *h = p;
        p = u_cpy(p, e->call); p = u_pad(p, h, 8);
        p = u_cpy(p, "ACRS");
        p = u_cpy(p, "DIRECT  DIRECT  CQCQCQ  ");
        int r = vf(name, ans, sizeof ans);
        if (r > 0 && u_field(ans, "r", 0) == 1) { st = 1; t_st = now; sent = 0; }
        else if (r < 0 && r != ICAP_E_BUSY) { qh = (qh + 1) % QN; qn--; }   /* refused: drop it */
        return;
    }
    if (st == 1) {                                        /* wait until the radio took the header */
        int f = radio_free();
        if (f == 1 || now - t_st > 5000u) {
            if (!e->line[0] || f != 1) { st = 0; qh = (qh + 1) % QN; qn--; return; }
            st = 2;
        }
        return;
    }
    /* st == 2: slow data, at most 99 bytes per open */
    int len = u_strlen(e->line), n = len - sent;
    if (n > 99) n = 99;
    char *p = u_cpy(name, "@DVSD ");
    for (int i = 0; i < n; i++) p = u_hex(p, (uint8_t)e->line[sent + i], 2);
    int r = vf(name, ans, sizeof ans);
    int took = r > 0 ? u_field(ans, "r", -1) : -1;
    if (took > 0) sent += took;
    if (sent >= len || (took < 0 && now - t_st > 10000u)) { st = 0; qh = (qh + 1) % QN; qn--; }
}

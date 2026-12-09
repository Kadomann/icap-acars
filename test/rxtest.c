/* SPDX-License-Identifier: GPL-3.0-or-later
 * rxtest.c - host test: run the ACARS receiver over a 8 kHz mono 16-bit WAV file and print every
 * block (raw) and the parsed message.  Build: see test/run_tests.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "acars_rx.h"
#include "acars_msg.h"

static int nblk;

static void on_blk(void *ctx, const acars_blk_t *b)
{
    (void)ctx;
    acars_msg_t m;
    char line[512];
    nblk++;
    if (acars_msg_parse(b, &m) < 0) { printf("BLK unparsable len=%d\n", b->len); return; }
    acars_msg_format_head(&m, line, sizeof line);
    printf("MSG %s lvl=%d fix=%d\n", line, b->lvl_db, b->fixed);
    if (m.text[0]) printf("    text: %s\n", m.text);
    char dep[5], arr[5];
    if (acars_msg_route(&m, dep, arr)) printf("    route: %s > %s\n", dep[0] ? dep : "?", arr[0] ? arr : "?");
    acars_pos_t p;
    if (acars_msg_position(&m, &p)) printf("    pos: %.4f %.4f alt=%d src=%s\n", p.lat, p.lon, p.alt_ft, p.src);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: rxtest file.wav\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    unsigned char h[44];
    if (fread(h, 1, 44, f) != 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { fprintf(stderr, "not a WAV\n"); return 2; }
    /* find the data chunk */
    fseek(f, 12, SEEK_SET);
    unsigned rate = 0, ch = 0;
    for (;;) {
        unsigned char c[8];
        if (fread(c, 1, 8, f) != 8) { fprintf(stderr, "no data chunk\n"); return 2; }
        unsigned sz = c[4] | c[5] << 8 | c[6] << 16 | (unsigned)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            unsigned char fm[64] = { 0 };
            if (fread(fm, 1, sz < 64 ? sz : 64, f) < 8) { fprintf(stderr, "bad fmt\n"); return 2; }
            if (sz > 64) fseek(f, sz - 64, SEEK_CUR);
            ch = fm[2] | fm[3] << 8; rate = fm[4] | fm[5] << 8 | fm[6] << 16 | (unsigned)fm[7] << 24;
        } else if (!memcmp(c, "data", 4)) break;
        else fseek(f, sz, SEEK_CUR);
    }
    if (rate != 8000 || ch != 1) { fprintf(stderr, "need 8000 Hz mono (got %u Hz, %u ch)\n", rate, ch); return 2; }
#ifdef ACARS_TUNE
    extern float acars_pllg, acars_pllc, acars_pllga;
    if (getenv("PLLGA")) acars_pllga = (float)atof(getenv("PLLGA"));
    if (getenv("PLLG")) acars_pllg = (float)atof(getenv("PLLG"));
    if (getenv("PLLC")) acars_pllc = (float)atof(getenv("PLLC"));
#endif
    static acars_dec_t dec;
    acars_dec_init(&dec, on_blk, NULL);
    int16_t buf[160];
    size_t n;
    while ((n = fread(buf, 2, 160, f)) > 0) acars_dec_feed(&dec, buf, (int)n);
    unsigned sy = 0, cf = 0;
    for (int i = 0; i < ACARS_NDEM; i++) { sy += dec.rx[i].n_sync; cf += dec.rx[i].n_crc; }
    printf("blocks=%d sync=%u crcfail=%u dup=%u\n", nblk, sy, cf, dec.n_dup);
    return 0;
}

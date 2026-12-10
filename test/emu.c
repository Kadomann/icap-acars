/* SPDX-License-Identifier: GPL-3.0-or-later
 * emu.c - host stand-in for the ICAP loader: runs ACARS.APP's app_main() on a PC with the receive
 * audio taken from a 8 kHz mono WAV file, on a virtual clock (sleep_ms advances time, audio arrives
 * at 8000 samples per virtual second).  Prints the window, the DECODE lines and the @DVHDR / @DVSD
 * hand-overs; the app folder is the directory given with -d (default ./emu_sd).
 *
 *   emu file.wav [-d dir] [-nopos] [-old]      (-old: firmware without the v17 virtual files) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "icap.h"

int app_main(const struct icap_svc *svc);

static int16_t *pcm; static long npcm, consumed;
static uint32_t vt;                       /* virtual ms */
static char lines[8][128];
static const char *dir = "emu_sd";
static int nopos, oldfw, verbose;

static void e_print(const char *s) { printf("PRINT %s\n", s); }
static void e_set_line(int l, const char *s)
{
    if (l < 0 || l > 7) return;
    if (strcmp(lines[l], s)) {
        snprintf(lines[l], sizeof lines[l], "%s", s);
        if (verbose) printf("[%7.2f] L%d %s\n", vt / 1000.0, l, s);
    }
}
static void e_clear(void) { memset(lines, 0, sizeof lines); }

/* files: real ones in dir, virtual ones as memory buffers */
typedef struct { int used; FILE *f; char vbuf[256]; int vlen, vpos; } efile_t;
static efile_t fds[4];

static int vanswer(const char *name, char *out)
{
    if (!strcmp(name, "@FREQ")) return sprintf(out, "f=131725000 usb=0 rx=main trv=0\n");
    if (!strcmp(name, "@MYCALL")) return sprintf(out, "DL1ABC\n");
    if (oldfw) return -1;
    if (!strcmp(name, "@MYPOS")) return sprintf(out, nopos ? "lat=- lon=- valid=0 manual=0\n" : "lat=5003.000N lon=00834.000E valid=1 manual=0\n");
    if (!strcmp(name, "@RADIO")) return sprintf(out, "mode=2 data=0 fm=0 dv=0 busy=1 rx=0 dvhdr=0 gpstx=0\n");
    if (!strncmp(name, "@DVHDR ", 7)) {
        int n = (int)strlen(name + 7);
        printf("[%7.2f] DVHDR \"%s\" (%d chars)\n", vt / 1000.0, name + 7, n);
        return sprintf(out, n == 36 ? "r=1\n" : "r=-1\n");
    }
    if (!strncmp(name, "@DVSD ", 6)) {
        const char *h = name + 6; char txt[128]; int n = 0;
        while (h[0] && h[1] && n < 127) { unsigned v; sscanf(h, "%2x", &v); txt[n++] = (char)v; h += 2; }
        txt[n] = 0;
        for (int i = 0; i < n; i++) if (txt[i] == '\r') txt[i] = '|';
        printf("[%7.2f] DVSD  \"%s\"\n", vt / 1000.0, txt);
        return sprintf(out, "r=%d\n", n);
    }
    return -1;
}

static int e_open(const char *name, int mode)
{
    int i;
    for (i = 0; i < 4 && fds[i].used; i++) {}
    if (i == 4) return ICAP_E_NOFD;
    memset(&fds[i], 0, sizeof fds[i]);
    if (name[0] == '@') {
        int n = vanswer(name, fds[i].vbuf);
        if (n < 0) return ICAP_E_NAME;
        fds[i].vlen = n; fds[i].used = 1;
        return i;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    fds[i].f = fopen(path, (mode & 1) ? "wb" : "rb");
    if (!fds[i].f) return ICAP_E_IO;
    fds[i].used = 1;
    return i;
}
static int e_read(int fd, void *buf, uint32_t len)
{
    if (fd < 0 || fd > 3 || !fds[fd].used) return ICAP_E_ARG;
    if (!fds[fd].f) {
        int n = fds[fd].vlen - fds[fd].vpos; if (n > (int)len) n = (int)len;
        memcpy(buf, fds[fd].vbuf + fds[fd].vpos, (size_t)n); fds[fd].vpos += n;
        return n;
    }
    return (int)fread(buf, 1, len, fds[fd].f);
}
static int e_write(int fd, const void *buf, uint32_t len)
{
    if (fd < 0 || fd > 3 || !fds[fd].used || !fds[fd].f) return ICAP_E_ARG;
    return (int)fwrite(buf, 1, len, fds[fd].f);
}
static int e_close(int fd)
{
    if (fd < 0 || fd > 3 || !fds[fd].used) return ICAP_E_ARG;
    if (fds[fd].f) fclose(fds[fd].f);
    fds[fd].used = 0;
    return 0;
}
static void e_sleep(uint32_t ms) { vt += ms; }
static void e_yield(void) { vt += 1; }
static uint32_t e_ticks(void) { return vt; }
static int e_mem(struct icap_meminfo *mi) { memset(mi, 0, sizeof *mi); return 0; }
static int e_radio(struct icap_radio *rs) { memset(rs, 0, sizeof *rs); rs->freq_hz = 131725000; rs->mode = 2; return 0; }
static int e_stop(void) { return consumed >= npcm && vt > (uint32_t)(npcm / 8 + 3000); }
static uint32_t e_task(void) { return 1; }
static int e_clock(struct icap_time *t)
{
    uint32_t s = 12 * 3600 + 34 * 60 + vt / 1000;
    t->year = 2026; t->mon = 12; t->day = 9; t->hour = (uint8_t)(s / 3600 % 24); t->min = (uint8_t)(s / 60 % 60); t->sec = (uint8_t)(s % 60); t->wday = 3;
    return 0;
}
static int e_aread(int16_t *buf, int n)
{
    long avail = (long)vt * 8 - consumed;
    if (avail <= 0 || consumed >= npcm) return 0;
    if (avail > 4000) { consumed += avail - 4000; avail = 4000; }   /* ring of 0.5 s: older samples lost */
    if (n > avail) n = (int)avail;
    if (consumed + n > npcm) n = (int)(npcm - consumed);
    memcpy(buf, pcm + consumed, (size_t)n * 2);
    consumed += n;
    return n;
}
static int e_rate(void) { return 8000; }
static void e_dec(const char *s) { printf("DECODE %s\n", s); }
static int asmode;
static int e_mode(char *b, int m) { if (!asmode || m < 5) return 0; strcpy(b, "ACAR"); return 4; }
static uint32_t pop_until;
static int e_popup(const char *t)
{
    if (vt < pop_until) return ICAP_E_BUSY;           /* the owner closes a popup after 3 s */
    pop_until = vt + 3000;
    printf("[%7.2f] POPUP\n", vt / 1000.0);
    for (const char *l = t; *l; ) {
        const char *e = strchr(l, '\n'); int n = e ? (int)(e - l) : (int)strlen(l);
        printf("    |%-31.*s|\n", n, l);
        l += n; if (*l) l++;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *wav = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "-nopos")) nopos = 1;
        else if (!strcmp(argv[i], "-old")) oldfw = 1;
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-mode")) asmode = 1;
        else wav = argv[i];
    }
    if (!wav) { fprintf(stderr, "usage: emu file.wav [-d dir] [-nopos] [-old] [-v]\n"); return 2; }
#ifndef NO_MKDIR
    mkdir(dir, 0755);
#endif
    FILE *f = fopen(wav, "rb");
    if (!f) { perror(wav); return 2; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 44, SEEK_SET);    /* plain 44-byte header */
    npcm = (sz - 44) / 2; pcm = malloc((size_t)npcm * 2);
    if (fread(pcm, 2, (size_t)npcm, f) != (size_t)npcm) { fprintf(stderr, "short read\n"); return 2; }
    fclose(f);

    static struct icap_svc svc;
    svc.abi_version = 3; svc.radio_id = ICAP_RADIO_IC705; svc.size = sizeof svc;
    svc.print = e_print; svc.set_line = e_set_line; svc.clear = e_clear;
    svc.f_open = e_open; svc.f_read = e_read; svc.f_write = e_write; svc.f_close = e_close;
    svc.sleep_ms = e_sleep; svc.yield = e_yield; svc.tick_ms = e_ticks;
    svc.mem_info = e_mem; svc.radio_state = e_radio; svc.should_stop = e_stop; svc.task_id = e_task;
    static char heap[65536];
    svc.heap_base = (uint32_t)(uintptr_t)heap; svc.heap_size = sizeof heap;   /* 32-bit ABI field */
    if ((uintptr_t)heap > 0xffffffffu) { svc.heap_base = 0; svc.heap_size = 0; }  /* 64-bit host: no heap */
    svc.clock_now = e_clock; svc.audio_read = e_aread; svc.audio_rate = e_rate; svc.decode_out = e_dec;
    svc.mode = e_mode; svc.popup = e_popup;
    int r = app_main(&svc);
    printf("---- window at end (app returned %d, %.1f s virtual) ----\n", r, vt / 1000.0);
    for (int i = 0; i < 8; i++) printf("|%-36s|\n", lines[i]);
    return 0;
}

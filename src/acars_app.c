/* SPDX-License-Identifier: GPL-3.0-or-later
 * acars_app.c - ACARS.APP: VHF ACARS receiver for the IC-705 (ICAP v1rc).
 * Copyright (c) 2026 ACARS app contributors.
 *
 * Tune the radio to an ACARS channel in AM (e.g. 131.725 MHz in Europe, 131.550 MHz in the US,
 * 131.450 MHz in Japan / China), start ACARS from MENU > SET > Apps.  The app reads the 8 kHz receive
 * audio, demodulates the 2400 bit/s MSK blocks and shows:
 *
 *   line 0      status: frequency, blocks decoded / bursts found, aircraft, level, audio gaps
 *   lines 1..5  the aircraft heard last: time, flight, registration, label, then distance/bearing
 *               (when a message carried a position and the radio knows its own), else the route
 *   line 6      header of the latest message
 *   line 7      its text, scrolling through the whole message every 2 s
 *
 * Every message also goes to the DECODE screen (icap_decode_out) and to ACARS.TXT in the app folder
 * (the newest ~24 KB are kept, written at most every 30 s and never while a block is coming in).
 * With rxhist=1 aircraft are handed to the radio's RX History (IC-705, firmware with @DVHDR / @DVSD),
 * with the position when one was decoded.  Optional ACARS.CFG, one key=value per line:
 *   rxhist=0|1   RX History hand-over (default 0)
 *   popup=0..3   popup window: 0 off, 1 new aircraft (default), 2 + positions, 3 every message
 *   emoji=0|1    flag emoji (UTF-8) in popups and DECODE lines - only if the radio font has them
 *   rec=<s>      record the receive audio of the first <s> seconds to ACREC.WAV (max 600) - diagnosis
 *   decode=0|1   lines on the DECODE screen (default 1)
 *   empty=0|1    also list blocks without text (ACK / link tests; default 1)
 *   lat= lon=    own position in decimal degrees when the radio has none (no GPS fix)
 * Built only against the public SDK header icap.h.  Packed with --background: EXIT hides the window. */
#include "icap.h"
#include "acars_rx.h"
#include "acars_msg.h"
#include "rxhist.h"
#include "country.h"
#include "util.h"

#define VERSION   "ACARS v1.2"
#define F_LOG     "ACARS.TXT"
#define F_CFG     "ACARS.CFG"
#define F_REC     "ACREC.WAV"
#define NFLT      24                 /* aircraft remembered                     */
#define NROWS     5                  /* aircraft rows in the window (lines 1..5) */
#define COLS      36                 /* characters per window line used         */
#define LOG_STATIC 4096              /* log buffer when the loader grants no heap */
#define LOG_MAX   24576

/* ---- state ------------------------------------------------------------------ */
static acars_dec_t dec;
static int16_t abuf[800];          /* 0.1 s, as the SDK decoders read it */

typedef struct {
    char  reg[8], flight[7], label[3], dep[5], arr[5], cc[3];
    char  hhmm[5];
    uint32_t t;                      /* ticks of the last message */
    int   n;                         /* messages heard            */
    int   has_pos, alt_ft, km, brg;
    float lat, lon;
} flight_t;
static flight_t flt[NFLT];
static int nflt;

static struct {
    int rxhist, decode, empty, rec, popup, emoji;
    int has_own; float own_lat, own_lon; int own_from_cfg;
} cfg = { 0, 1, 1, 0, 1, 0, 0, 0.0f, 0.0f, 0 };

static uint32_t n_msg, n_gap;
static int      rec_fd = -1;
static char     pop_txt[8 * 33];    /* popup waiting to be shown (the newest wins) */
static int      pop_pending;
static uint32_t t_pop;
static void     rec_audio(const int16_t *s, int n);
static void     show_status(void);
static uint32_t rec_left;           /* samples still to record */
static int      last_lvl = -99;
static char     freq_txt[16];
static int      rxh_ok;

/* latest message for lines 6/7 */
static char cur_head[COLS + 8];
static char cur_text[ACARS_MAXBLK + 1];
static int  cur_off;
static uint32_t t_scroll;

/* blocks arrive inside acars_dec_feed(); they are queued and handled outside the DSP loop */
#define MQ 4
static acars_blk_t mq[MQ];
static int mq_n;

/* log: newest part kept in RAM, the file rewritten (the API has no append mode) */
static char  log_static[LOG_STATIC];
static char *logb = log_static;
static uint32_t log_cap = LOG_STATIC, log_len;
static int   log_dirty;
static uint32_t t_logflush;

/* ---- small helpers ------------------------------------------------------------ */
static int stop(void) { return icap_should_stop(); }

static int vfile(const char *name, char *out, int cap)
{
    int fd = icap_open(name, ICAP_O_READ);
    if (fd < 0) { out[0] = 0; return fd; }
    int n = icap_read(fd, out, (uint32_t)(cap - 1));
    icap_close(fd);
    out[n > 0 ? n : 0] = 0;
    return n > 0 ? n : 0;
}

static void set_line(int l, const char *s)
{
    char b[COLS + 1];
    u_ncpy(b, s, COLS);
    icap_set_line(l, b);
}

static char *time_str(char *d, int with_date, int with_sec)
{
    struct icap_time t;
    if (icap_clock_now(&t) < 0) return u_cpy(d, with_date ? "----------- --:--" : "----");
    if (with_date) {
        d = u_decw(d, t.year, 4, '0'); *d++ = '-'; d = u_decw(d, t.mon, 2, '0'); *d++ = '-';
        d = u_decw(d, t.day, 2, '0'); *d++ = ' ';
    }
    d = u_decw(d, t.hour, 2, '0');
    if (with_date || with_sec) *d++ = ':';
    d = u_decw(d, t.min, 2, '0');
    if (with_sec) { *d++ = ':'; d = u_decw(d, t.sec, 2, '0'); }
    *d = 0;
    return d;
}

/* float with one decimal, signed */
static char *fmt_deg(char *d, float v, int dec_places)
{
    if (v < 0) { *d++ = '-'; v = -v; }
    uint32_t scale = dec_places == 4 ? 10000u : dec_places == 3 ? 1000u : 10u;
    uint32_t x = (uint32_t)(v * (float)scale + 0.5f);
    d = u_decw(d, x / scale, 1, '0');
    *d++ = '.';
    return u_decw(d, x % scale, dec_places, '0');
}

/* ---- log ----------------------------------------------------------------------- */
static void log_add(const char *s)
{
    uint32_t n = (uint32_t)u_strlen(s);
    if (n + 2 > log_cap) return;
    if (log_len + n + 2 > log_cap) {                       /* drop the oldest half, at a line start */
        uint32_t cut = log_len / 2;
        while (cut < log_len && logb[cut] != '\n') cut++;
        if (cut < log_len) cut++;
        memmove(logb, logb + cut, log_len - cut);
        log_len -= cut;
    }
    memcpy(logb + log_len, s, n); log_len += n;
    logb[log_len++] = '\r'; logb[log_len++] = '\n';
    log_dirty = 1;
}

static void log_load(void)
{
    int fd = icap_open(F_LOG, ICAP_O_READ);
    if (fd < 0) return;
    static char t[512];
    int r;
    while ((r = icap_read(fd, t, sizeof t)) > 0) {
        if (log_len + (uint32_t)r > log_cap) {
            uint32_t cut = log_len + (uint32_t)r - log_cap;
            if (cut > log_len) cut = log_len;
            while (cut < log_len && logb[cut] != '\n') cut++;
            if (cut < log_len) cut++;
            memmove(logb, logb + cut, log_len - cut);
            log_len -= cut;
        }
        if ((uint32_t)r > log_cap - log_len) r = (int)(log_cap - log_len);
        memcpy(logb + log_len, t, (uint32_t)r);
        log_len += (uint32_t)r;
        if (stop()) break;
    }
    icap_close(fd);
}

static void log_flush(void)
{
    if (!log_dirty) return;
    int fd = icap_open(F_LOG, ICAP_O_WRITE);
    if (fd >= 0) {
        uint32_t off = 0;
        while (off < log_len) {                            /* in pieces, the audio keeps flowing */
            uint32_t m = log_len - off > 2048u ? 2048u : log_len - off;
            if (icap_write(fd, logb + off, m) != (int)m) break;
            off += m;
            int r = icap_audio_read(abuf, (int)(sizeof abuf / sizeof abuf[0]));
            if (r > 0) { rec_audio(abuf, r); acars_dec_feed(&dec, abuf, r); }
        }
        icap_close(fd);
    }
    log_dirty = 0;
}

/* ---- configuration / own position ------------------------------------------------ */
static int parse_decimal(const char *s, float *v)
{
    int neg = 0, any = 0;
    float x = 0.0f, f = 0.1f;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { x = x * 10.0f + (float)(*s++ - '0'); any = 1; }
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { x += f * (float)(*s - '0'); f *= 0.1f; any = 1; }
    if (!any) return 0;
    *v = neg ? -x : x;
    return 1;
}

static void read_cfg(void)
{
    static char b[512];
    int fd = icap_open(F_CFG, ICAP_O_READ);
    if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1);
    icap_close(fd);
    if (n <= 0) return;
    b[n] = 0;
    for (int i = 0; i < n; i++) if (b[i] == '\r' || b[i] == '\t') b[i] = '\n';
    cfg.rxhist = u_field(b, "rxhist", cfg.rxhist);
    cfg.decode = u_field(b, "decode", cfg.decode);
    cfg.empty  = u_field(b, "empty", cfg.empty);
    cfg.rec    = u_field(b, "rec", cfg.rec);
    cfg.popup  = u_field(b, "popup", cfg.popup);
    cfg.emoji  = u_field(b, "emoji", cfg.emoji);
    if (cfg.rec < 0) cfg.rec = 0;
    if (cfg.rec > 600) cfg.rec = 600;
    char v[24]; float la, lo;
    if (u_field_str(b, "lat", v, sizeof v) > 0 && parse_decimal(v, &la) &&
        u_field_str(b, "lon", v, sizeof v) > 0 && parse_decimal(v, &lo) &&
        la >= -90.0f && la <= 90.0f && lo >= -180.0f && lo <= 180.0f) {
        cfg.own_lat = la; cfg.own_lon = lo; cfg.has_own = 1; cfg.own_from_cfg = 1;
    }
}

static void read_mypos(void)
{
    char b[96], v[24];
    float la, lo;
    if (vfile("@MYPOS", b, sizeof b) <= 0) return;
    if (u_field(b, "valid", 0) != 1) return;
    if (u_field_str(b, "lat", v, sizeof v) <= 0 || !geo_parse_dm(v, &la)) return;
    if (u_field_str(b, "lon", v, sizeof v) <= 0 || !geo_parse_dm(v, &lo)) return;
    cfg.own_lat = la; cfg.own_lon = lo; cfg.has_own = 1;
}

static void read_freq(void)
{
    char b[96], v[16];
    uint32_t hz = 0;
    if (vfile("@FREQ", b, sizeof b) > 0 && u_field_str(b, "f", v, sizeof v) > 0) {
        for (const char *p = v; *p >= '0' && *p <= '9'; p++) hz = hz * 10u + (uint32_t)(*p - '0');
    } else {
        struct icap_radio rs;
        if (icap_radio_state(&rs) >= 0) hz = rs.freq_hz;
    }
    if (!hz) { freq_txt[0] = 0; return; }
    char *p = u_decw(freq_txt, hz / 1000000u, 1, '0');
    *p++ = '.';
    u_decw(p, (hz / 1000u) % 1000u, 3, '0');
}

/* ---- window ------------------------------------------------------------------------ */
static void show_status(void)
{
    char b[48], *p = b;
    /* "131.725 OK 12/15 AC 8 L-10 GAP 3": blocks decoded / bursts found, aircraft, level, audio gaps */
    p = u_cpy(p, freq_txt[0] ? freq_txt : "-");
    p = u_cpy(p, " OK "); p = u_decw(p, dec.n_ok, 1, '0');
    *p++ = '/'; p = u_decw(p, dec.n_burst > dec.n_ok ? dec.n_burst : dec.n_ok, 1, '0');
    p = u_cpy(p, " AC "); p = u_decw(p, (uint32_t)nflt, 1, '0');
    if (n_msg) { p = u_cpy(p, " L"); p = u_dec(p, last_lvl); }
    if (n_gap) { p = u_cpy(p, " GAP "); p = u_decw(p, n_gap, 1, '0'); }
    if (rec_fd >= 0) { p = u_cpy(p, " REC"); }
    set_line(0, b);
}

static void show_flights(void)
{
    /* newest first */
    int idx[NFLT], n = 0;
    for (int i = 0; i < nflt; i++) idx[n++] = i;
    for (int i = 1; i < n; i++) {
        int k = idx[i], j = i - 1;
        while (j >= 0 && (int32_t)(flt[idx[j]].t - flt[k].t) < 0) { idx[j + 1] = idx[j]; j--; }
        idx[j + 1] = k;
    }
    for (int r = 0; r < NROWS; r++) {
        char b[48], *p = b;
        if (r < n) {
            flight_t *f = &flt[idx[r]];
            p = u_cpy(p, f->hhmm); *p++ = ' ';
            char *c = p; p = u_cpy(p, f->flight[0] ? f->flight : "-"); p = u_pad(p, c, 6); *p++ = ' ';
            c = p; p = u_cpy(p, f->reg[0] ? f->reg : "-"); p = u_pad(p, c, 7); *p++ = ' ';
            p = u_cpy(p, f->cc[0] ? f->cc : "--"); *p++ = ' ';
            if (f->has_pos && cfg.has_own) {
                p = u_decw(p, (uint32_t)f->km, 4, ' '); p = u_cpy(p, "km ");
                p = u_decw(p, (uint32_t)f->brg, 3, '0');
            } else if (f->dep[0] || f->arr[0]) {
                p = u_cpy(p, f->dep[0] ? f->dep : "????"); *p++ = '>'; p = u_cpy(p, f->arr[0] ? f->arr : "????");
            } else if (f->has_pos) {
                p = u_cpy(p, "pos");
            } else {
                *p++ = 'x'; p = u_decw(p, (uint32_t)f->n, 1, '0');
            }
            *p = 0;
        } else if (r == 0) {
            u_cpy(b, "waiting for ACARS (AM, NR off)");
        } else b[0] = 0;
        set_line(1 + r, b);
    }
}

static void show_ticker(uint32_t now)
{
    char b[COLS + 1];
    int n = u_strlen(cur_text);
    if (!n) { set_line(7, "(no text)"); return; }
    if (cur_off >= n) cur_off = 0;
    int k = 0;
    for (int i = cur_off; i < n && k < COLS; i++) b[k++] = cur_text[i] == '\n' ? '|' : cur_text[i];
    b[k] = 0;
    set_line(7, b);
    cur_off += COLS;
    t_scroll = now;
}

/* ---- one decoded message ---------------------------------------------------------- */
static flight_t *flight_get(const acars_msg_t *m)
{
    int oldest = 0;
    for (int i = 0; i < nflt; i++) {
        if (m->reg[0] && !u_strncmp(flt[i].reg, m->reg, 8)) return &flt[i];
        if (!m->reg[0] && m->flight[0] && !u_strncmp(flt[i].flight, m->flight, 7)) return &flt[i];
        if ((int32_t)(flt[i].t - flt[oldest].t) < 0) oldest = i;
    }
    flight_t *f = nflt < NFLT ? &flt[nflt++] : &flt[oldest];
    memset(f, 0, sizeof *f);
    u_ncpy(f->reg, m->reg, 7);
    return f;
}

static void decode_lines(const char *head, const char *text)
{
    if (!cfg.decode) return;
    icap_decode_out(head);
    char b[44];
    int n = u_strlen(text), off = 0, lines = 0;
    while (off < n && lines < 6) {
        int k = 0;
        b[k++] = ' '; b[k++] = ' ';
        while (off < n && k < 40) {
            char c = text[off++];
            if (c == '\n') break;
            b[k++] = c;
        }
        b[k] = 0;
        if (k > 2) { icap_decode_out(b); lines++; }
    }
}

/* popup: 7 lines of at most 31 characters - flight data first, then as much text as fits */
#define PW 31
static char *pop_line(char *p, int *nl, const char *s)
{
    if (*nl >= 7 || !s[0]) return p;
    if (*nl) *p++ = '\n';
    int k = 0;
    while (s[k] && k < PW) { *p++ = s[k]; k++; }
    *p = 0;
    (*nl)++;
    return p;
}

static void make_popup(const acars_msg_t *m, const country_t *c, const char *dep, const char *arr, const acars_pos_t *pos)
{
    char l[64], *q, *p = pop_txt, hm[12];
    int nl = 0;
    pop_txt[0] = 0;
    q = u_cpy(l, m->flight[0] ? m->flight : "-"); *q++ = ' '; *q++ = ' ';
    q = u_cpy(q, m->reg[0] ? m->reg : "-");
    if (c->iso[0]) { *q++ = ' '; *q++ = ' '; q = u_cpy(q, c->iso); }
    if (cfg.emoji && c->iso[0]) { *q++ = ' '; q = flag_emoji(q, c->iso); }
    p = pop_line(p, &nl, l);
    time_str(hm, 0, 1);
    q = u_cpy(l, c->name[0] ? c->name : "country ?"); *q++ = ' '; *q++ = ' '; u_cpy(q, hm);
    p = pop_line(p, &nl, l);
    q = u_cpy(l, "Label "); q = u_cpy(q, m->label);
    const char *d = acars_label_name(m->label);
    if (*d) { *q++ = ' '; q = u_cpy(q, d); }
    p = pop_line(p, &nl, l);
    if (dep || arr) {
        q = u_cpy(l, "Route "); q = u_cpy(q, dep && dep[0] ? dep : "?"); q = u_cpy(q, " > "); u_cpy(q, arr && arr[0] ? arr : "?");
        p = pop_line(p, &nl, l);
    }
    if (pos) {
        q = fmt_deg(l, pos->lat < 0 ? -pos->lat : pos->lat, 3); *q++ = pos->lat < 0 ? 'S' : 'N'; *q++ = ' ';
        q = fmt_deg(q, pos->lon < 0 ? -pos->lon : pos->lon, 3); *q++ = pos->lon < 0 ? 'W' : 'E'; *q = 0;
        if (pos->alt_ft >= 0) { q = u_cpy(q, " FL"); q = u_decw(q, (uint32_t)((pos->alt_ft + 50) / 100), 3, '0'); }
        p = pop_line(p, &nl, l);
        if (cfg.has_own) {
            float km; int brg;
            geo_dist_brg(cfg.own_lat, cfg.own_lon, pos->lat, pos->lon, &km, &brg);
            q = u_decw(l, (uint32_t)(km + 0.5f), 1, '0'); q = u_cpy(q, " km  ");
            q = u_decw(q, (uint32_t)brg, 3, '0'); u_cpy(q, " deg");
            p = pop_line(p, &nl, l);
        }
    }
    /* the rest: message text, line breaks as blanks */
    const char *t = m->text;
    while (*t && nl < 7) {
        int k = 0;
        while (*t && k < PW) { l[k++] = *t == '\n' ? ' ' : *t; t++; }
        l[k] = 0;
        p = pop_line(p, &nl, l);
    }
    pop_pending = 1;
}

static void handle_block(const acars_blk_t *blk, uint32_t now)
{
    acars_msg_t m;
    if (acars_msg_parse(blk, &m) < 0) return;
    if (!cfg.empty && !m.text[0]) return;
    n_msg++;
    last_lvl = m.lvl_db;

    char head[120], stamp[24], line[200], *p;
    acars_msg_format_head(&m, head, sizeof head);
    time_str(stamp, 1, 1);

    acars_pos_t pos;
    int has_pos = acars_msg_position(&m, &pos);
    char dep[5], arr[5];
    int has_route = acars_msg_route(&m, dep, arr);
    country_t cty = reg_country(m.reg);
    int new_ac = 0;

    /* aircraft table */
    if (m.reg[0] || m.flight[0]) {
        flight_t *f = flight_get(&m);
        if (m.flight[0]) u_ncpy(f->flight, m.flight, 6);
        u_ncpy(f->label, m.label, 2);
        u_ncpy(f->cc, cty.iso, 2);
        time_str(f->hhmm, 0, 0);
        f->t = now; f->n++;
        new_ac = f->n == 1;
        if (has_route) { if (dep[0]) u_cpy(f->dep, dep); if (arr[0]) u_cpy(f->arr, arr); }
        if (has_pos) {
            f->has_pos = 1; f->lat = pos.lat; f->lon = pos.lon;
            if (pos.alt_ft >= 0) f->alt_ft = pos.alt_ft;
            if (cfg.has_own) { float km; geo_dist_brg(cfg.own_lat, cfg.own_lon, pos.lat, pos.lon, &km, &f->brg); f->km = (int)(km + 0.5f); }
        }
        if (cfg.rxhist && rxh_ok) {
            char cmt[48];
            p = u_cpy(cmt, m.reg[0] ? m.reg : "");
            if (m.flight[0]) { *p++ = ' '; p = u_cpy(p, m.flight); }
            p = u_cpy(p, " ACARS "); u_cpy(p, m.label);
            if (has_pos || f->n == 1) rxh_queue(m.flight[0] ? m.flight : m.reg, cmt, has_pos, pos.lat, pos.lon, has_pos ? pos.alt_ft : -1);
        }
    }

    /* log entry */
    p = u_cpy(line, stamp); *p++ = ' ';
    if (freq_txt[0]) { p = u_cpy(p, freq_txt); *p++ = ' '; }
    p = u_cpy(p, "L"); p = u_dec(p, m.lvl_db);
    if (m.fixed) { p = u_cpy(p, " fix"); p = u_decw(p, (uint32_t)m.fixed, 1, '0'); }
    *p++ = ' '; p = u_cpy(p, head);
    if (cty.iso[0]) { p = u_cpy(p, " ["); p = u_cpy(p, cty.iso); *p++ = ' '; p = u_cpy(p, cty.name); *p++ = ']'; *p = 0; }
    log_add(line);
    if (m.text[0]) {
        /* text, CR/LF of the message kept as separate log lines */
        const char *s = m.text;
        while (*s) {
            p = u_cpy(line, "  ");
            int k = 0;
            while (*s && *s != '\n' && k < 180) { *p++ = *s++; k++; }
            *p = 0;
            if (*s == '\n') s++;
            log_add(line);
        }
    }
    if (has_route) {
        p = u_cpy(line, "  route "); p = u_cpy(p, dep[0] ? dep : "?"); p = u_cpy(p, " > "); u_cpy(p, arr[0] ? arr : "?");
        log_add(line);
    }
    if (has_pos) {
        p = u_cpy(line, "  pos ");
        p = fmt_deg(p, pos.lat, 4); *p++ = ' '; p = fmt_deg(p, pos.lon, 4);
        if (pos.alt_ft >= 0) { p = u_cpy(p, " alt "); p = u_dec(p, pos.alt_ft); p = u_cpy(p, " ft"); }
        p = u_cpy(p, " ("); p = u_cpy(p, pos.src); *p++ = ')';
        if (cfg.has_own) {
            float km; int brg;
            geo_dist_brg(cfg.own_lat, cfg.own_lon, pos.lat, pos.lon, &km, &brg);
            p = u_cpy(p, " "); p = u_decw(p, (uint32_t)(km + 0.5f), 1, '0'); p = u_cpy(p, " km ");
            p = u_decw(p, (uint32_t)brg, 3, '0'); p = u_cpy(p, " deg");
        }
        *p = 0;
        log_add(line);
    }

    /* DECODE screen: "HHMMSS <head>" + text lines */
    {
        char d[140], hm[12];
        time_str(hm, 0, 1);
        p = d;
        for (const char *s = hm; *s; s++) if (*s != ':') *p++ = *s;
        *p++ = ' ';
        if (cfg.emoji && cty.iso[0]) { p = flag_emoji(p, cty.iso); *p++ = ' '; }
        p = u_cpy(p, cty.iso[0] ? cty.iso : "--"); *p++ = ' ';
        u_ncpy(p, head, 110);
        decode_lines(d, m.text);
    }

    /* window lines 6/7 */
    {
        char hm[8];
        time_str(hm, 0, 0);
        p = u_cpy(cur_head, hm); *p++ = ' ';
        u_ncpy(p, head, COLS - 6);
        set_line(6, cur_head);
        u_ncpy(cur_text, m.text, ACARS_MAXBLK);
        if (has_pos && cfg.has_own) {
            /* put distance / bearing in front of the text */
            static char t2[ACARS_MAXBLK + 32];
            float km; int brg;
            geo_dist_brg(cfg.own_lat, cfg.own_lon, pos.lat, pos.lon, &km, &brg);
            p = u_decw(t2, (uint32_t)(km + 0.5f), 1, '0'); p = u_cpy(p, "km ");
            p = u_decw(p, (uint32_t)brg, 3, '0'); p = u_cpy(p, "deg ");
            if (pos.alt_ft >= 0) { p = u_cpy(p, "FL"); p = u_decw(p, (uint32_t)((pos.alt_ft + 50) / 100), 3, '0'); *p++ = ' '; }
            u_ncpy(p, m.text, ACARS_MAXBLK);
            u_ncpy(cur_text, t2, ACARS_MAXBLK);
        }
        cur_off = 0;
        show_ticker(now);
    }
    int worth = m.text[0] || has_pos || has_route;     /* no popup for a bare ACK / link test */
    if (worth && ((cfg.popup >= 1 && new_ac) || (cfg.popup >= 2 && has_pos) || cfg.popup >= 3))
        make_popup(&m, &cty, has_route ? dep : 0, has_route ? arr : 0, has_pos ? &pos : 0);
    show_flights();
    show_status();
}

static void on_block(void *ctx, const acars_blk_t *b)
{
    (void)ctx;
    if (mq_n < MQ) mq[mq_n++] = *b;
}

/* ---- audio recording for diagnosis (rec=<s> in ACARS.CFG) ------------------------ */
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void rec_start(void)
{
    if (!cfg.rec) return;
    rec_fd = icap_open(F_REC, ICAP_O_WRITE);
    if (rec_fd < 0) { rec_fd = -1; return; }
    rec_left = (uint32_t)cfg.rec * ACARS_FS;
    uint8_t h[44];
    memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\0\0\0\0\0\0\0\0\x02\0\x10\0data\0\0\0\0", 44);
    put32(h + 4, 36u + rec_left * 2u);
    put32(h + 24, ACARS_FS);
    put32(h + 28, ACARS_FS * 2u);
    put32(h + 40, rec_left * 2u);
    icap_write(rec_fd, h, 44);
}

static void rec_audio(const int16_t *s, int n)
{
    if (rec_fd < 0) return;
    if ((uint32_t)n > rec_left) n = (int)rec_left;
    if (n > 0 && icap_write(rec_fd, s, (uint32_t)n * 2u) != n * 2) rec_left = 0;
    else rec_left -= (uint32_t)n;
    if (!rec_left) { icap_close(rec_fd); rec_fd = -1; show_status(); }
}

/* ---- main -------------------------------------------------------------------------- */
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    icap_set_line(0, VERSION);

    if (svc->abi_version < 3 || icap_audio_rate() != ACARS_FS) {
        icap_set_line(1, "needs ICAP v1rc firmware with 8 kHz");
        icap_set_line(2, "receive audio (icap_audio_read)");
        while (!stop()) icap_sleep_ms(200);
        return 1;
    }
    if (icap_heap() && icap_heap_size() >= 8192u) {
        logb = (char *)icap_heap();
        log_cap = icap_heap_size() < LOG_MAX ? icap_heap_size() : LOG_MAX;
    }
    read_cfg();
    if (!cfg.own_from_cfg) read_mypos();
    read_freq();
    rxh_ok = cfg.rxhist ? rxh_probe() : 0;
    rec_start();
    log_load();
    {
        char b[64], *p = u_cpy(b, "--- " VERSION " start ");
        time_str(p, 1, 1);
        log_add(b);
    }
    acars_dec_init(&dec, on_block, 0);
    icap_audio_read(abuf, 1);                         /* start the capture service */
    show_status();
    show_flights();
    set_line(6, cfg.has_own ? "own position known" : "no own position (GPS / ACARS.CFG)");
    {
        char mname[8];
        if (icap_mode(mname, sizeof mname) > 0) set_line(7, "started as decoder mode ACAR");
        else set_line(7, rxh_ok ? "RX History hand-over on" : "");
    }

    uint32_t t_freq = icap_ticks(), t_pos = t_freq, t_rxh = t_freq;
    t_logflush = t_freq; t_scroll = t_freq;
    while (!stop()) {
        int got = 0;
        for (int guard = 0; guard < 16; guard++) {   /* drain the audio ring, bounded */
            int r = icap_audio_read(abuf, (int)(sizeof abuf / sizeof abuf[0]));
            if (r == ICAP_E_OVERRUN) { n_gap++; continue; }
            if (r <= 0) break;
            rec_audio(abuf, r);
            acars_dec_feed(&dec, abuf, r);
            got += r;
            if (mq_n) break;
        }
        uint32_t now = icap_ticks();
        while (mq_n) {
            acars_blk_t b = mq[0];
            for (int i = 1; i < mq_n; i++) mq[i - 1] = mq[i];
            mq_n--;
            handle_block(&b, now);
        }
        if (now - t_freq >= 2000u) { t_freq = now; read_freq(); show_status(); }
        if (!cfg.own_from_cfg && now - t_pos >= 30000u) { t_pos = now; read_mypos(); }
        int busy = acars_dec_busy(&dec);                 /* inside a block: no SD-card / loader work */
        if (rxh_ok && !busy && now - t_rxh >= 500u) { t_rxh = now; rxh_poll(now); }
        if (u_strlen(cur_text) > COLS && now - t_scroll >= 2000u) show_ticker(now);
        if (pop_pending && !busy && now - t_pop >= 1000u) {
            t_pop = now;
            int r = icap_popup(pop_txt);                 /* ICAP_E_BUSY: the last one is still open */
            if (r != ICAP_E_BUSY) pop_pending = 0;
        }
        if (log_dirty && !busy && now - t_logflush >= 30000u) { t_logflush = now; log_flush(); }
        if (!got) icap_sleep_ms(10);
        else icap_yield();
    }
    if (rec_fd >= 0) icap_close(rec_fd);
    log_add("--- stop");
    log_flush();
    return 0;
}

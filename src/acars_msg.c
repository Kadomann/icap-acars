/* SPDX-License-Identifier: GPL-3.0-or-later
 * acars_msg.c - ACARS message fields, labels, route and position extraction.
 * Copyright (c) 2026 ACARS app contributors.
 *
 * Block layout (ARINC 618): mode(1) address(7) ack(1) label(2) block-id(1) STX|ETX(1)
 *   downlink: message no(4) flight id(6) text ... ETX|ETB */
#include "acars_msg.h"
#include "util.h"

#define STX 0x02
#define ETX 0x03
#define ETB 0x17

int acars_msg_parse(const acars_blk_t *b, acars_msg_t *m)
{
    const uint8_t *t = b->txt;
    int len = b->len, k = 0, j;
    memset(m, 0, sizeof *m);
    if (len < 13) return -1;
    m->lvl_db = b->lvl_db; m->fixed = b->fixed;
    m->mode = (char)t[k++];
    for (j = 0; k < 8; k++) if (t[k] != '.' && j < 7) m->reg[j++] = (char)t[k];
    m->reg[j] = 0;
    m->ack = (char)t[k++];
    if (m->ack == 0x15) m->ack = '!';
    m->label[0] = (char)t[k++];
    m->label[1] = (char)t[k++];
    if (m->label[1] == 0x7f) m->label[1] = 'd';
    m->bid = (char)t[k++];
    m->down = m->bid >= '0' && m->bid <= '9';
    m->more = t[len - 1] == ETB;
    int bs = t[k++];
    if (bs == STX) {
        if (m->down) {
            for (j = 0; j < 4 && k < len - 1; j++) m->msgno[j] = (char)t[k++];
            for (j = 0; j < 6 && k < len - 1; j++) m->flight[j] = (char)t[k++];
            /* the flight id is blank / dot padded */
            for (j = 5; j >= 0 && (m->flight[j] == ' ' || m->flight[j] == '.' || !m->flight[j]); j--) m->flight[j] = 0;
        }
        j = 0;
        for (; k < len - 1; k++) {
            char c = (char)t[k];
            if (c == '\r' || c == '\n') {
                if (j && m->text[j - 1] != '\n') m->text[j++] = '\n';
                continue;
            }
            m->text[j++] = (c < 0x20 || c == 0x7f) ? '.' : c;
        }
        while (j && m->text[j - 1] == '\n') j--;
        m->text[j] = 0;
    }
    /* sanity: printable label and registration */
    if (m->label[0] < 0x20 || m->label[1] < 0x20) return -1;
    return 0;
}

/* ---- labels (ARINC 620 / common airline use; descriptive only) ------------- */
static const struct { char l[3]; const char *d; } LBL[] = {
    { "_d", "no info / ACK" }, { "00", "emergency" },    { "2S", "weather req" },  { "2U", "weather" },
    { "5U", "weather req" },   { "5Z", "airline" },      { "Q0", "link test" },    { "QA", "OUT/fuel" },
    { "QB", "OFF" },           { "QC", "ON" },           { "QD", "IN" },           { "QE", "OUT/dest" },
    { "QF", "OFF/dest" },      { "QG", "OUT/ret IN" },   { "QH", "OUT" },          { "QK", "landing" },
    { "QL", "arrival" },       { "QM", "arrival info" }, { "QN", "diversion" },    { "QP", "OUT" },
    { "QQ", "OFF" },           { "QR", "ON" },           { "QS", "IN" },           { "QT", "OUT/IN" },
    { "H1", "FMS/CMC/printer" },{ "B6", "ADS-C" },       { "A6", "ADS-C request" },{ "AA", "CPDLC" },
    { "BA", "CPDLC" },         { "SA", "media adv." },   { "SQ", "squitter" },     { "C1", "printer" },
    { "16", "position" },      { "RA", "printer" },      { "10", "arrival" },      { "11", "ETA" },
    { "15", "flight status" }, { "80", "airline" },      { "44", "position/ETA" },
};

const char *acars_label_name(const char *label)
{
    for (unsigned i = 0; i < sizeof LBL / sizeof LBL[0]; i++)
        if (LBL[i].l[0] == label[0] && LBL[i].l[1] == label[1]) return LBL[i].d;
    return "";
}

/* ---- route (departure / arrival) ------------------------------------------ */
static int is_icao(const char *s)
{
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return 0;
    return 1;
}

int acars_msg_route(const acars_msg_t *m, char *dep, char *arr)
{
    /* OOOI labels: offsets of departure / arrival airport in the text (-1 = none) */
    static const struct { char l[3]; signed char sa, da; } R[] = {
        { "Q1", 0, 24 }, { "Q2", 0, -1 }, { "QA", 0, -1 }, { "QB", 0, -1 }, { "QC", 0, -1 }, { "QD", 0, -1 },
        { "QE", 0, 8 },  { "QF", 0, 8 },  { "QG", 0, -1 }, { "QH", 0, -1 }, { "QK", 0, 8 },  { "QL", 13, 0 },
        { "QM", 8, 0 },  { "QN", -1, 4 }, { "QP", 0, 4 },  { "QQ", 0, 4 },  { "QR", 0, 4 },  { "QS", 0, 4 },
        { "QT", 0, 4 },
    };
    int n = u_strlen(m->text), found = 0;
    dep[0] = arr[0] = 0;
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++) {
        if (R[i].l[0] != m->label[0] || R[i].l[1] != m->label[1]) continue;
        if (R[i].sa >= 0 && R[i].sa + 4 <= n && is_icao(m->text + R[i].sa)) { u_ncpy(dep, m->text + R[i].sa, 4); found = 1; }
        if (R[i].da >= 0 && R[i].da + 4 <= n && is_icao(m->text + R[i].da)) { u_ncpy(arr, m->text + R[i].da, 4); found = 1; }
        return found;
    }
    return 0;
}

/* ---- positions -------------------------------------------------------------- */
static int dig(char c) { return c >= '0' && c <= '9'; }

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* ADS-C (ARINC 745) downlink in label B6: "/<gs7>.ADS.<reg7><hex...><crc4>" - basic report group */
static int pos_adsc(const acars_msg_t *m, acars_pos_t *p)
{
    const char *s = u_strstr(m->text, ".ADS.");
    if (!s) return 0;
    s += 5;
    for (int i = 0; i < 7; i++) if (!*s++) return 0;            /* registration, dot padded */
    uint8_t b[64]; int n = 0;
    while (n < 64 && hexv(s[0]) >= 0 && hexv(s[1]) >= 0) { b[n++] = (uint8_t)(hexv(s[0]) << 4 | hexv(s[1])); s += 2; }
    n -= 2;                                                     /* CRC */
    if (n < 11) return 0;
    int tag = b[0];
    if (tag != 7 && tag != 9 && tag != 10 && tag != 18 && tag != 19 && tag != 20) return 0;
    /* 80 bits: lat 21, lon 21, alt 16, time 15, FOM 7 */
    uint32_t hi = (uint32_t)b[1] << 24 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 8 | b[4];
    uint32_t lo = (uint32_t)b[5] << 24 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 8 | b[8];
    int32_t la = (int32_t)(hi >> 11);                           /* 21 bits */
    int32_t lb = (int32_t)(((hi & 0x7ffu) << 10) | (lo >> 22)); /* 21 bits */
    int32_t al = (int32_t)((lo >> 6) & 0xffffu);                /* 16 bits */
    if (la & 0x100000) la -= 0x200000;
    if (lb & 0x100000) lb -= 0x200000;
    if (al & 0x8000) al -= 0x10000;
    p->lat = (float)la * (180.0f / 1048576.0f);
    p->lon = (float)lb * (180.0f / 1048576.0f);
    p->alt_ft = al * 4;
    p->src = "ADS-C";
    return p->lat >= -90.0f && p->lat <= 90.0f;
}

/* "N52138E008340" style: degrees + minutes + tenths (5 / 6 digits), optional blank / comma between */
static int pos_dmt(const char *s, acars_pos_t *p)
{
    for (; *s; s++) {
        if (*s != 'N' && *s != 'S') continue;
        const char *q = s + 1;
        if (*q == ' ') q++;
        int i;
        for (i = 0; i < 5; i++) if (!dig(q[i])) break;
        if (i < 5 || dig(q[5])) continue;
        const char *r = q + 5;
        if (*r == ',' || *r == ' ' || *r == '/') r++;
        if (*r != 'E' && *r != 'W') continue;
        char ew = *r++;
        if (*r == ' ') r++;
        for (i = 0; i < 6; i++) if (!dig(r[i])) break;
        if (i < 6 || dig(r[6])) continue;
        int ld = (q[0] - '0') * 10 + (q[1] - '0'), lm = (q[2] - '0') * 100 + (q[3] - '0') * 10 + (q[4] - '0');
        int od = (r[0] - '0') * 100 + (r[1] - '0') * 10 + (r[2] - '0');
        int om = (r[3] - '0') * 100 + (r[4] - '0') * 10 + (r[5] - '0');
        if (ld > 90 || od > 180 || lm >= 600 || om >= 600) continue;
        p->lat = (float)ld + (float)lm / 600.0f;
        p->lon = (float)od + (float)om / 600.0f;
        if (*s == 'S') p->lat = -p->lat;
        if (ew == 'W') p->lon = -p->lon;
        p->alt_ft = -1; p->src = "POS";
        return 1;
    }
    return 0;
}

/* "N 50.123,E  8.456" / "N50.123 W008.456": decimal degrees */
static int num_dec(const char **ps, float *v)
{
    const char *s = *ps;
    while (*s == ' ') s++;
    if (!dig(*s)) return 0;
    float x = 0.0f; int nd = 0, nf = 0;
    while (dig(*s)) { x = x * 10.0f + (float)(*s++ - '0'); nd++; }
    if (*s != '.' || nd > 3) return 0;
    s++;
    float f = 0.1f;
    while (dig(*s)) { x += f * (float)(*s++ - '0'); f *= 0.1f; nf++; }
    if (nf < 1) return 0;
    *v = x; *ps = s;
    return 1;
}

static int pos_deg(const char *s, acars_pos_t *p)
{
    for (; *s; s++) {
        if (*s != 'N' && *s != 'S') continue;
        if (s[1] != ' ' && !dig(s[1])) continue;
        const char *q = s + 1;
        float la, lo;
        if (!num_dec(&q, &la)) continue;
        while (*q == ' ' || *q == ',' || *q == '/') q++;
        if (*q != 'E' && *q != 'W') continue;
        char ew = *q++;
        if (!num_dec(&q, &lo)) continue;
        if (la > 90.0f || lo > 180.0f) continue;
        p->lat = *s == 'S' ? -la : la;
        p->lon = ew == 'W' ? -lo : lo;
        p->alt_ft = -1; p->src = "DEC";
        return 1;
    }
    return 0;
}

int acars_msg_position(const acars_msg_t *m, acars_pos_t *p)
{
    if (!m->text[0]) return 0;
    if (pos_adsc(m, p)) return 1;
    if (pos_deg(m->text, p)) return 1;
    return pos_dmt(m->text, p);
}

void acars_msg_format_head(const acars_msg_t *m, char *out, int cap)
{
    char b[96], *q = b;
    q = u_cpy(q, m->reg[0] ? m->reg : "-");
    *q++ = ' ';
    q = u_cpy(q, m->flight[0] ? m->flight : "-");
    *q++ = ' ';
    q = u_cpy(q, m->label);
    *q++ = ' '; *q++ = m->down ? 'D' : 'U'; *q++ = m->bid;
    if (m->msgno[0]) { *q++ = ' '; q = u_cpy(q, m->msgno); }
    if (m->more) q = u_cpy(q, " +");
    const char *d = acars_label_name(m->label);
    if (*d) { *q++ = ' '; *q++ = '('; q = u_cpy(q, d); *q++ = ')'; }
    *q = 0;
    u_ncpy(out, b, cap - 1);
}

/* ---- geo ---------------------------------------------------------------------- */
void geo_dist_brg(float lat1, float lon1, float lat2, float lon2, float *km, int *brg)
{
    const float d2r = M_PIf / 180.0f;
    float p1 = lat1 * d2r, p2 = lat2 * d2r, dl = (lon2 - lon1) * d2r;
    float sp = m_sin((p2 - p1) * 0.5f), sl = m_sin(dl * 0.5f);
    float c1 = m_cos(p1), c2 = m_cos(p2);
    float a = sp * sp + c1 * c2 * sl * sl;
    if (a > 1.0f) a = 1.0f;
    *km = 2.0f * 6371.0f * m_atan2(m_sqrt(a), m_sqrt(1.0f - a));
    float y = m_sin(dl) * c2, x = c1 * m_sin(p2) - m_sin(p1) * c2 * m_cos(dl);
    int b = (int)(m_atan2(y, x) / d2r + 360.5f);
    *brg = b % 360;
}

int geo_parse_dm(const char *s, float *deg)
{
    /* DDMM.mmmH (lat) or DDDMM.mmmH (lon) */
    int n = 0;
    while (dig(s[n])) n++;
    if (n != 4 && n != 5) return 0;
    int dd = 0;
    for (int i = 0; i < n - 2; i++) dd = dd * 10 + (s[i] - '0');
    float mm = (float)((s[n - 2] - '0') * 10 + (s[n - 1] - '0'));
    const char *q = s + n;
    if (*q == '.') {
        float f = 0.1f;
        for (q++; dig(*q); q++) { mm += f * (float)(*q - '0'); f *= 0.1f; }
    }
    float v = (float)dd + mm / 60.0f;
    if (*q == 'S' || *q == 'W') v = -v;
    else if (*q != 'N' && *q != 'E') return 0;
    *deg = v;
    return 1;
}

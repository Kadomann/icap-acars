/* SPDX-License-Identifier: GPL-3.0-or-later
 * util.c - freestanding helpers for the ACARS app.
 * Copyright (c) 2026 ACARS app contributors. */
#include "util.h"

#ifndef ACARS_LIBC            /* hosted builds (tests): the C library provides these */
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = d; const unsigned char *q = s;
    while (n--) *p++ = *q++;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *p = d; const unsigned char *q = s;
    if (p < q) { while (n--) *p++ = *q++; }
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
#endif

int u_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }

int u_strncmp(const char *a, const char *b, int n)
{
    for (; n > 0; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) return 0;
    }
    return 0;
}

char *u_cpy(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }

char *u_ncpy(char *d, const char *s, int n)
{
    while (n-- > 0 && *s) *d++ = *s++;
    *d = 0;
    return d;
}

char *u_decw(char *d, uint32_t v, int width, char pad)
{
    char t[12]; int k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 11);
    while (k < width) t[k++] = pad;
    while (k) *d++ = t[--k];
    *d = 0;
    return d;
}

char *u_dec(char *d, int32_t v)
{
    if (v < 0) { *d++ = '-'; v = -v; }
    return u_decw(d, (uint32_t)v, 1, '0');
}

char *u_hex(char *d, uint32_t v, int digits)
{
    static const char H[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; i--) *d++ = H[(v >> (4 * i)) & 15u];
    *d = 0;
    return d;
}

char *u_pad(char *d, char *start, int width)
{
    while (d - start < width) *d++ = ' ';
    *d = 0;
    return d;
}

int u_atoi(const char *s, int *ok)
{
    int neg = 0, v = 0, any = 0;
    while (*s == ' ') s++;
    if (*s == '-' || *s == '+') neg = (*s++ == '-');
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); any = 1; }
    if (ok) *ok = any;
    return neg ? -v : v;
}

const char *u_strstr(const char *h, const char *n)
{
    int ln = u_strlen(n);
    if (!ln) return h;
    for (; *h; h++) if (*h == *n && !u_strncmp(h, n, ln)) return h;
    return 0;
}

static const char *find_key(const char *b, const char *key)
{
    int lk = u_strlen(key);
    for (int i = 0; b[i]; i++) {
        if (i && b[i - 1] != ' ' && b[i - 1] != '\n') continue;
        if (!u_strncmp(b + i, key, lk) && b[i + lk] == '=') return b + i + lk + 1;
    }
    return 0;
}

int u_field(const char *b, const char *key, int def)
{
    const char *p = find_key(b, key);
    int ok;
    if (!p) return def;
    int v = u_atoi(p, &ok);
    return ok ? v : def;
}

int u_field_str(const char *b, const char *key, char *out, int cap)
{
    const char *p = find_key(b, key);
    int k = 0;
    if (!p) { out[0] = 0; return -1; }
    while (*p && *p != ' ' && *p != '\n' && *p != '\r' && k < cap - 1) out[k++] = *p++;
    out[k] = 0;
    return k;
}

/* ---- math ----------------------------------------------------------------- */

float m_sqrt(float x)
{
    if (x <= 0.0f) return 0.0f;
#if defined(__ARM_FP) && !defined(ACARS_HOST)
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
#else
    float r = x > 1.0f ? x : 1.0f;
    for (int i = 0; i < 30; i++) r = 0.5f * (r + x / r);
    return r;
#endif
}

/* sin on [-pi, pi] after range reduction; ~1e-6 abs error */
float m_sin(float x)
{
    const float twopi = 2.0f * M_PIf;
    while (x > M_PIf) x -= twopi;
    while (x < -M_PIf) x += twopi;
    /* reduce to [-pi/2, pi/2] */
    if (x > 0.5f * M_PIf) x = M_PIf - x;
    else if (x < -0.5f * M_PIf) x = -M_PIf - x;
    float x2 = x * x;
    return x * (1.0f + x2 * (-1.0f / 6 + x2 * (1.0f / 120 + x2 * (-1.0f / 5040 + x2 * (1.0f / 362880)))));
}

float m_cos(float x) { return m_sin(x + 0.5f * M_PIf); }

float m_atan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0.0f && ay == 0.0f) return 0.0f;
    float a = ax > ay ? ay / ax : ax / ay;          /* 0..1 */
    float s = a * a;
    /* minimax atan on [0,1], ~1e-5 rad */
    float r = a * (0.99997726f + s * (-0.33262347f + s * (0.19354346f + s * (-0.11643287f + s * (0.05265332f + s * -0.01172120f)))));
    if (ay > ax) r = 0.5f * M_PIf - r;
    if (x < 0) r = M_PIf - r;
    if (y < 0) r = -r;
    return r;
}

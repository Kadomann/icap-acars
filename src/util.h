/* SPDX-License-Identifier: GPL-3.0-or-later
 * util.h - freestanding helpers for the ACARS app (no libc on the radio).
 * Copyright (c) 2026 ACARS app contributors. */
#ifndef ACARS_UTIL_H
#define ACARS_UTIL_H
#include <stdint.h>
#include <stddef.h>

void  *memset(void *d, int c, size_t n);
void  *memcpy(void *d, const void *s, size_t n);
void  *memmove(void *d, const void *s, size_t n);
int    memcmp(const void *a, const void *b, size_t n);

int    u_strlen(const char *s);
int    u_strncmp(const char *a, const char *b, int n);
char  *u_cpy(char *d, const char *s);                 /* returns end (points at NUL) */
char  *u_ncpy(char *d, const char *s, int n);         /* at most n chars, NUL-terminated, returns end */
char  *u_dec(char *d, int32_t v);                     /* signed decimal */
char  *u_decw(char *d, uint32_t v, int width, char pad);  /* unsigned, right aligned in width */
char  *u_hex(char *d, uint32_t v, int digits);
char  *u_pad(char *d, char *start, int width);        /* pad with blanks until d - start == width */
int    u_atoi(const char *s, int *ok);
const char *u_strstr(const char *h, const char *n);

/* parse an integer field "key=NN" from "k=v k=v" text; def if absent */
int    u_field(const char *b, const char *key, int def);
/* copy the value of "key=..." (up to blank / end of line) into out; returns length or -1 */
int    u_field_str(const char *b, const char *key, char *out, int cap);

/* small math (float, freestanding) */
float  m_sin(float x);
float  m_cos(float x);
float  m_atan2(float y, float x);
float  m_sqrt(float x);
#define M_PIf 3.14159265358979f

#endif

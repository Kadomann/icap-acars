/* SPDX-License-Identifier: GPL-3.0-or-later
 * country.h - country of an aircraft from its registration (ICAO nationality mark).
 * Copyright (c) 2026 ACARS app contributors. */
#ifndef COUNTRY_H
#define COUNTRY_H

typedef struct {
    const char *iso;           /* ISO 3166 alpha-2, e.g. "DE"; "" = unknown */
    const char *name;          /* short English name, e.g. "Germany"        */
} country_t;

/* registration as ACARS sends it, e.g. "D-AIXA", "N123AB", "B-1234", "VQ-BKS" */
country_t reg_country(const char *reg);

/* UTF-8 flag emoji (two regional indicator symbols) for an ISO code; returns end of d, "" if unknown */
char *flag_emoji(char *d, const char *iso);

#endif

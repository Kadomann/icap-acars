/* SPDX-License-Identifier: GPL-3.0-or-later
 * country.c - ICAO nationality marks -> country (registrations with a dash: the part before it).
 * Copyright (c) 2026 ACARS app contributors. */
#include "country.h"
#include "util.h"

static const struct { const char *mark, *iso, *name; } T[] = {
    { "A2", "BW", "Botswana" },    { "A4O", "OM", "Oman" },       { "A5", "BT", "Bhutan" },
    { "A6", "AE", "UAE" },         { "A7", "QA", "Qatar" },       { "A9C", "BH", "Bahrain" },
    { "AP", "PK", "Pakistan" },    { "B", "CN", "China" },        { "C", "CA", "Canada" },
    { "CC", "CL", "Chile" },       { "CN", "MA", "Morocco" },     { "CS", "PT", "Portugal" },
    { "CU", "CU", "Cuba" },        { "CX", "UY", "Uruguay" },     { "D", "DE", "Germany" },
    { "D2", "AO", "Angola" },      { "D4", "CV", "Cape Verde" },  { "E7", "BA", "Bosnia-Herz." },
    { "EC", "ES", "Spain" },       { "EI", "IE", "Ireland" },     { "EK", "AM", "Armenia" },
    { "EP", "IR", "Iran" },        { "ER", "MD", "Moldova" },     { "ES", "EE", "Estonia" },
    { "ET", "ET", "Ethiopia" },    { "EW", "BY", "Belarus" },     { "EX", "KG", "Kyrgyzstan" },
    { "EY", "TJ", "Tajikistan" },  { "EZ", "TM", "Turkmenistan" },{ "F", "FR", "France" },
    { "G", "GB", "United Kingdom" },{ "HA", "HU", "Hungary" },    { "HB", "CH", "Switzerland" },
    { "HC", "EC", "Ecuador" },     { "HI", "DO", "Dominican Rep." },{ "HK", "CO", "Colombia" },
    { "HL", "KR", "South Korea" }, { "HP", "PA", "Panama" },      { "HS", "TH", "Thailand" },
    { "HZ", "SA", "Saudi Arabia" },{ "I", "IT", "Italy" },        { "JA", "JP", "Japan" },
    { "JU", "MN", "Mongolia" },    { "JY", "JO", "Jordan" },      { "LN", "NO", "Norway" },
    { "LV", "AR", "Argentina" },   { "LX", "LU", "Luxembourg" },  { "LY", "LT", "Lithuania" },
    { "LZ", "BG", "Bulgaria" },    { "M", "IM", "Isle of Man" },  { "N", "US", "USA" },
    { "OB", "PE", "Peru" },        { "OD", "LB", "Lebanon" },     { "OE", "AT", "Austria" },
    { "OH", "FI", "Finland" },     { "OK", "CZ", "Czechia" },     { "OM", "SK", "Slovakia" },
    { "OO", "BE", "Belgium" },     { "OY", "DK", "Denmark" },     { "P4", "AW", "Aruba" },
    { "PH", "NL", "Netherlands" }, { "PK", "ID", "Indonesia" },   { "PP", "BR", "Brazil" },
    { "PR", "BR", "Brazil" },      { "PS", "BR", "Brazil" },      { "PT", "BR", "Brazil" },
    { "PU", "BR", "Brazil" },      { "RA", "RU", "Russia" },      { "RF", "RU", "Russia" },
    { "RP", "PH", "Philippines" }, { "S2", "BD", "Bangladesh" },  { "S5", "SI", "Slovenia" },
    { "S7", "SC", "Seychelles" },  { "SE", "SE", "Sweden" },      { "SP", "PL", "Poland" },
    { "SU", "EG", "Egypt" },       { "SX", "GR", "Greece" },      { "T7", "SM", "San Marino" },
    { "TC", "TR", "Turkey" },      { "TF", "IS", "Iceland" },     { "TS", "TN", "Tunisia" },
    { "UK", "UZ", "Uzbekistan" },  { "UN", "KZ", "Kazakhstan" },  { "UP", "KZ", "Kazakhstan" },
    { "UR", "UA", "Ukraine" },     { "VH", "AU", "Australia" },   { "VN", "VN", "Vietnam" },
    { "VT", "IN", "India" },       { "XA", "MX", "Mexico" },      { "XB", "MX", "Mexico" },
    { "XC", "MX", "Mexico" },      { "XU", "KH", "Cambodia" },    { "XY", "MM", "Myanmar" },
    { "YA", "AF", "Afghanistan" }, { "YI", "IQ", "Iraq" },        { "YK", "SY", "Syria" },
    { "YL", "LV", "Latvia" },      { "YR", "RO", "Romania" },     { "YU", "RS", "Serbia" },
    { "YV", "VE", "Venezuela" },   { "Z", "ZW", "Zimbabwe" },     { "Z3", "MK", "N. Macedonia" },
    { "ZA", "AL", "Albania" },     { "ZK", "NZ", "New Zealand" }, { "ZS", "ZA", "South Africa" },
    { "3B", "MU", "Mauritius" },   { "4K", "AZ", "Azerbaijan" },  { "4L", "GE", "Georgia" },
    { "4O", "ME", "Montenegro" },  { "4R", "LK", "Sri Lanka" },   { "4X", "IL", "Israel" },
    { "5A", "LY", "Libya" },       { "5B", "CY", "Cyprus" },      { "5H", "TZ", "Tanzania" },
    { "5N", "NG", "Nigeria" },     { "5Y", "KE", "Kenya" },       { "6Y", "JM", "Jamaica" },
    { "7T", "DZ", "Algeria" },     { "8Q", "MV", "Maldives" },    { "9A", "HR", "Croatia" },
    { "9G", "GH", "Ghana" },       { "9H", "MT", "Malta" },       { "9K", "KW", "Kuwait" },
    { "9M", "MY", "Malaysia" },    { "9N", "NP", "Nepal" },       { "9V", "SG", "Singapore" },
    { "9Y", "TT", "Trinidad+Tob." },
};

static const country_t NONE = { "", "" };

static country_t mk(const char *iso, const char *name) { country_t c = { iso, name }; return c; }

static int isdig(char c) { return c >= '0' && c <= '9'; }

country_t reg_country(const char *reg)
{
    char mark[8];
    int k = 0;
    const char *dash = 0;
    for (const char *p = reg; *p; p++) if (*p == '-') { dash = p; break; }
    if (dash) {
        for (const char *p = reg; p < dash && k < 7; p++) mark[k++] = *p;
        mark[k] = 0;
        const char *rest = dash + 1;
        /* special cases inside a mark */
        if (!u_strncmp(mark, "B", 2)) {
            if (rest[0] == 'H') return mk("HK", "Hong Kong");
            if (rest[0] == 'M') return mk("MO", "Macau");
            if (isdig(rest[0]) && u_strlen(rest) == 5) return mk("TW", "Taiwan");
        }
        if ((!u_strncmp(mark, "VP", 3) || !u_strncmp(mark, "VQ", 3)) && rest[0] == 'B') return mk("BM", "Bermuda");
        if (!u_strncmp(mark, "VP", 3) && rest[0] == 'C') return mk("KY", "Cayman Isl.");
        for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
            if (!u_strncmp(T[i].mark, mark, 8)) return mk(T[i].iso, T[i].name);
        return NONE;
    }
    /* no dash: USA (N + digit), Japan (JA + digit / letter), South Korea (HL + digit) */
    if (reg[0] == 'N' && isdig(reg[1])) return mk("US", "USA");
    if (reg[0] == 'J' && reg[1] == 'A' && reg[2]) return mk("JP", "Japan");
    if (reg[0] == 'H' && reg[1] == 'L' && isdig(reg[2])) return mk("KR", "South Korea");
    return NONE;
}

char *flag_emoji(char *d, const char *iso)
{
    if (!iso || iso[0] < 'A' || iso[0] > 'Z' || iso[1] < 'A' || iso[1] > 'Z') { *d = 0; return d; }
    for (int i = 0; i < 2; i++) {                  /* U+1F1E6 + letter: F0 9F 87 A6+k */
        *d++ = (char)0xF0; *d++ = (char)0x9F; *d++ = (char)0x87; *d++ = (char)(0xA6 + (iso[i] - 'A'));
    }
    *d = 0;
    return d;
}

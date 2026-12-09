/* SPDX-License-Identifier: GPL-3.0-or-later
 * acars_msg.h - ACARS block -> message fields, label names, route and position extraction.
 * Copyright (c) 2026 ACARS app contributors. */
#ifndef ACARS_MSG_H
#define ACARS_MSG_H
#include "acars_rx.h"

typedef struct {
    char mode;                 /* '2' = Category A, others Category B                        */
    char reg[8];               /* aircraft registration (leading dots removed), e.g. "D-AIXX"*/
    char ack;                  /* ACK technical ('!' = NAK)                                  */
    char label[3];             /* e.g. "H1", "_d" (0x7f shown as 'd')                         */
    char bid;                  /* block id: '0'..'9' downlink (air->ground), letters uplink */
    int  down;                 /* 1 = air -> ground                                          */
    int  more;                 /* 1 = ETB: more blocks of this message follow                 */
    char msgno[5];             /* downlink message number, e.g. "M17A"                        */
    char flight[7];            /* downlink flight id, e.g. "LH0400"                           */
    char text[ACARS_MAXBLK + 1];/* message text, CR/LF -> '\n', other controls -> '.'         */
    int  lvl_db, fixed;
} acars_msg_t;

typedef struct {
    float lat, lon;            /* degrees, + = N / E   */
    int   alt_ft;              /* -1 = unknown         */
    const char *src;           /* "ADS-C", "POS", "DEC" */
} acars_pos_t;

int         acars_msg_parse(const acars_blk_t *b, acars_msg_t *m);       /* 0 ok, <0 not an ACARS message */
const char *acars_label_name(const char *label);                          /* short description or ""        */
int         acars_msg_route(const acars_msg_t *m, char *dep, char *arr);  /* 4-letter ICAO codes, 1 if found */
int         acars_msg_position(const acars_msg_t *m, acars_pos_t *p);     /* 1 if a position was found       */
void        acars_msg_format_head(const acars_msg_t *m, char *out, int cap);

/* great circle distance (km) and initial bearing (deg 0..359) from (lat1,lon1) to (lat2,lon2) */
void        geo_dist_brg(float lat1, float lon1, float lat2, float lon2, float *km, int *brg);
/* "4807.038N" / "01131.000E" (as in @MYPOS) -> degrees; returns 1 on success */
int         geo_parse_dm(const char *s, float *deg);

#endif

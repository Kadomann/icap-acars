/* SPDX-License-Identifier: GPL-3.0-or-later
 * rxhist.h - hand decoded aircraft to the radio's own RX History (IC-705, firmware 20261204v17+):
 * a DV RX header through "@DVHDR" (the radio shows "RX: <flight>" and stores a record) and, when the
 * message carried a position, a D-PRS line through "@DVSD" (the radio adds the position, so the
 * RX History shows distance and bearing).  Same path as APRS.APP uses for APRS stations.
 * Copyright (c) 2026 ACARS app contributors. */
#ifndef RXHIST_H
#define RXHIST_H

/* 1 = the firmware offers @RADIO / @DVHDR / @DVSD */
int  rxh_probe(void);
/* queue one aircraft: id = flight or registration (up to 8 chars used), pos optional */
void rxh_queue(const char *id, const char *comment, int has_pos, float lat, float lon, int alt_ft);
/* advance the hand-over state machine; call about every 200 ms (never blocks long) */
void rxh_poll(unsigned now_ms);
/* entries waiting */
int  rxh_pending(void);

#endif

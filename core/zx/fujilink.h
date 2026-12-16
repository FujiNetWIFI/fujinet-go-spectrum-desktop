/*
 * fujilink.h -- the FujiNet card's link: FujiBus (SLIP-framed) over TCP to the
 * FujiNet runtime's BoIP listener.
 *
 * The contract of the firmware's pico/common/emu/fujitcp.c (what the card's
 * MAME device uses), made portable (Winsock) and resilient: the desktop's
 * FujiNet can start after the machine, restart, or be an external one, so a
 * transaction with no link redials (at most once a second) instead of
 * failing for good. Unsolicited DBC push frames that arrive mid-transaction go
 * to fujimail_inbound(), as fujitcp's do.
 *
 * Every frame each way can be reported to a tap (the debugger's FujiNet tab).
 * Called from the card's service thread only (core0's side).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_FUJILINK_H
#define ZX_FUJILINK_H

#include <stdbool.h>
#include <stdint.h>

#include "fujibus.h"

#ifdef __cplusplus
extern "C" {
#endif

/* "host:port" to dial. The first transaction dials. */
void fujilink_set_endpoint(const char *hostport);
void fujilink_close(void);
bool fujilink_up(void);
/* Dial if the link is down (at most once a second): the card shows the link's
 * state before anything is sent, so its service loop keeps it up. */
void fujilink_keepalive(void);
/* Another thread: end a transaction in flight (the Spectrum is going off). */
void fujilink_abort(void);

fb_status_t fujilink_transact(uint8_t device, uint8_t command,
                              const fb_param_t *params, unsigned nparams,
                              const uint8_t *payload, uint16_t payload_len,
                              uint32_t timeout_ms, fb_reply_t *reply);
void fujilink_send_bare(uint8_t device, uint8_t command,
                        const uint8_t *payload, uint16_t payload_len);

/* The wire tap: dir 0 = card to FujiNet, 1 = FujiNet to card; the SLIP frame
 * as sent or received. Any thread may set it; NULL removes it. */
typedef void (*fujilink_tap_fn)(void *ctx, int dir, const uint8_t *frame, unsigned len);
void fujilink_set_tap(fujilink_tap_fn fn, void *ctx);

#ifdef __cplusplus
}
#endif

#endif

/*
 * slotboot.h -- what the card can't boot from slot 1, fetched for FUSE.
 *
 * The card boots only 16K cartridges: FujiNet sends nothing for a tape or a
 * snapshot, and CONFIG says "No boot image in slot 1." The desktop loads
 * those through FUSE's own loaders instead. These calls find slot 1's file
 * and fetch it over the card's FujiNet link (N8), so they work with an
 * external FujiNet too. The card's service thread only: the link is its.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_SLOTBOOT_H
#define ZX_SLOTBOOT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Device slot `slot`'s full path and its host slot's name, as FujiNet has
 * them. 0, or -1 with why. */
int slotboot_locate(uint8_t slot, char *host, size_t hostsz, char *path, size_t pathsz,
                    char *why, size_t whysz);

/* The N: devicespec that reads `path` on `host`: N:TNFS://host/path for a
 * name, N:SD://path for the SD card, the host itself when it is a URL. */
void slotboot_spec(const char *host, const char *path, char *dst, size_t dstsz);

/* The file through N8 until end of file: malloc'd bytes (the caller frees)
 * and their count, or NULL with why. Gives up past `max` bytes or after
 * `budget_ms`. progress(got, ctx), if set, after every read. */
uint8_t *slotboot_fetch(const char *spec, size_t max, uint32_t budget_ms, size_t *len,
                        void (*progress)(size_t got, void *ctx), void *ctx,
                        char *why, size_t whysz);

#ifdef __cplusplus
}
#endif

#endif

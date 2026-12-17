/*
 * slotboot.c -- see slotboot.h.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "slotboot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "fujilink.h"

/* fujinet-lib's fujinet-commands.h */
#define FUJICMD_READ_DEVICE_SLOTS   0xF2
#define FUJICMD_READ_HOST_SLOTS     0xF4
#define FUJICMD_GET_DEVICE_FULLPATH 0xDA

#define HOST_SLOTS     8
#define HOST_SLOT_LEN  32                /* HostSlot */
#define DEVICE_SLOT_LEN (2 + 36)         /* DeviceSlot: hostSlot, mode, file[FILE_MAXLEN] */
#define FULLPATH_LEN   256               /* MAX_FILENAME_LEN */

#define NET_UNIT      FUJI_DEVICEID_NET_LAST   /* N8: CONFIG uses no N: unit */
#define NET_READ_MODE 4
#define NET_EOF       136
#define READ_CHUNK    1024u              /* a whole reply in the card's mailbox */
#define STEP_MS       15000u             /* one transaction */

static uint64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)(t.tv_nsec / 1000000);
}

static void nap_ms(unsigned ms)
{
    struct timespec t = {0, (long)ms * 1000000L};
    nanosleep(&t, NULL);
}

/* One call that must come back ACKed with at least `need` bytes. */
static int ask(uint8_t device, uint8_t command, const fb_param_t *params, unsigned nparams,
               const uint8_t *payload, uint16_t payload_len, uint16_t need, fb_reply_t *r)
{
    if (fujilink_transact(device, command, params, nparams, payload, payload_len, STEP_MS, r) !=
        FB_OK)
        return -1;
    if (r->command != CMD_FUJI_ACK || r->data_len < need)
        return -2;
    return 0;
}

/* `len` bytes as a C string: up to the first NUL, cut to fit. */
static void copy_str(char *dst, size_t dstsz, const uint8_t *src, size_t len)
{
    size_t n = 0;
    while (n < len && src[n] && n + 1 < dstsz)
        n++;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int slotboot_locate(uint8_t slot, char *host, size_t hostsz, char *path, size_t pathsz,
                    char *why, size_t whysz)
{
    fb_reply_t r;
    fb_param_t p = {slot, 1};
    uint8_t host_slot;

    if (ask(FUJI_DEVICEID_FUJINET, FUJICMD_READ_DEVICE_SLOTS, NULL, 0, NULL, 0,
            (uint16_t)((slot + 1) * DEVICE_SLOT_LEN), &r) != 0)
    {
        snprintf(why, whysz, "FujiNet did not list its drive slots");
        return -1;
    }
    host_slot = r.data[slot * DEVICE_SLOT_LEN];
    if (host_slot >= HOST_SLOTS)
    {
        snprintf(why, whysz, "slot %u has no host", slot + 1u);
        return -1;
    }

    if (ask(FUJI_DEVICEID_FUJINET, FUJICMD_GET_DEVICE_FULLPATH, &p, 1, NULL, 0, 1, &r) != 0)
    {
        snprintf(why, whysz, "FujiNet did not give slot %u's path", slot + 1u);
        return -1;
    }
    copy_str(path, pathsz, r.data, r.data_len < FULLPATH_LEN ? r.data_len : FULLPATH_LEN);

    if (ask(FUJI_DEVICEID_FUJINET, FUJICMD_READ_HOST_SLOTS, NULL, 0, NULL, 0,
            HOST_SLOTS * HOST_SLOT_LEN, &r) != 0)
    {
        snprintf(why, whysz, "FujiNet did not list its hosts");
        return -1;
    }
    copy_str(host, hostsz, r.data + host_slot * HOST_SLOT_LEN, HOST_SLOT_LEN);
    if (!path[0] || !host[0])
    {
        snprintf(why, whysz, "slot %u is empty", slot + 1u);
        return -1;
    }
    return 0;
}

void slotboot_spec(const char *host, const char *path, char *dst, size_t dstsz)
{
    const char *rel = path;
    size_t hl = strlen(host);

    while (*rel == '/')
        rel++;
    while (hl > 0 && host[hl - 1] == '/')
        hl--;
    if (!strcasecmp(host, "SD"))
        snprintf(dst, dstsz, "N:SD:///%s", rel);
    else if (strstr(host, "://"))
        snprintf(dst, dstsz, "N:%.*s/%s", (int)hl, host, rel);
    else
        snprintf(dst, dstsz, "N:TNFS://%.*s/%s", (int)hl, host, rel);
}

uint8_t *slotboot_fetch(const char *spec, size_t max, uint32_t budget_ms, size_t *len,
                        void (*progress)(size_t got, void *ctx), void *ctx,
                        char *why, size_t whysz)
{
    const fb_param_t open_params[2] = {{NET_READ_MODE, 1}, {0, 1}};
    const uint64_t start = now_ms();
    fb_reply_t r;
    uint8_t *buf = NULL;
    size_t got = 0, cap = 0;
    int rc;

    *len = 0;
    rc = ask(NET_UNIT, CMD_NET_OPEN, open_params, 2, (const uint8_t *)spec,
             (uint16_t)strlen(spec), 0, &r);
    if (rc != 0)
    {
        snprintf(why, whysz, rc == -1 ? "no answer from FujiNet" : "FujiNet could not open it");
        return NULL;
    }

    for (;;)
    {
        uint16_t avail;
        uint8_t connected, err;
        fb_param_t want;

        if (now_ms() - start > budget_ms)
        {
            snprintf(why, whysz, "it took too long to fetch");
            goto fail;
        }
        if (ask(NET_UNIT, CMD_NET_STATUS, NULL, 0, NULL, 0, 4, &r) != 0)
        {
            snprintf(why, whysz, "FujiNet stopped answering");
            goto fail;
        }
        avail = (uint16_t)(r.data[0] | (r.data[1] << 8));
        connected = r.data[2];
        err = r.data[3];
        if (avail == 0)
        {
            if (err == NET_EOF || !connected)
                break;
            if (err > 1)
            {
                snprintf(why, whysz, "FujiNet error %u while reading", err);
                goto fail;
            }
            nap_ms(5);
            continue;
        }

        want.value = avail < READ_CHUNK ? avail : READ_CHUNK;
        want.size = 2;
        if (got + want.value > max)
        {
            snprintf(why, whysz, "it is over %zuK", max / 1024u);
            goto fail;
        }
        if (ask(NET_UNIT, CMD_NET_READ, &want, 1, NULL, 0, 1, &r) != 0)
        {
            snprintf(why, whysz, "FujiNet stopped answering");
            goto fail;
        }
        if (got + r.data_len > cap)
        {
            size_t ncap = cap ? cap * 2 : 64u * 1024u;
            uint8_t *nb;
            while (ncap < got + r.data_len)
                ncap *= 2;
            nb = realloc(buf, ncap);
            if (!nb)
            {
                snprintf(why, whysz, "out of memory");
                goto fail;
            }
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + got, r.data, r.data_len > want.value ? want.value : r.data_len);
        got += r.data_len > want.value ? want.value : r.data_len;
        if (progress)
            progress(got, ctx);
    }

    fujilink_transact(NET_UNIT, CMD_NET_CLOSE, NULL, 0, NULL, 0, STEP_MS, &r);
    if (got == 0)
    {
        free(buf);
        snprintf(why, whysz, "it is empty");
        return NULL;
    }
    *len = got;
    return buf;

fail:
    fujilink_transact(NET_UNIT, CMD_NET_CLOSE, NULL, 0, NULL, 0, STEP_MS, &r);
    free(buf);
    return NULL;
}

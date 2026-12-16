/*
 * fujilink.c -- see fujilink.h.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "fujilink.h"
#include "fujimail.h"
#include "fuji_mailbox.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
#define SEND_FLAGS 0
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define sock_close close
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif
#endif

/* A 6-byte header plus a 1K reply (FUJIMAIL_RX_MAX), doubled for SLIP's worst
 * case, plus two delimiters. */
#define RX_RAW_MAX (2 * (6 + 1024) + 2)
#define REDIAL_MS  1000u
#define CONNECT_MS 1000

static sock_t s_fd = SOCK_BAD;
static char s_endpoint[256] = "127.0.0.1:11530";
static uint64_t s_last_dial;
static atomic_bool s_up;
static atomic_bool s_endpoint_changed;

static _Atomic(fujilink_tap_fn) s_tap;
static void *_Atomic s_tap_ctx;

static void dial(void);

static uint64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)(t.tv_nsec / 1000000);
}

void fujilink_set_tap(fujilink_tap_fn fn, void *ctx)
{
    atomic_store(&s_tap_ctx, ctx);
    atomic_store(&s_tap, fn);
}

static void tap(int dir, const uint8_t *frame, unsigned len)
{
    fujilink_tap_fn fn = atomic_load(&s_tap);
    if (fn)
        fn(atomic_load(&s_tap_ctx), dir, frame, len);
}

/* Only the card's service thread dials, sends and closes; another thread
 * changing the endpoint just asks for a redial. */
void fujilink_set_endpoint(const char *hostport)
{
    static char next[256];
    snprintf(next, sizeof next, "%s", hostport && *hostport ? hostport : "127.0.0.1:11530");
    if (strcmp(next, s_endpoint) != 0)
    {
        snprintf(s_endpoint, sizeof s_endpoint, "%s", next);
        atomic_store(&s_endpoint_changed, true);
    }
}

void fujilink_keepalive(void)
{
    dial();
}

void fujilink_abort(void)
{
    sock_t fd = s_fd;
    if (fd != SOCK_BAD)
#ifdef _WIN32
        shutdown(fd, SD_BOTH);
#else
        shutdown(fd, SHUT_RDWR);
#endif
}

bool fujilink_up(void)
{
    return atomic_load(&s_up);
}

void fujilink_close(void)
{
    if (s_fd != SOCK_BAD)
    {
        sock_close(s_fd);
        s_fd = SOCK_BAD;
    }
    atomic_store(&s_up, false);
}

static int set_nonblocking(sock_t fd, int on)
{
#ifdef _WIN32
    u_long mode = on ? 1 : 0;
    return ioctlsocket(fd, FIONBIO, &mode) == 0 ? 0 : -1;
#else
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0)
        return -1;
    return fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
#endif
}

/* Connect with a timeout; leaves the socket non-blocking. */
static sock_t dial_one(const struct addrinfo *ai)
{
    sock_t fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    fd_set wf;
    struct timeval tv;
    int err = 0;
    socklen_t errlen = sizeof err;

    if (fd == SOCK_BAD)
        return SOCK_BAD;
    set_nonblocking(fd, 1);
    if (connect(fd, ai->ai_addr, (socklen_t)ai->ai_addrlen) == 0)
        return fd;
    FD_ZERO(&wf);
    FD_SET(fd, &wf);
    tv.tv_sec = CONNECT_MS / 1000;
    tv.tv_usec = (CONNECT_MS % 1000) * 1000;
    if (select((int)fd + 1, NULL, &wf, NULL, &tv) == 1 &&
        getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&err, &errlen) == 0 && err == 0)
        return fd;
    sock_close(fd);
    return SOCK_BAD;
}

static void dial(void)
{
    char host[256], portstr[16], *colon;
    struct addrinfo hints, *res = NULL, *ai;
    int one = 1;

#ifdef _WIN32
    static int wsa_up;
    if (!wsa_up)
    {
        WSADATA wsa;
        wsa_up = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
        if (!wsa_up)
            return;
    }
#endif
    if (atomic_exchange(&s_endpoint_changed, false))
        fujilink_close();
    if (s_fd != SOCK_BAD)
        return;
    if (s_last_dial && now_ms() - s_last_dial < REDIAL_MS)
        return;
    s_last_dial = now_ms();

    snprintf(host, sizeof host, "%s", s_endpoint);
    colon = strrchr(host, ':');
    snprintf(portstr, sizeof portstr, "%s", colon ? colon + 1 : "11530");
    if (colon)
        *colon = '\0';
    if (host[0] == '\0')
        snprintf(host, sizeof host, "127.0.0.1");

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || res == NULL)
        return;
    /* Walk every result: "localhost" usually resolves to ::1 first, while
     * FujiNet's BoIP listener binds 127.0.0.1 only. */
    for (ai = res; ai != NULL && s_fd == SOCK_BAD; ai = ai->ai_next)
        s_fd = dial_one(ai);
    freeaddrinfo(res);
    if (s_fd == SOCK_BAD)
        return;
    setsockopt(s_fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(s_fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    atomic_store(&s_up, true);
}

/* A send that would wait, rather than one that failed. */
static bool send_would_block(void)
{
#ifdef _WIN32
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

/* All of buf, or -1: on an error (a socket shut down by fujilink_abort fails
 * at once, and select calls it writable: retrying that spun forever) or when
 * FujiNet takes nothing for 2 s. */
static int send_all(const uint8_t *buf, size_t len)
{
    size_t done = 0;
    const uint64_t deadline = now_ms() + 2000;
    while (done < len)
    {
        fd_set wf;
        struct timeval tv = {0, 100 * 1000};
        long n = (long)send(s_fd, (const char *)buf + done, (int)(len - done), SEND_FLAGS);
        if (n > 0)
        {
            done += (size_t)n;
            continue;
        }
        if (n == 0 || !send_would_block() || now_ms() >= deadline)
            return -1;
        FD_ZERO(&wf);
        FD_SET(s_fd, &wf);
        if (select((int)s_fd + 1, NULL, &wf, NULL, &tv) < 0)
            return -1;
    }
    return 0;
}

/* Read one complete SLIP frame (two 0xC0 delimiters) or time out. */
static fb_status_t read_frame(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms)
{
    size_t n = 0;
    int ends = 0;
    uint64_t deadline = now_ms() + timeout_ms;

    for (;;)
    {
        fd_set rf;
        struct timeval tv;
        uint64_t now = now_ms();
        long remain;

        if (now >= deadline)
            return FB_ETIMEOUT;
        remain = (long)(deadline - now);
        tv.tv_sec = remain / 1000;
        tv.tv_usec = (remain % 1000) * 1000;
        FD_ZERO(&rf);
        FD_SET(s_fd, &rf);
        switch (select((int)s_fd + 1, &rf, NULL, NULL, &tv))
        {
        case 0:
            return FB_ETIMEOUT;
        case -1:
            return FB_ENOLINK;
        default:
            break;
        }
        while (n < cap)
        {
            unsigned char c;
            long r = (long)recv(s_fd, (char *)&c, 1, 0);
            if (r == 0)
                return FB_ENOLINK;          /* closed */
            if (r < 0)
            {
#ifdef _WIN32
                if (WSAGetLastError() == WSAEWOULDBLOCK)
                    break;
#else
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                    break;
#endif
                return FB_ENOLINK;
            }
            buf[n++] = c;
            if (c == 0xC0 && ++ends == 2)
            {
                *out_len = n;
                return FB_OK;
            }
        }
        if (n >= cap)
            return FB_ETOOBIG;
    }
}

fb_status_t fujilink_transact(uint8_t device, uint8_t command,
                              const fb_param_t *params, unsigned nparams,
                              const uint8_t *payload, uint16_t payload_len,
                              uint32_t timeout_ms, fb_reply_t *reply)
{
    static uint8_t req[FN_TX_MAX + 64];
    static uint8_t raw[RX_RAW_MAX];
    size_t reqlen, rawlen;
    fb_status_t st;

    dial();
    if (s_fd == SOCK_BAD)
        return FB_ENOLINK;

    reqlen = fujibus_build_request(device, command, params, nparams,
                                   payload, payload_len, req, sizeof req);
    if (reqlen == 0)
        return FB_ETOOBIG;
    tap(0, req, (unsigned)reqlen);
    if (send_all(req, reqlen) != 0)
    {
        fujilink_close();
        return FB_ENOLINK;
    }
    for (;;)
    {
        st = read_frame(raw, sizeof raw, &rawlen, timeout_ms);
        if (st == FB_ENOLINK)
            fujilink_close();
        if (st != FB_OK)
            return st;
        tap(1, raw, (unsigned)rawlen);
        if (!fujibus_parse_reply(raw, rawlen, reply))
            return FB_EBADFRAME;
        /* A push frame proves the link alive, so the deadline restarts. */
        if (!fujimail_inbound(reply))
            return FB_OK;
    }
}

void fujilink_send_bare(uint8_t device, uint8_t command,
                        const uint8_t *payload, uint16_t payload_len)
{
    uint8_t frame[64];
    size_t n = fujibus_build_request(device, command, NULL, 0,
                                     payload, payload_len, frame, sizeof frame);
    if (n && s_fd != SOCK_BAD)
    {
        tap(0, frame, (unsigned)n);
        if (send_all(frame, n) != 0)
            fujilink_close();
    }
}

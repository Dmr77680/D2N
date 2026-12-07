// D2N: a reader of the NEX traffic a game sends to Nextendo inside its TLS connection, for the log only (hle_nxssl.c feeds it what the game writes and what it reads).
// The bytes are WebSocket frames (RFC 6455: the client's masked), each carrying PRUDP Lite packets (12-byte header: 0x80, option length, payload size, stream types,
// source / destination port, fragment id, type and flags, sequence id), whose DATA payloads, put back together over fragments (the last has fragment id 0), are RMC
// messages: a call (size, protocol | 0x80, call id, method id) or an answer (size, protocol, success; then call id and method id | 0x8000, or the error code and call id).
// It says which NEX call the game made and what the server answered, the error codes included, and the shape of the station URLs ("prudp:/...") that go by, never their
// addresses (the address only as private / public / none). It changes nothing.
#ifndef NEX_TRACE_H
#define NEX_TRACE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *ws; size_t wl;      // WebSocket bytes not yet a whole frame
    unsigned char *fr; size_t fl;      // a fragmented RMC message so far
} nex_dir;
typedef void (*nex_say_fn)(const char *line);
enum { NEX_WS_CAP = 1 << 16, NEX_FR_CAP = 1 << 16 };

static const char *nex_proto_name(unsigned p) {
    switch (p) {
    case 3: return "NATTraversal"; case 10: return "Authentication"; case 11: return "SecureConnection"; case 14: return "NotificationEvents";
    case 21: return "MatchMaking"; case 50: return "MatchMakingExt"; case 101: return "Friends"; case 109: return "MatchmakeExtension"; case 112: return "Ranking";
    case 115: return "DataStore"; case 116: return "Utility"; case 117: return "Subscriber"; case 118: return "Subscription"; case 120: return "MatchmakeReferee";
    default: return "?";
    }
}
static unsigned nex_u16(const unsigned char *b) { return (unsigned)b[0] | (unsigned)b[1] << 8; }
static uint32_t nex_u32(const unsigned char *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

static int nex_private(const char *ip) {
    int a, b, c, d; if (sscanf(ip, "%d.%d.%d.%d", &a, &b, &c, &d) != 4) return -1;
    if (!a && !b && !c && !d) return 2;
    return a == 10 || a == 127 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31) || (a == 100 && b >= 64 && b <= 127) || (a == 169 && b == 254);
}
// Each station URL in an RMC body: its scheme and fields, the address as its kind
static void nex_stations(const unsigned char *b, size_t n, const char *dir, nex_say_fn say, int *budget) {
    for (size_t i = 0; i + 8 < n && *budget > 0; i++) {
        size_t sch = !memcmp(b + i, "prudp:/", 7) ? 7 : i + 8 < n && !memcmp(b + i, "prudps:/", 8) ? 8 : 0;
        if (!sch) continue;
        size_t e = i; while (e < n && b[e] >= 0x20 && b[e] < 0x7f) e++;
        char out[400]; size_t o = (size_t)snprintf(out, sizeof out, "nex %s station %.*s", dir, (int)sch - 2, (const char *)b + i);
        size_t k = i + sch;
        while (k < e && o < sizeof out - 40) {
            size_t f = k; while (f < e && b[f] != ';') f++;
            const unsigned char *eq = memchr(b + k, '=', f - k);
            if (eq && (size_t)(eq - (b + k)) == 7 && !memcmp(b + k, "address", 7)) {
                char ip[48]; size_t l = (size_t)(b + f - (eq + 1)); if (l >= sizeof ip) l = sizeof ip - 1; memcpy(ip, eq + 1, l); ip[l] = 0;
                int p = nex_private(ip);
                o += (size_t)snprintf(out + o, sizeof out - o, " address=%s", p == 2 ? "0.0.0.0" : p == 1 ? "<private>" : p == 0 ? "<public>" : "<name>");
            } else if (eq && (size_t)(eq - (b + k)) == 2 && !memcmp(b + k, "Pa", 2)) {   // the private address the server saw: only its kind
                char ip[48]; size_t l = (size_t)(b + f - (eq + 1)); if (l >= sizeof ip) l = sizeof ip - 1; memcpy(ip, eq + 1, l); ip[l] = 0;
                int p = nex_private(ip);
                o += (size_t)snprintf(out + o, sizeof out - o, " Pa=%s", p == 2 ? "0.0.0.0" : p == 1 ? "<private>" : p == 0 ? "<public>" : "<name>");
            } else if (eq && !((size_t)(eq - (b + k)) == 3 && !memcmp(b + k, "PID", 3)) && !((size_t)(eq - (b + k)) == 3 && !memcmp(b + k, "CID", 3)) && !((size_t)(eq - (b + k)) == 5 && !memcmp(b + k, "RVCID", 5))) {
                o += (size_t)snprintf(out + o, sizeof out - o, " %.*s", (int)(f - k), (const char *)b + k);
            }
            k = f + 1;
        }
        if (o > sizeof out - 1) o = sizeof out - 1;
        say(out); (*budget)--;
        i = e;
    }
}
static void nex_rmc(const unsigned char *b, size_t n, int out, nex_say_fn say, int *budget) {
    if (n < 5 || *budget <= 0) return;
    uint32_t size = nex_u32(b); unsigned p = b[4] & 0x7f; size_t h = 5; int req = b[4] & 0x80;
    if (p == 0x7f) { if (n < 7) return; p = nex_u16(b + 5); h = 7; }
    const char *dir = out ? ">" : "<";
    char line[200];
    if (req) {
        if (n < h + 8) return;
        snprintf(line, sizeof line, "nex %s call %s (%u) method %u, call id %u, %u bytes", dir, nex_proto_name(p), p, (unsigned)nex_u32(b + h + 4), (unsigned)nex_u32(b + h), (unsigned)size);
    } else {
        if (n < h + 9) return;
        if (b[h]) snprintf(line, sizeof line, "nex %s answer %s (%u) method %u, call id %u: ok, %u bytes", dir, nex_proto_name(p), p, (unsigned)(nex_u32(b + h + 5) & 0x7fff), (unsigned)nex_u32(b + h + 1), (unsigned)size);
        else snprintf(line, sizeof line, "nex %s answer %s (%u), call id %u: ERROR 0x%08x", dir, nex_proto_name(p), p, (unsigned)nex_u32(b + h + 5), (unsigned)nex_u32(b + h + 1));
    }
    say(line); (*budget)--;
    nex_stations(b, n, dir, say, budget);
}
// One PRUDP Lite run (a WebSocket frame's payload)
static void nex_prudp(nex_dir *d, const unsigned char *b, size_t n, int out, nex_say_fn say, int *budget) {
    while (n >= 12 && b[0] == 0x80) {
        size_t opt = b[1], pay = nex_u16(b + 2), tot = 12 + opt + pay;
        if (tot > n) return;
        unsigned tf = nex_u16(b + 8), type = tf & 0xf, flags = tf >> 4, frag = b[7];
        if (type == 3 && *budget > 0) { say(out ? "nex > PRUDP disconnect" : "nex < PRUDP disconnect"); (*budget)--; }
        if (type == 2 && !(flags & 1) && pay) {
            if (!d->fr) d->fr = malloc(NEX_FR_CAP);
            if (d->fr) {
                if (d->fl + pay <= NEX_FR_CAP) { memcpy(d->fr + d->fl, b + 12 + opt, pay); d->fl += pay; } else d->fl = 0;
                if (!frag) { nex_rmc(d->fr, d->fl, out, say, budget); d->fl = 0; }
            }
        }
        b += tot; n -= tot;
    }
}
// Bytes of one direction, in order
static void nex_feed(nex_dir *d, const unsigned char *b, size_t n, int out, nex_say_fn say, int *budget) {
    if (!d->ws) d->ws = malloc(NEX_WS_CAP);
    if (!d->ws || *budget <= 0) return;
    while (n) {
        size_t k = NEX_WS_CAP - d->wl < n ? NEX_WS_CAP - d->wl : n;
        memcpy(d->ws + d->wl, b, k); d->wl += k; b += k; n -= k;
        for (;;) {
            unsigned char *w = d->ws; size_t l = d->wl;
            if (l < 2) break;
            if (!memcmp(w, "HTTP/", 5) || !memcmp(w, "GET ", 4)) {   // the upgrade: skip to the end of its headers
                unsigned char *e = NULL; for (size_t i = 0; i + 3 < l; i++) if (!memcmp(w + i, "\r\n\r\n", 4)) { e = w + i + 4; break; }
                if (!e) { if (l == NEX_WS_CAP) d->wl = 0; break; }
                size_t used = (size_t)(e - w); memmove(w, e, l - used); d->wl -= used; continue;
            }
            int masked = w[1] & 0x80; uint64_t len = w[1] & 0x7f; size_t h = 2;
            if (len == 126) { if (l < 4) break; len = (uint64_t)w[2] << 8 | w[3]; h = 4; }
            else if (len == 127) { if (l < 10) break; len = 0; for (int i = 0; i < 8; i++) len = len << 8 | w[2 + i]; h = 10; }
            size_t mk = h; if (masked) h += 4;
            if (len > NEX_WS_CAP - h) { d->wl = 0; break; }   // not a frame we can read: start again from the next bytes
            if (l < h + len) { if (l == NEX_WS_CAP) d->wl = 0; break; }
            if (masked) for (size_t i = 0; i < len; i++) w[h + i] ^= w[mk + (i & 3)];
            unsigned op = w[0] & 0xf;
            if (op == 2 || op == 0) nex_prudp(d, w + h, (size_t)len, out, say, budget);
            else if (op == 8 && *budget > 0) { say(out ? "nex > WebSocket close" : "nex < WebSocket close"); (*budget)--; }
            size_t used = h + (size_t)len; memmove(w, w + used, l - used); d->wl -= used;
        }
    }
}
static void nex_free(nex_dir *d) { free(d->ws); free(d->fr); memset(d, 0, sizeof *d); }
#endif

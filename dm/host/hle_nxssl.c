// D2N: the console's ssl service (nn::ssl) for games online on Rustendo Network, Android only (hle_net.c calls in here when nx_on()).
// Mario Kart World never needed it: its gRPC channel carries its own OpenSSL. Mario Kart 8 Deluxe (NEX, SDK 4) asks the system's ssl service instead: on 2026-12-07 its first
// TLS connection to the game server (g2b309e01-lp1.s.n.srv.nintendo.net, port 443) was opened and closed with 0 bytes sent, because every nn::ssl call failed (hle_net.c SSF).
// Here a Connection is a TLS client of mbedTLS (dm/third_party/mbedtls, Apache-2.0) over the phone's socket under the game's descriptor (nx_host_fd, duplicated so the
// game's own close does not end it): the server name the game gave, else the name the rules last redirected (nx_redirect_name; the server routes on it), ALPN
// http/1.1. The server is checked as Rustendo asks (rustendo.network/docs/recomp, TLS pinning): its key against the session's pins (GET /api/tls-pins: base64
// SHA-256 of the leaf certificate's SubjectPublicKeyInfo), else, for a server that publishes none, its chain against the session's CA; a server that passes
// neither is refused. Game objects (nn::ssl::Context / Connection) are only keys: the host keeps its state in a table by their address.
// Results are the ssl service's (module 123): 204 would block, 205 timeout; a failure with no closer code is 999 as DEN's (ResultInternalError, made up).
#include "hle.h"
#include "hle_rustendo.h"
#include "hle_nxssl.h"
#include "nex_trace.h"
#include <string.h>
#include <pthread.h>

#if defined(__linux__)
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/socket.h>
#include "mbedtls/ssl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"   // (its error codes only)
#include "mbedtls/base64.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#define SSL_RES(d) ((uint32_t)(123u | ((uint32_t)(d) << 9)))
#define R_WOULDBLOCK SSL_RES(204)
#define R_TIMEOUT SSL_RES(205)
#define R_NOSOCKET SSL_RES(103)
#define R_INTERNAL SSL_RES(999)
enum { IO_BLOCKING = 1, IO_NONBLOCKING = 2 };
enum { CN_MAX = 64 };

typedef struct {
    uintptr_t self;               // the game's nn::ssl::Connection, 0: free slot
    int guest_fd, fd, io_mode, done, verify, refused;   // refused: the server failed the key check (peer_trusted); the connection stays unusable
    uint32_t last;                // GetLastError's result
    uint64_t id, sent, rcvd;
    char host[256];
    mbedtls_ssl_context ssl;
    int ssl_up;
    unsigned char rbuf[16384]; size_t rlen;   // decrypted bytes a Peek took and a Read has not yet (mbedTLS has no peek)
    nex_dir nex[2];               // nex_trace.h: what the game read [0] and wrote [1], read as NEX calls for the log
} cn_t;

static cn_t g_cn[CN_MAX];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   // the table; a connection's own calls are the game's (one thread at a time per connection)
static mbedtls_ssl_config g_conf;
static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_drbg;
static int g_ready = -1;
static uint64_t g_next_id = 1;
static const char *g_alpn[] = {"http/1.1", NULL};

static void say_err(const char *what, int ret) {
    static _Atomic int n; if (atomic_fetch_add(&n, 1) >= 200) return;
    char b[160]; mbedtls_strerror(ret, b, sizeof b);
    LOG("rustendo: ssl %s failed: -0x%04x %s", what, (unsigned)-ret, b);
}
static int ready(void) {   // the TLS client configuration, once
    pthread_mutex_lock(&g_mu);
    if (g_ready < 0) {
        g_ready = 0;
        psa_status_t ps = psa_crypto_init();   // mbedTLS 3.6 needs PSA for TLS 1.3 and some ciphers
        mbedtls_entropy_init(&g_entropy); mbedtls_ctr_drbg_init(&g_drbg); mbedtls_ssl_config_init(&g_conf);
        static const unsigned char pers[] = "d2n-nxssl";
        int r = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy, pers, sizeof pers - 1);
        if (!r) r = mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        if (!r) {
            mbedtls_ssl_conf_rng(&g_conf, mbedtls_ctr_drbg_random, &g_drbg);
            mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_NONE);   // the chain is not checked by mbedTLS: peer_trusted checks the key after the handshake
            mbedtls_ssl_conf_alpn_protocols(&g_conf, g_alpn);
            g_ready = 1;
        }
        if (r) say_err("setup", r);
        LOG("rustendo: ssl service %s (mbedTLS %s, PSA %d)", g_ready ? "ready" : "NOT ready", MBEDTLS_VERSION_STRING, (int)ps);
    }
    int ok = g_ready;
    pthread_mutex_unlock(&g_mu);
    return ok;
}
static cn_t *find(const void *self) {   // caller holds g_mu
    for (int i = 0; i < CN_MAX; i++) if (g_cn[i].self == (uintptr_t)self) return &g_cn[i];
    return NULL;
}
static cn_t *get(const void *self) { pthread_mutex_lock(&g_mu); cn_t *c = self ? find(self) : NULL; pthread_mutex_unlock(&g_mu); return c; }

// mbedTLS I/O over the phone's non-blocking socket
static int bio_send(void *p, const unsigned char *b, size_t n) {
    cn_t *c = p; ssize_t r = send(c->fd, b, n, MSG_NOSIGNAL);
    if (r >= 0) { c->sent += (uint64_t)r; return (int)r; }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_NET_SEND_FAILED;
}
static int bio_recv(void *p, unsigned char *b, size_t n) {
    cn_t *c = p; ssize_t r = recv(c->fd, b, n, 0);
    if (r >= 0) { c->rcvd += (uint64_t)r; return (int)r; }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_NET_RECV_FAILED;
}
static int wait_io(cn_t *c, int ret, int ms) {   // blocking mode: wait for the socket the last call wanted; 0 when the time ran out
    struct pollfd pf = {c->fd, (short)(ret == MBEDTLS_ERR_SSL_WANT_WRITE ? POLLOUT : POLLIN), 0};
    return poll(&pf, 1, ms) > 0;
}
// For the first online runs: an HTTP request's first line and a reply's status line, Content-Type and Content-Length (no other header, no body: they carry tokens)
static void http_note(cn_t *c, const unsigned char *b, size_t n, int out) {
    static _Atomic int said; if (atomic_load(&said) >= 60 || n < 8) return;
    if (out ? !(memcmp(b, "GET ", 4) && memcmp(b, "POST ", 5) && memcmp(b, "PUT ", 4) && memcmp(b, "DELETE ", 7) && memcmp(b, "PATCH ", 6)) : !memcmp(b, "HTTP/", 5)) {
        atomic_fetch_add(&said, 1);
        char line[200], extra[200] = ""; size_t k = 0;
        while (k < n && k < sizeof line - 1 && b[k] != '\r' && b[k] != '\n') { line[k] = b[k] >= 32 && b[k] < 127 ? (char)b[k] : '?'; k++; }
        line[k] = 0;
        if (!out) {
            static const char *const hs[] = {"\r\nContent-Type:", "\r\nContent-Length:", "\r\ncontent-type:", "\r\ncontent-length:"};
            size_t e = 0;
            for (int h = 0; h < 4; h++) {
                const unsigned char *p = memmem(b, n, hs[h], strlen(hs[h])); if (!p) continue;
                p += 2; size_t j = 0; char v[80];
                while (p + j < b + n && j < sizeof v - 1 && p[j] != '\r') { v[j] = p[j] >= 32 && p[j] < 127 ? (char)p[j] : '?'; j++; }
                v[j] = 0; e += (size_t)snprintf(extra + e, sizeof extra - e, "; %s", v); if (e >= sizeof extra) break;
            }
        }
        LOG("rustendo: ssl %llu %s %s%s", (unsigned long long)c->id, out ? "request" : "reply", line, extra);
    }
}
static void trace(cn_t *c, const char *what, long r) {   // the first online runs: each I/O call and what it gave (the game's HTTP / WebSocket client is not known yet)
    static _Atomic int said; if (atomic_fetch_add(&said, 1) < 120) LOG("rustendo: ssl %llu %s -> %ld%s", (unsigned long long)c->id, what, r, r < 0 && c->last == R_WOULDBLOCK ? " (would block)" : r < 0 && c->last == R_TIMEOUT ? " (timeout)" : "");
}
// The NEX calls and answers that go through a connection (nex_trace.h), up to 600 lines a run: they say which call the server refused, and with what
static void nex_say(const char *line) { LOG("rustendo: %s", line); }
static int g_nex_budget = 600;
static void nex_note(cn_t *c, const void *b, size_t n, int out) { if (n && g_nex_budget > 0) nex_feed(&c->nex[out], (const unsigned char *)b, n, out, nex_say, &g_nex_budget); }
static int want(int r) { return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_ASYNC_IN_PROGRESS || r == MBEDTLS_ERR_SSL_CRYPTO_IN_PROGRESS || r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET; }

// ---- Context: a session of the service; its id, nothing else to keep
uint32_t nxs_ctx_create(void *self) { (void)self; ready(); return RES_OK; }
uint32_t nxs_ctx_destroy(void *self) { (void)self; return RES_OK; }

// ---- Connection
uint32_t nxs_cn_create(void *self, void *ctx) {
    (void)ctx;
    if (!self || !ready()) return R_INTERNAL;
    pthread_mutex_lock(&g_mu);
    cn_t *c = find(self);
    if (!c) for (int i = 0; i < CN_MAX && !c; i++) if (!g_cn[i].self) c = &g_cn[i];
    if (c) { memset(c, 0, sizeof *c); c->self = (uintptr_t)self; c->fd = -1; c->guest_fd = -1; c->io_mode = IO_BLOCKING; c->id = g_next_id++; }
    pthread_mutex_unlock(&g_mu);
    if (!c) { LOG("[RED] rustendo: ssl connection table full (%d)", CN_MAX); return R_INTERNAL; }
    return RES_OK;
}
uint32_t nxs_cn_destroy(void *self) {
    pthread_mutex_lock(&g_mu);
    cn_t *c = find(self);
    if (c) {
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 100) LOG("rustendo: ssl connection %llu closed (%s): %llu bytes sent, %llu received", (unsigned long long)c->id, c->host[0] ? c->host : "?", (unsigned long long)c->sent, (unsigned long long)c->rcvd);
        if (c->ssl_up) { if (c->done) mbedtls_ssl_close_notify(&c->ssl); mbedtls_ssl_free(&c->ssl); }
        if (c->fd >= 0) close(c->fd);
        nex_free(&c->nex[0]); nex_free(&c->nex[1]);
        memset(c, 0, sizeof *c);
    }
    pthread_mutex_unlock(&g_mu);
    return RES_OK;
}
uint32_t nxs_cn_set_socket(void *self, int s) {
    cn_t *c = get(self); if (!c) return R_INTERNAL;
    int h = nx_host_fd(s);
    if (h < 0) { LOG("[RED] rustendo: ssl SetSocketDescriptor %d: not a socket of the phone", s); c->last = R_NOSOCKET; return R_NOSOCKET; }
    if (c->fd >= 0) close(c->fd);
    c->fd = dup(h); c->guest_fd = s;   // the service's own copy, as Horizon's ssl takes its own: the game may close its descriptor
    return c->fd >= 0 ? RES_OK : R_INTERNAL;
}
uint32_t nxs_cn_get_socket(void *self, int *out) { cn_t *c = get(self); if (out) *out = c ? c->guest_fd : -1; return c ? RES_OK : R_INTERNAL; }
uint32_t nxs_cn_set_host(void *self, const char *h, unsigned n) {
    cn_t *c = get(self); if (!c) return R_INTERNAL;
    size_t k = 0; while (h && k < n && k < sizeof c->host - 1 && h[k]) { c->host[k] = h[k]; k++; }
    c->host[k] = 0;
    return RES_OK;
}
uint32_t nxs_cn_set_iomode(void *self, int m) { cn_t *c = get(self); if (!c) return R_INTERNAL; c->io_mode = m == IO_NONBLOCKING ? IO_NONBLOCKING : IO_BLOCKING; return RES_OK; }
uint32_t nxs_cn_set_verify(void *self, int v) { cn_t *c = get(self); if (!c) return R_INTERNAL; c->verify = v; return RES_OK; }   // kept for logs: the server is checked by its key (peer_trusted)
uint32_t nxs_cn_ok(void *self) { return get(self) ? RES_OK : R_INTERNAL; }   // the settings this service takes and does not need (session cache, renegotiation, options)
uint32_t nxs_cn_id(void *self, uint64_t *out) { cn_t *c = get(self); if (out) *out = c ? c->id : 0; return c ? RES_OK : R_INTERNAL; }

static int setup_ssl(cn_t *c) {
    if (c->ssl_up) return 0;
    mbedtls_ssl_init(&c->ssl);
    int r = mbedtls_ssl_setup(&c->ssl, &g_conf);
    if (!c->host[0]) nx_redirect_name(c->host, sizeof c->host);
    if (!r && c->host[0]) {
        char *p = strchr(c->host, '%');   // a name of the console's "%" form takes its environment, as nsd does
        if (p && strlen(c->host) + 2 < sizeof c->host) { memmove(p + 3, p + 1, strlen(p + 1) + 1); memcpy(p, "lp1", 3); }
        r = mbedtls_ssl_set_hostname(&c->ssl, c->host);
    }
    if (r) { say_err("setup of a connection", r); mbedtls_ssl_free(&c->ssl); return r; }
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);
    c->ssl_up = 1;
    return 0;
}
// The server's key against the session's pins, else its certificate chain against the session's CA (the head comment); 1 when it passes. A key the session does not
// know reads the session again once: the launcher fetches the pins with each session, so a replaced server certificate needs no new build
static int pin_known(const char *pins, const char *pin) {
    size_t k = strlen(pin);
    for (const char *p = pins; *p;) {
        const char *e = strchr(p, ','); size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == k && !memcmp(p, pin, k)) return 1;
        p += n + (e != NULL);
    }
    return 0;
}
static int peer_trusted(cn_t *c) {
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&c->ssl);
    if (!peer) { LOG("[RED] rustendo: ssl connection to %s: the server sent no certificate: refused", c->host); return 0; }
    char pins[600];
    if (nx_pins(pins, sizeof pins)) {
        unsigned char der[2048], h[32], pin[64]; size_t pl = 0;
        int n = mbedtls_pk_write_pubkey_der(&peer->pk, der, sizeof der);   // written at the end of the buffer
        if (n <= 0) { say_err("reading the server's key", n); return 0; }
        if (mbedtls_sha256(der + sizeof der - (size_t)n, (size_t)n, h, 0) || mbedtls_base64_encode(pin, sizeof pin, &pl, h, sizeof h)) return 0;
        pin[pl] = 0;
        if (pin_known(pins, (const char *)pin)) return 1;
        nx_reload();
        if (nx_pins(pins, sizeof pins) && pin_known(pins, (const char *)pin)) return 1;
        LOG("[RED] rustendo: ssl connection to %s: the server's key (pin %s) is not one Rustendo published: refused (open the launcher again to refresh the session)",
            c->host[0] ? c->host : "(no name)", (const char *)pin);
        return 0;
    }
    size_t cal = 0; const uint8_t *ca = nx_ca(&cal);
    if (!ca) { LOG("[RED] rustendo: ssl connection to %s: the session has no key pins and no CA: refused", c->host[0] ? c->host : "(no name)"); return 0; }
    mbedtls_x509_crt chain; mbedtls_x509_crt_init(&chain);
    uint32_t flags = 0;
    int r = mbedtls_x509_crt_parse_der(&chain, ca, cal);
    if (!r) r = mbedtls_x509_crt_verify((mbedtls_x509_crt *)peer, &chain, NULL, c->host[0] ? c->host : NULL, &flags, NULL, NULL);
    mbedtls_x509_crt_free(&chain);
    if (r) { LOG("[RED] rustendo: ssl connection to %s: the certificate does not chain to the server's CA (flags 0x%x): refused", c->host[0] ? c->host : "(no name)", (unsigned)flags); return 0; }
    return 1;
}
uint32_t nxs_cn_handshake(void *self) {
    cn_t *c = get(self); if (!c) return R_INTERNAL;
    if (c->refused) { c->last = R_INTERNAL; return R_INTERNAL; }
    if (c->fd < 0) { c->last = R_NOSOCKET; return R_NOSOCKET; }
    if (c->done) return RES_OK;
    if (setup_ssl(c)) { c->last = R_INTERNAL; return R_INTERNAL; }
    int r;
    for (int waited = 0;;) {
        r = mbedtls_ssl_handshake(&c->ssl);
        if (!r || !want(r)) break;
        if (c->io_mode == IO_NONBLOCKING) { c->last = R_WOULDBLOCK; return R_WOULDBLOCK; }
        if (!wait_io(c, r, 100) && (waited += 100) >= 30000) { c->last = R_TIMEOUT; LOG("rustendo: ssl handshake with %s timed out", c->host); return R_TIMEOUT; }
    }
    static _Atomic int n;
    if (r) { say_err("handshake", r); c->last = R_INTERNAL; return R_INTERNAL; }
    if (!peer_trusted(c)) { c->refused = 1; c->last = R_INTERNAL; return R_INTERNAL; }
    c->done = 1;
    if (atomic_fetch_add(&n, 1) < 100) { const char *al = mbedtls_ssl_get_alpn_protocol(&c->ssl);
        LOG("rustendo: ssl connection %llu to %s: %s, %s%s%s", (unsigned long long)c->id, c->host[0] ? c->host : "(no name)", mbedtls_ssl_get_version(&c->ssl), mbedtls_ssl_get_ciphersuite(&c->ssl), al ? ", ALPN " : "", al ? al : ""); }
    return RES_OK;
}
// Read / Write: the count, 0 at the end of the stream, or -1 with GetLastError's result (would block in non-blocking mode). Peek leaves what it returns for the next Read
static long fill(cn_t *c, int nonblock) {   // decrypted bytes into rbuf when it is empty: the count, 0 at the end, -1 with c->last
    if (c->rlen) return (long)c->rlen;
    for (int waited = 0;;) {
        int r = mbedtls_ssl_read(&c->ssl, c->rbuf, sizeof c->rbuf);
        if (r > 0) { http_note(c, c->rbuf, (size_t)r, 0); c->rlen = (size_t)r; return r; }
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_NET_CONN_RESET) return 0;
        if (!want(r)) { say_err("read", r); c->last = R_INTERNAL; return -1; }
        if (nonblock) { c->last = R_WOULDBLOCK; return -1; }
        if (!wait_io(c, r, 100) && (waited += 100) >= 60000) { c->last = R_TIMEOUT; return -1; }
    }
}
long nxs_cn_read(void *self, void *b, unsigned n, int peek) {
    cn_t *c = get(self); if (!c) return -1;
    if (!c->done) { uint32_t r = nxs_cn_handshake(self); if (r) { trace(c, peek ? "peek (handshake)" : "read (handshake)", -1); return -1; } }
    long got = fill(c, c->io_mode == IO_NONBLOCKING);
    if (got > 0) {
        size_t k = (size_t)got < n ? (size_t)got : n;
        memcpy(b, c->rbuf, k);
        if (!peek) { nex_note(c, c->rbuf, k, 0); c->rlen -= k; memmove(c->rbuf, c->rbuf + k, c->rlen); }
        got = (long)k;
    }
    trace(c, peek ? "peek" : "read", got);
    return got;
}
long nxs_cn_write(void *self, const void *b, unsigned n) {
    cn_t *c = get(self); if (!c) return -1;
    if (!c->done) { uint32_t r = nxs_cn_handshake(self); if (r) return -1; }
    size_t off = 0;
    if (n) http_note(c, b, n, 1);
    for (int waited = 0; off < n;) {
        int r = mbedtls_ssl_write(&c->ssl, (const unsigned char *)b + off, n - off);
        if (r > 0) { off += (size_t)r; if (c->io_mode == IO_NONBLOCKING) break; continue; }
        if (!want(r)) { say_err("write", r); c->last = R_INTERNAL; return off ? (long)off : -1; }
        if (c->io_mode == IO_NONBLOCKING) { if (off) break; c->last = R_WOULDBLOCK; return -1; }
        if (!wait_io(c, r, 100) && (waited += 100) >= 60000) { c->last = R_TIMEOUT; return off ? (long)off : -1; }
    }
    nex_note(c, b, off, 1);
    trace(c, "write", (long)off);
    return (long)off;
}
int nxs_cn_pending(void *self) { cn_t *c = get(self); int n = c && c->ssl_up ? (int)(c->rlen + mbedtls_ssl_get_bytes_avail(&c->ssl)) : 0; if (c) trace(c, "pending", n); return n; }
// Poll: in / out events as the service's (1 read, 2 write, 4 error), waiting up to the timeout in ms (in slices: a thread in a host hook stays responsive); 0 or a result
uint32_t nxs_cn_poll(void *self, uint32_t *out, const uint32_t *in, unsigned ms) {
    cn_t *c = get(self); if (!c || c->fd < 0) return R_NOSOCKET;
    uint32_t want_ev = in ? *in : 1, got = 0;
    for (unsigned waited = 0;;) {
        if ((want_ev & 1) && c->ssl_up && (c->rlen || mbedtls_ssl_get_bytes_avail(&c->ssl))) got |= 1;
        if (!got) {
            unsigned slice = ms - waited < 100 ? ms - waited : 100;
            struct pollfd pf = {c->fd, (short)(((want_ev & 1) ? POLLIN : 0) | ((want_ev & 2) ? POLLOUT : 0)), 0};
            int r = poll(&pf, 1, (int)slice);
            if (r > 0) {
                if (pf.revents & POLLOUT) got |= 2;
                if (pf.revents & (POLLERR | POLLHUP)) got |= 4;
                if ((pf.revents & POLLIN) && c->done) { long f = fill(c, 1); if (f != 0 || c->last != R_WOULDBLOCK) got |= 1; }   // a whole record, or the end / an error to report
                else if (pf.revents & POLLIN) got |= 1;
            }
            waited += slice;
        }
        if (got || waited >= ms) break;
    }
    if (out) *out = got & (want_ev | 4);
    trace(c, "poll", (long)got);
    return got ? RES_OK : R_TIMEOUT;
}
uint32_t nxs_cn_last_error(void *self, uint32_t *out) { cn_t *c = get(self); if (out) *out = c ? c->last : R_INTERNAL; return RES_OK; }
uint32_t nxs_cn_verify_error(void *self, uint32_t *out) { (void)self; if (out) *out = RES_OK; return RES_OK; }   // nothing is verified (see the top)

#else   // not Linux: Rustendo is an Android feature of D2N
uint32_t nxs_ctx_create(void *self) { (void)self; return RES_FAIL; }
uint32_t nxs_ctx_destroy(void *self) { (void)self; return RES_OK; }
uint32_t nxs_cn_create(void *self, void *ctx) { (void)self; (void)ctx; return RES_FAIL; }
uint32_t nxs_cn_destroy(void *self) { (void)self; return RES_OK; }
uint32_t nxs_cn_set_socket(void *self, int s) { (void)self; (void)s; return RES_FAIL; }
uint32_t nxs_cn_get_socket(void *self, int *out) { (void)self; if (out) *out = -1; return RES_FAIL; }
uint32_t nxs_cn_set_host(void *self, const char *h, unsigned n) { (void)self; (void)h; (void)n; return RES_FAIL; }
uint32_t nxs_cn_set_iomode(void *self, int m) { (void)self; (void)m; return RES_FAIL; }
uint32_t nxs_cn_set_verify(void *self, int v) { (void)self; (void)v; return RES_FAIL; }
uint32_t nxs_cn_ok(void *self) { (void)self; return RES_FAIL; }
uint32_t nxs_cn_id(void *self, uint64_t *out) { (void)self; if (out) *out = 0; return RES_FAIL; }
uint32_t nxs_cn_handshake(void *self) { (void)self; return RES_FAIL; }
long nxs_cn_read(void *self, void *b, unsigned n, int peek) { (void)self; (void)b; (void)n; (void)peek; return -1; }
long nxs_cn_write(void *self, const void *b, unsigned n) { (void)self; (void)b; (void)n; return -1; }
int nxs_cn_pending(void *self) { (void)self; return 0; }
uint32_t nxs_cn_poll(void *self, uint32_t *out, const uint32_t *in, unsigned ms) { (void)self; (void)in; (void)ms; if (out) *out = 0; return RES_FAIL; }
uint32_t nxs_cn_last_error(void *self, uint32_t *out) { (void)self; if (out) *out = RES_FAIL; return RES_OK; }
uint32_t nxs_cn_verify_error(void *self, uint32_t *out) { (void)self; if (out) *out = RES_FAIL; return RES_OK; }
#endif

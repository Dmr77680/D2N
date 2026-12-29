// D2N: online play on Rustendo Network (hle_rustendo.h has the design). Linux / Android only: elsewhere nx_on() is 0 and nothing here is reached.
#include "hle.h"
#include "hle_coop.h"
#include "hle_rustendo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <time.h>

#if defined(__linux__)
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/uio.h>

#define NX_FD_BASE 640
#define NX_FD_MAX 384   // NX_FD_BASE + NX_FD_MAX = 1024: every descriptor fits select's fd_set
#define NX_POLL_MAX 256
#define NX_WAIT_CAP_MS 100   // an endless Poll / Select returns 0 after this, as hle_net.c's sk_idle: the caller loops, and a host hook never parks a thread for good

// ---------------------------------------------------------------- the switch and the session
static int g_on = -1;
int nx_on(void) {
    if (g_on < 0) { const char *e = getenv("DM_RUSTENDO"); g_on = e && *e && strcmp(e, "0") != 0; }
    return g_on;
}

typedef struct {
    char token[2048];
    uint64_t expires, pid, account;
    char username[64], server[128], nat[128], ca[512], country[4];
    char pins[600];   // the game servers' key pins, comma-separated (GET /api/tls-pins): hle_nxssl.c checks them
} nx_session;
static nx_session g_s;
static int g_have;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static int printable(const char *s, int allow_space) {
    if (!*s) return 0;
    for (; *s; s++) if ((unsigned char)*s < (allow_space ? 0x20 : 0x21) || *s == 0x7f || *s == '"' || *s == '\\') return 0;
    return 1;
}
static uint64_t hex64(const char *s) {
    uint64_t v = 0; int n = 0;
    for (; *s && n < 16; s++, n++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0) return 0;
        v = v << 4 | (uint64_t)d;
    }
    return *s ? 0 : v;
}
static void copy_field(char *dst, size_t cap, const char *v) { size_t n = strlen(v); if (n >= cap) { dst[0] = 0; return; } memcpy(dst, v, n + 1); }

// This game's own server lines ("server.<title ID>=", "nat.<title ID>="): the server names other hosts for some games (network-config?game=mk8dx)
static int own_key(const char *k, const char *what) {
    char want[32]; snprintf(want, sizeof want, "%s.%016llX", what, (unsigned long long)DM_GAME_PROGRAM_ID);
    return !strcasecmp(k, want);
}
static void session_read(void) {
    nx_session s; memset(&s, 0, sizeof s);
    char own_server[128] = "", own_nat[128] = "";
    const char *path = getenv("DM_NX_SESSION");
    FILE *f = path && *path ? fopen(path, "r") : NULL;
    if (!f) {
        LOG("[RED] rustendo: no session file (DM_NX_SESSION %s): sign in to Rustendo in the launcher; the game stays offline", path && *path ? "unreadable" : "unset");
    } else {
        static char line[4096];
        while (fgets(line, sizeof line, f)) {
            size_t n = strlen(line);
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0; const char *k = line, *v = eq + 1;
            if (!strcmp(k, "token")) copy_field(s.token, sizeof s.token, v);
            else if (!strcmp(k, "country")) copy_field(s.country, sizeof s.country, v);
            else if (!strcmp(k, "expires")) s.expires = strtoull(v, NULL, 10);
            else if (!strcmp(k, "pid")) s.pid = strtoull(v, NULL, 10);
            else if (!strcmp(k, "account")) s.account = hex64(v);
            else if (!strcmp(k, "username")) copy_field(s.username, sizeof s.username, v);
            else if (!strcmp(k, "server")) copy_field(s.server, sizeof s.server, v);
            else if (!strcmp(k, "nat")) copy_field(s.nat, sizeof s.nat, v);
            else if (!strcmp(k, "ca")) copy_field(s.ca, sizeof s.ca, v);
            else if (!strcmp(k, "pins")) copy_field(s.pins, sizeof s.pins, v);
            else if (own_key(k, "server")) copy_field(own_server, sizeof own_server, v);
            else if (own_key(k, "nat")) copy_field(own_nat, sizeof own_nat, v);
        }
        memset(line, 0, sizeof line);
        fclose(f);
    }
    int own = own_server[0] || own_nat[0];
    if (own_server[0]) copy_field(s.server, sizeof s.server, own_server);
    if (own_nat[0]) copy_field(s.nat, sizeof s.nat, own_nat);
    int ok = printable(s.token, 0) && s.pid && s.server[0];
    pthread_mutex_lock(&g_mu);
    if (ok) { g_s = s; g_have = 1; }
    else if (!g_have) { memset(&g_s, 0, sizeof g_s); }
    pthread_mutex_unlock(&g_mu);
    if (ok) {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        uint64_t now = (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
        long long left = s.expires ? (long long)((int64_t)(s.expires - now) / 60000) : -1;
        int pins = 0; for (const char *c = s.pins; *c; c++) pins += *c == ',';
        LOG("rustendo: session ready (token %u bytes, %lld min left, server %s, nat %s%s, CA %s, %d key pin%s)", (unsigned)strlen(s.token), left, s.server,
            s.nat[0] ? s.nat : "(none)", own ? ", this game's own" : "", s.ca[0] ? "file" : "(none)", s.pins[0] ? pins + 1 : 0, s.pins[0] && !pins ? "" : "s");
        if (s.expires && s.expires <= now) LOG("[RED] rustendo: the session's token has expired: open the launcher again to refresh it");
        if (DM_GAME_PROGRAM_ID >> 56 == 0x01)
            LOG("rustendo: NEX login with the server's id token as it is; network service account id = the account's pid (the session also has an NPLN account id: %s)",
                s.account ? "yes, not used" : "no");
    } else if (f) {
        LOG("[RED] rustendo: the session file is incomplete (token, pid or server missing): sign in to Rustendo again in the launcher");
    }
    memset(&s, 0, sizeof s);
}
static void session_once(void) { session_read(); }
static void ensure(void) { pthread_once(&g_once, session_once); }
int nx_have_session(void) { ensure(); return g_have; }
void nx_reload(void) { ensure(); session_read(); }

// ---------------------------------------------------------------- account
uint64_t nx_account_id(void) {
    ensure();
    pthread_mutex_lock(&g_mu);
    // A Switch 1 title's NEX login presents the account's pid itself: "on Rustendo the game knows players by their NEX pid" (rustendo.network/docs/recomp).
    // (With Nextendo, Mario Kart 8 Deluxe got the NPLN account id here and its login was answered 2306-0803, D2N 2026-12-07.) Mario Kart World keeps the NPLN id,
    // the account's baas_id on Rustendo: its NPLN sign-in names the player u-<baas_id>, and friends are matched by it
    uint64_t a = DM_GAME_PROGRAM_ID >> 56 == 0x01 ? g_s.pid
               : g_s.account ? g_s.account : g_s.pid ? (0x4e58ull << 48 | (g_s.pid & 0xffffffffffffull)) : 0;   // "NX" over the pid (mkwmp's stand-in): one id per pid, never 0
    pthread_mutex_unlock(&g_mu);
    return a;
}
// The Rustendo account's country, two upper-case letters (GET /api/me), "" when it has none: Mario Kart 8 Deluxe shows it as the player's flag
const char *nx_country(void) {
    static char c[4];
    if (!nx_on() || !nx_have_session()) return "";
    pthread_mutex_lock(&g_mu);
    if (g_s.country[0] >= 'A' && g_s.country[0] <= 'Z' && g_s.country[1] >= 'A' && g_s.country[1] <= 'Z' && !g_s.country[2]) { c[0] = g_s.country[0]; c[1] = g_s.country[1]; c[2] = 0; }
    else c[0] = 0;
    pthread_mutex_unlock(&g_mu);
    return c;
}
const char *nx_username(void) { ensure(); return g_s.username; }

static size_t b64url(const uint8_t *in, size_t n, char *out) {
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = k[v >> 18]; out[o++] = k[(v >> 12) & 63];
        if (i + 1 < n) out[o++] = k[(v >> 6) & 63];
        if (i + 2 < n) out[o++] = k[v & 63];
    }
    return o;
}
static size_t b64url_len(size_t n) { return n / 3 * 4 + (n % 3 ? n % 3 + 1 : 0); }
static void pid_hex(const char *what, uint64_t pid, char out[17]) {   // 16 hex digits that stay the same for every token of one pid (a console's sub and device id)
    char key[64]; int n = snprintf(key, sizeof key, "rustendo-%s/%llu", what, (unsigned long long)pid);
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < n; i++) { h ^= (uint8_t)key[i]; h *= 0x100000001b3ull; }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}
static void random_bytes(uint8_t *b, size_t n) {
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC); size_t got = 0;
    if (fd >= 0) { while (got < n) { ssize_t r = read(fd, b + got, n - got); if (r <= 0) break; got += (size_t)r; } close(fd); }
    for (; got < n; got++) b[got] = (uint8_t)(now_ns() >> ((got & 7) * 8));
}
// The id token the game gets where a console's BaaS login would give one. A Switch 1 title (NEX) gets the server's id token as it is: Rustendo's NEX sign-in
// verifies it with the account service's key, and reads no wrapper (crates/rustendo nex_auth.rs). Mario Kart World (NPLN) keeps the shape it goes online with,
// an unsigned JWT of the console's claims that carries the server's id token in "nnex": Rustendo's NPLN sign-in verifies that inner token (crates/npln auth.rs,
// wrapped(), as mkwmp sends it) and signs the player in as u-<its sub>, the account's baas_id
size_t nx_token(char *out, size_t cap) {
    ensure();
    if (DM_GAME_PROGRAM_ID >> 56 == 0x01) {
        size_t total = 0;
        pthread_mutex_lock(&g_mu);
        if (g_have) { size_t n = strlen(g_s.token); if (out && n < cap) { memcpy(out, g_s.token, n + 1); total = n; } }
        pthread_mutex_unlock(&g_mu);
        return total;
    }
    static char claims[4096];
    static const char header[] = "{\"alg\":\"RS256\",\"typ\":\"JWT\"}";
    const size_t hlen = strlen(header);
    size_t total = 0;
    pthread_mutex_lock(&g_mu);
    if (g_have) {
        char sub[17], di[17], jti[37]; uint8_t j[16], sig[64];
        const size_t siglen = sizeof sig;
        pid_hex("sub", g_s.pid, sub); pid_hex("di", g_s.pid, di);
        random_bytes(j, sizeof j); random_bytes(sig, siglen);
        j[6] = (uint8_t)((j[6] & 0x0f) | 0x40); j[8] = (uint8_t)((j[8] & 0x3f) | 0x80);
        snprintf(jti, sizeof jti, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", j[0], j[1], j[2], j[3], j[4], j[5], j[6], j[7],
                 j[8], j[9], j[10], j[11], j[12], j[13], j[14], j[15]);
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        long long iat = (long long)ts.tv_sec;
        // tv is the running game's display version (hle_sdk16.c)
        const char *dm_display_version(void);
        int n = snprintf(claims, sizeof claims,
                         "{\"iss\":\"https://e0d67c509fb203858ebcb2fe3f88c2aa.baas.nintendo.com\",\"aud\":\"ed9e2f05d286f7b8\",\"typ\":\"id_token\",\"sub\":\"%s\","
                         "\"jti\":\"%s\",\"di\":\"%s\",\"bs:did\":\"%s\",\"sn\":\"XAW10000000000\",\"hm\":true,\"tv\":\"%s\",\"iat\":%lld,\"exp\":%lld,\"nnex\":\"%s\"}",
                         sub, jti, di, di, dm_display_version(), iat, iat + 3 * 60 * 60, g_s.token);
        if (n > 0 && (size_t)n < sizeof claims) {
            size_t need = b64url_len(hlen) + 1 + b64url_len((size_t)n) + 1 + b64url_len(siglen);
            if (out && need < cap) {
                total = b64url((const uint8_t *)header, hlen, out);
                out[total++] = '.';
                total += b64url((const uint8_t *)claims, (size_t)n, out + total);
                out[total++] = '.';
                total += b64url(sig, siglen, out + total);
                out[total] = 0;
            }
        }
        memset(claims, 0, sizeof claims);
    }
    pthread_mutex_unlock(&g_mu);
    return total;
}

size_t nx_pins(char *out, size_t cap) {
    ensure();
    size_t n = 0;
    pthread_mutex_lock(&g_mu);
    if (g_have && cap) { n = strlen(g_s.pins); if (n >= cap) n = 0; memcpy(out, g_s.pins, n); out[n] = 0; }
    else if (cap) out[0] = 0;
    pthread_mutex_unlock(&g_mu);
    return n;
}

// ---------------------------------------------------------------- names
static uint64_t ms_now(void) { return now_ns() / 1000000u; }
static int ipv4_literal(const char *s, uint8_t ip[4]) {
    uint8_t v[4];
    for (int i = 0; i < 4; i++) {
        unsigned part = 0; int digits = 0;
        for (; *s >= '0' && *s <= '9' && digits < 4; s++, digits++) part = part * 10 + (unsigned)(*s - '0');
        if (digits < 1 || digits > 3 || part > 255) return 0;
        if (*s++ != (i < 3 ? '.' : 0)) return 0;
        v[i] = (uint8_t)part;
    }
    memcpy(ip, v, 4); return 1;
}
static int has_suffix(const char *s, size_t n, const char *suf) { size_t k = strlen(suf); return n >= k && !memcmp(s + n - k, suf, k); }
enum { H_OTHER, H_SERVER, H_NAT, H_LITERAL };
static int classify(const char *name, uint8_t ip[4]) {
    char low[256]; size_t n = name ? strlen(name) : 0;
    if (!n || n >= sizeof low) return H_OTHER;
    for (size_t i = 0; i < n; i++) low[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    if (low[n - 1] == '.') n--;
    low[n] = 0;
    if (ipv4_literal(low, ip)) return H_LITERAL;
    static const char *const doms[] = {"nintendo.net", "nintendo.com", "nintendo.co.jp", "nintendowifi.net"};   // as Eden-Rustendo (rustendo.cpp NintendoDomains)
    for (size_t d = 0; d < sizeof doms / sizeof *doms; d++) {
        size_t k = strlen(doms[d]);
        if (!has_suffix(low, n, doms[d]) || (n > k && low[n - k - 1] != '.')) continue;   // the domain itself or a name under it
        if (!strncmp(low, "nncs2-", 6) && has_suffix(low, n, ".n.n.srv.nintendo.net")) return H_NAT;
        return H_SERVER;
    }
    return H_OTHER;
}
static int host_dns(const char *host, uint8_t ip[4]) {
    if (!host || !*host) return 0;
    if (ipv4_literal(host, ip)) return 1;
    struct addrinfo hints, *res = NULL; memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) || !res) return 0;
    memcpy(ip, &((struct sockaddr_in *)res->ai_addr)->sin_addr, 4);
    freeaddrinfo(res);
    return 1;
}
typedef struct { char host[128]; uint8_t ip[4]; int have, tried; uint64_t good_ms, tried_ms; } host_cache;
static int cached(host_cache *c, const char *host, uint8_t ip[4]) {   // 10 minutes; a failed lookup is not repeated for 30 s (5 s while there is no address); the last good one outlives a failure
    if (!host[0]) return 0;
    if (strcmp(c->host, host)) { memset(c, 0, sizeof *c); copy_field(c->host, sizeof c->host, host); }
    uint64_t now = ms_now();
    int due = !c->have || now - c->good_ms >= 10 * 60 * 1000;
    int wait = c->tried && now - c->tried_ms < (uint64_t)(c->have ? 30000 : 5000);
    if (due && !wait) {
        uint8_t fresh[4];
        if (host_dns(host, fresh)) { memcpy(c->ip, fresh, 4); c->have = 1; c->good_ms = now; c->tried = 0; }
        else { c->tried = 1; c->tried_ms = now; }
    }
    if (c->have) memcpy(ip, c->ip, 4);
    return c->have;
}
static host_cache g_server_c, g_nat_c;
static pthread_mutex_t g_dns_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_last_redirect[256];   // the last name the rules sent to the Rustendo server: the TLS server name of a connection that sets none (hle_nxssl.c)
void nx_redirect_name(char *out, size_t n) { pthread_mutex_lock(&g_dns_mu); copy_field(out, n, g_last_redirect); pthread_mutex_unlock(&g_dns_mu); }
static int resolve(const char *name, uint8_t ip[4]) {   // 1 and ip (network order) when the name has an address under the rules
    ensure();
    int kind = classify(name, ip), ok;
    if (kind == H_LITERAL) return 1;
    if (kind == H_SERVER) { pthread_mutex_lock(&g_dns_mu); copy_field(g_last_redirect, sizeof g_last_redirect, name); pthread_mutex_unlock(&g_dns_mu); }   // (nx_redirect_name)
    if (kind == H_OTHER) ok = host_dns(name, ip);
    else {
        char host[128];
        pthread_mutex_lock(&g_mu); copy_field(host, sizeof host, kind == H_NAT && g_s.nat[0] ? g_s.nat : g_s.server); pthread_mutex_unlock(&g_mu);
        pthread_mutex_lock(&g_dns_mu); ok = cached(kind == H_NAT ? &g_nat_c : &g_server_c, host, ip); pthread_mutex_unlock(&g_dns_mu);
    }
    static _Atomic int said;
    if (!ok) LOG("[RED] rustendo: no address for %s", name ? name : "(null)");
    else if (atomic_fetch_add(&said, 1) < 300)
        LOG("rustendo: %s -> %u.%u.%u.%u (%s)", name, ip[0], ip[1], ip[2], ip[3], kind == H_NAT ? "NAT check" : kind == H_SERVER ? "Rustendo server" : "DNS");
    return ok;
}

int nx_local_ip(uint8_t ip[4]) {
    static uint8_t cache[4]; static uint64_t when;
    uint64_t now = ms_now();
    if (when && now - when < 30000) { memcpy(ip, cache, 4); return 1; }
    uint8_t to[4] = {192, 0, 2, 1};   // a documentation address when the server is not known yet: the route is all that is asked, nothing is sent
    ensure();
    { char host[128]; pthread_mutex_lock(&g_mu); copy_field(host, sizeof host, g_s.server); pthread_mutex_unlock(&g_mu);
      pthread_mutex_lock(&g_dns_mu); uint8_t s[4]; if (cached(&g_server_c, host, s)) memcpy(to, s, 4); pthread_mutex_unlock(&g_dns_mu); }
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP), ok = 0;
    struct sockaddr_in route, me; socklen_t ml = sizeof me;
    memset(&route, 0, sizeof route); route.sin_family = AF_INET; route.sin_port = htons(443); memcpy(&route.sin_addr, to, 4);
    if (fd >= 0 && !connect(fd, (struct sockaddr *)&route, sizeof route) && !getsockname(fd, (struct sockaddr *)&me, &ml)) {
        memcpy(cache, &me.sin_addr, 4); when = now; ok = 1;
    }
    if (fd >= 0) close(fd);
    if (ok) memcpy(ip, cache, 4);
    return ok;
}

// ---------------------------------------------------------------- the server's CA (PEM or DER file named by the session)
static int b64v(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
}
static size_t pem_der(const unsigned char *in, size_t len, unsigned char *der, size_t cap) {   // the first certificate (lobby_ca_decode of mkwmp)
    if (len >= 2 && in[0] == 0x30 && (in[1] & 0x80)) { if (len > cap) return 0; memcpy(der, in, len); return len; }
    static const char begin[] = "-----BEGIN CERTIFICATE-----", end[] = "-----END CERTIFICATE-----";
    const unsigned char *p = NULL;
    for (size_t i = 0; i + sizeof begin - 1 <= len; i++) if (!memcmp(in + i, begin, sizeof begin - 1)) { p = in + i + sizeof begin - 1; break; }
    if (!p) return 0;
    size_t out = 0; unsigned acc = 0; int bits = 0;
    for (; p < in + len; p++) {
        if ((size_t)(in + len - p) >= sizeof end - 1 && !memcmp(p, end, sizeof end - 1)) return out >= 2 && der[0] == 0x30 ? out : 0;
        if (*p == '=') continue;
        int v = b64v(*p); if (v < 0) continue;
        acc = (acc << 6) | (unsigned)v; bits += 6;
        if (bits >= 8) { bits -= 8; if (out >= cap) return 0; der[out++] = (unsigned char)(acc >> bits); }
    }
    return 0;
}
const uint8_t *nx_ca(size_t *len) {
    static unsigned char der[16384]; static size_t der_len; static int loaded;
    ensure();
    pthread_mutex_lock(&g_mu);
    if (!loaded && g_have) {
        loaded = 1;
        FILE *f = g_s.ca[0] ? fopen(g_s.ca, "rb") : NULL;
        if (f) {
            static unsigned char text[32768];
            size_t got = fread(text, 1, sizeof text, f); fclose(f);
            der_len = pem_der(text, got, der, sizeof der);
        }
        if (der_len) LOG("rustendo: CA loaded (%u bytes)", (unsigned)der_len); else LOG("[RED] rustendo: no usable CA file: the game's TLS will refuse the server");
    }
    pthread_mutex_unlock(&g_mu);
    if (len) *len = der_len;
    return der_len ? der : NULL;
}

// ---------------------------------------------------------------- descriptors
enum { K_FREE, K_SOCK, K_EFD };
typedef struct { int level, opt; unsigned len; uint8_t v[16]; } nx_opt;
typedef struct { uint8_t ip[4]; uint16_t port; uint32_t out, in; } nx_peer;   // a UDP socket's traffic by address, for its close line
typedef struct { int kind, host, type, guest_nonblock, efd_nonblock, fl; nx_opt opts[12]; uint64_t sent, rcvd; uint8_t peer[4]; uint16_t peer_port; int eof_said;
                 nx_peer pe[10]; int npe; uint32_t pe_more; } nx_fd;
static nx_fd g_fd[NX_FD_MAX];
static pthread_mutex_t g_fd_mu = PTHREAD_MUTEX_INITIALIZER;

static void set_err(int e) {   // the socket library's error code and the C library's errno, both the Linux numbers the console uses
    dm_sk_seterr(e);
    static int *(*loc)(void);
    if (!loc) loc = (int *(*)(void))guest_sym("__errno_location");
    if (loc) *loc() = e;
}
static int fail(int e) {
    set_err(e);
    static _Atomic int said;   // the errors that are not "no data yet" / "in progress", for the first online runs
    if (e != EAGAIN && e != EINPROGRESS && atomic_fetch_add(&said, 1) < 200) LOG("rustendo: socket call failed, errno %d (%s)", e, strerror(e));
    return -1;
}
static int slot_of(int fd) { int i = fd - NX_FD_BASE; return i >= 0 && i < NX_FD_MAX && g_fd[i].kind != K_FREE ? i : -1; }
static void udp_note(int i, const void *ip4, uint16_t port_be, int out) {   // one datagram of a UDP socket, by its other end
    if (i < 0 || g_fd[i].type != SOCK_DGRAM) return;
    uint16_t port = ntohs(port_be); nx_fd *f = &g_fd[i]; int k = 0;
    while (k < f->npe && (memcmp(f->pe[k].ip, ip4, 4) || f->pe[k].port != port)) k++;
    if (k == f->npe) { if (f->npe == 10) { f->pe_more++; return; } memcpy(f->pe[k].ip, ip4, 4); f->pe[k].port = port; f->npe++; }
    if (out) f->pe[k].out++; else f->pe[k].in++;
}
// The UDP ports the game closed, kept a few seconds (as DEN's "port keeper", bsd.cpp DEN_PORTKEEPER): Pia runs its NAT check on a socket, closes it and binds the same
// port again for the game; a new socket on the phone can get another mapping from the router than the one the NAT check measured and told the server about
enum { PARK_MAX = 8, PARK_MS = 5000 };
static struct { int host; uint16_t port; uint64_t at; } g_park[PARK_MAX];
static int g_npark;
static void park_purge(uint64_t now) {   // under g_fd_mu
    for (int k = 0; k < g_npark;) if (now - g_park[k].at > PARK_MS) { close(g_park[k].host); g_park[k] = g_park[--g_npark]; } else k++;
}
int nx_is_fd(int fd) { return slot_of(fd) >= 0; }
int nx_host_fd(int fd) { pthread_mutex_lock(&g_fd_mu); int i = slot_of(fd), h = i >= 0 && g_fd[i].kind == K_SOCK ? g_fd[i].host : -1; pthread_mutex_unlock(&g_fd_mu); return h; }   // the phone's socket under a guest descriptor, -1 (hle_nxssl.c)
static int fd_new(int kind, int host, int type) {
    pthread_mutex_lock(&g_fd_mu);
    int i = 0;
    while (i < NX_FD_MAX && g_fd[i].kind != K_FREE) i++;
    if (i < NX_FD_MAX) { memset(&g_fd[i], 0, sizeof g_fd[i]); g_fd[i].kind = kind; g_fd[i].host = host; g_fd[i].type = type; }
    pthread_mutex_unlock(&g_fd_mu);
    if (i == NX_FD_MAX) { LOG("[RED] rustendo: more than %d sockets open", NX_FD_MAX); return -1; }
    return NX_FD_BASE + i;
}
static int host_of(int fd, int kind) { int i = slot_of(fd); return i >= 0 && (!kind || g_fd[i].kind == kind) ? g_fd[i].host : -1; }

// sockaddr: the console's is {u8 len, u8 family, u16 port, u32 address, 8 zero bytes}
static int sa_in(const void *g, unsigned n, struct sockaddr_in *out) {   // 1 ok, 0 bad, -1 not IPv4
    const uint8_t *p = g;
    if (!p || n < 8) return 0;
    int fam = p[1] ? p[1] : p[0];
    if (fam != 2) return -1;
    memset(out, 0, sizeof *out); out->sin_family = AF_INET;
    memcpy(&out->sin_port, p + 2, 2); memcpy(&out->sin_addr, p + 4, 4);
    return 1;
}
static void sa_out(const struct sockaddr_in *h, void *g, unsigned *n) {
    if (!g || !n) return;
    uint8_t t[16]; memset(t, 0, sizeof t);
    t[0] = 16; t[1] = 2; memcpy(t + 2, &h->sin_port, 2); memcpy(t + 4, &h->sin_addr, 4);
    memcpy(g, t, *n < 16 ? *n : 16); *n = 16;
}
static int host_flags(int f) {
    int h = MSG_NOSIGNAL;
    if (f & 0x1) h |= MSG_OOB;
    if (f & 0x2) h |= MSG_PEEK;
    if (f & 0x4) h |= MSG_DONTROUTE;
    if (f & 0x40) h |= MSG_WAITALL;
    if (f & 0x80) h |= MSG_DONTWAIT;
    return h;
}
static int io_err(int s, int e) {   // a datagram socket's ICMP errors are not the console's: Pia reads them as "no data yet" (mkwmp)
    int i = slot_of(s);
    if (i >= 0 && g_fd[i].type == SOCK_DGRAM && (e == ECONNREFUSED || e == ECONNRESET)) e = EAGAIN;
    return fail(e);
}

int nx_socket(int family, int type, int protocol) {
    int base = type & 0xffff;
    if (family != 2) return fail(EAFNOSUPPORT);
    if (base == 3) {   // raw sockets (Pia's ICMP ping): the phone gives an app none; the game runs without its pings (mkwmp)
        static int once; if (!once++) LOG("rustendo: raw socket (protocol %d) refused, EPROTONOSUPPORT", protocol);
        return fail(EPROTONOSUPPORT);
    }
    if (base != SOCK_STREAM && base != SOCK_DGRAM) return fail(EPROTONOSUPPORT);
    int h = socket(AF_INET, base | SOCK_NONBLOCK | SOCK_CLOEXEC, protocol);
    if (h < 0) return fail(errno);
    int fd = fd_new(K_SOCK, h, base);
    if (fd < 0) { close(h); return fail(EMFILE); }
    g_fd[fd - NX_FD_BASE].guest_nonblock = (type & 0x20000000) != 0;
    static _Atomic int said; if (atomic_fetch_add(&said, 1) < 100) LOG("rustendo: socket %d (%s, protocol %d)", fd, base == SOCK_DGRAM ? "UDP" : "TCP", protocol);
    return fd;
}
int nx_bind(int s, const void *sa, unsigned n) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a;
    if (h < 0) return fail(EBADF);
    int r = sa_in(sa, n, &a);
    if (r <= 0) return fail(r < 0 ? EAFNOSUPPORT : EINVAL);
    static _Atomic int said;
    if (atomic_fetch_add(&said, 1) < 100) { const uint8_t *ip = (const uint8_t *)&a.sin_addr; LOG("rustendo: bind %s %u.%u.%u.%u:%u", g_fd[s - NX_FD_BASE].type == SOCK_DGRAM ? "UDP" : "TCP", ip[0], ip[1], ip[2], ip[3], ntohs(a.sin_port)); }
    if (a.sin_port && g_fd[s - NX_FD_BASE].type == SOCK_DGRAM) {   // the port of a socket the game just closed: that socket again, with the router's mapping it had
        pthread_mutex_lock(&g_fd_mu);
        park_purge(ms_now());
        int got = -1;
        for (int k = 0; k < g_npark; k++) if (g_park[k].port == ntohs(a.sin_port)) { got = g_park[k].host; g_park[k] = g_park[--g_npark]; break; }
        if (got >= 0) { g_fd[s - NX_FD_BASE].host = got; }
        pthread_mutex_unlock(&g_fd_mu);
        if (got >= 0) {
            close(h);
            char junk[64]; while (recv(got, junk, sizeof junk, MSG_DONTWAIT) >= 0) {}   // what came while it was parked was for the socket the game closed
            static _Atomic int said2; if (atomic_fetch_add(&said2, 1) < 50) LOG("rustendo: UDP port %u bound again: the socket closed with it is given back (its NAT mapping kept, as DEN)", ntohs(a.sin_port));
            return 0;
        }
    }
    if (bind(h, (struct sockaddr *)&a, sizeof a) == 0) return 0;
    int e = errno;
    if (e == EADDRINUSE && a.sin_port && g_fd[s - NX_FD_BASE].type == SOCK_DGRAM) {   // a port another app holds: any port, as Pia then reports the one it got
        unsigned want = ntohs(a.sin_port); a.sin_port = 0;
        if (bind(h, (struct sockaddr *)&a, sizeof a) == 0) { LOG("rustendo: UDP port %u in use, bound to another", want); return 0; }
    }
    return fail(e);
}
int nx_connect(int s, const void *sa, unsigned n) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a;
    if (h < 0) return fail(EBADF);
    int r = sa_in(sa, n, &a);
    if (r <= 0) return fail(r < 0 ? EAFNOSUPPORT : EINVAL);
    static _Atomic int said;
    if (atomic_fetch_add(&said, 1) < 300) {
        const uint8_t *ip = (const uint8_t *)&a.sin_addr;
        LOG("rustendo: connect %s -> %u.%u.%u.%u:%u", g_fd[s - NX_FD_BASE].type == SOCK_DGRAM ? "UDP" : "TCP", ip[0], ip[1], ip[2], ip[3], ntohs(a.sin_port));
    }
    memcpy(g_fd[s - NX_FD_BASE].peer, &a.sin_addr, 4); g_fd[s - NX_FD_BASE].peer_port = ntohs(a.sin_port);
    if (connect(h, (struct sockaddr *)&a, sizeof a) == 0) return 0;
    int e = errno;
    if (e == EISCONN) return 0;
    if (e == EAGAIN) e = EINPROGRESS;
    return fail(e);
}
int nx_listen(int s, int backlog) { int h = host_of(s, K_SOCK); if (h < 0) return fail(EBADF); return listen(h, backlog) ? fail(errno) : 0; }
int nx_accept(int s, void *sa, unsigned *n) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a; socklen_t al = sizeof a;
    if (h < 0) return fail(EBADF);
    int c = accept4(h, (struct sockaddr *)&a, &al, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (c < 0) return fail(errno);
    int fd = fd_new(K_SOCK, c, SOCK_STREAM);
    if (fd < 0) { close(c); return fail(EMFILE); }
    sa_out(&a, sa, n);
    return fd;
}
int nx_close(int s) {
    int i = slot_of(s);
    if (i < 0) return fail(EBADF);
    if (g_fd[i].kind == K_SOCK) {
        static _Atomic int said;
        if (atomic_fetch_add(&said, 1) < 200) {
            const uint8_t *ip = g_fd[i].peer; int err = 0; socklen_t el = sizeof err;
            getsockopt(g_fd[i].host, SOL_SOCKET, SO_ERROR, &err, &el);
            LOG("rustendo: close socket %d (%s%s%u.%u.%u.%u:%u): %llu bytes sent, %llu received%s%s", s, g_fd[i].type == SOCK_DGRAM ? "UDP" : "TCP", g_fd[i].peer_port ? " to " : "",
                ip[0], ip[1], ip[2], ip[3], g_fd[i].peer_port, (unsigned long long)g_fd[i].sent, (unsigned long long)g_fd[i].rcvd, err ? ", pending error " : "", err ? strerror(err) : "");
        }
    }
    uint16_t lport = 0;
    if (g_fd[i].kind == K_SOCK && g_fd[i].type == SOCK_DGRAM) {
        struct sockaddr_in me; socklen_t ml = sizeof me;
        if (!getsockname(g_fd[i].host, (struct sockaddr *)&me, &ml) && me.sin_family == AF_INET) lport = ntohs(me.sin_port);
        static _Atomic int said3;
        if (g_fd[i].npe && atomic_fetch_add(&said3, 1) < 60) {   // by other end: the Rustendo server, its NAT check server, else a player or a relay (its address only as private / public)
            uint8_t srv[4] = {0}, nat[4] = {0}; int hs, hn;
            pthread_mutex_lock(&g_dns_mu); hs = g_server_c.have; if (hs) memcpy(srv, g_server_c.ip, 4); hn = g_nat_c.have; if (hn) memcpy(nat, g_nat_c.ip, 4); pthread_mutex_unlock(&g_dns_mu);
            char line[900]; size_t o = (size_t)snprintf(line, sizeof line, "rustendo: UDP port %u traffic:", lport);
            for (int k = 0; k < g_fd[i].npe && o < sizeof line - 80; k++) {
                const nx_peer *pe = &g_fd[i].pe[k]; const uint8_t *ip = pe->ip;
                int priv = ip[0] == 10 || ip[0] == 127 || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) || (ip[0] == 100 && ip[1] >= 64 && ip[1] <= 127);
                const char *who = hs && !memcmp(ip, srv, 4) ? "Rustendo server" : hn && !memcmp(ip, nat, 4) ? "NAT check server" : priv ? "a private address" : "a public address";
                o += (size_t)snprintf(line + o, sizeof line - o, " [%s:%u out %u in %u]", who, pe->port, pe->out, pe->in);
            }
            if (g_fd[i].pe_more && o < sizeof line - 40) snprintf(line + o, sizeof line - o, " and %u datagrams with others", g_fd[i].pe_more);
            LOG("%s", line);
        }
    }
    pthread_mutex_lock(&g_fd_mu);
    int h = g_fd[i].host; g_fd[i].kind = K_FREE; g_fd[i].host = -1;
    int parked = 0;
    if (lport) {
        uint64_t now = ms_now(); park_purge(now);
        for (int k = 0; k < g_npark; k++) if (g_park[k].port == lport) { close(g_park[k].host); g_park[k] = g_park[--g_npark]; break; }
        if (g_npark < PARK_MAX) { g_park[g_npark].host = h; g_park[g_npark].port = lport; g_park[g_npark].at = now; g_npark++; parked = 1; }
    }
    pthread_mutex_unlock(&g_fd_mu);
    if (!parked) close(h);
    return 0;
}
int nx_shutdown(int s, int how) { int h = host_of(s, K_SOCK); if (h < 0) return fail(EBADF); { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 100) LOG("rustendo: shutdown socket %d (how %d)", s, how); } return shutdown(h, how) && errno != ENOTCONN ? fail(errno) : 0; }
static int name_of(int s, void *sa, unsigned *n, int peer) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a; socklen_t al = sizeof a;
    if (h < 0) return fail(EBADF);
    if (!sa || !n) return fail(EINVAL);
    memset(&a, 0, sizeof a);
    if (peer ? getpeername(h, (struct sockaddr *)&a, &al) : getsockname(h, (struct sockaddr *)&a, &al)) return fail(errno);
    if (!peer && a.sin_addr.s_addr == htonl(INADDR_ANY)) { /* the console reports 0.0.0.0 for a socket bound to any address, as here */ }
    sa_out(&a, sa, n);
    return 0;
}
int nx_getpeername(int s, void *sa, unsigned *n) { return name_of(s, sa, n, 1); }
int nx_getsockname(int s, void *sa, unsigned *n) { return name_of(s, sa, n, 0); }

static int map_opt(int level, int opt, int *hl, int *ho) {   // the console's (FreeBSD's) level and option -> the phone's; 0: no such option here
    if (level == 0xffff) {
        *hl = SOL_SOCKET;
        switch (opt) {
        case 0x2: *ho = SO_ACCEPTCONN; return 1;     case 0x4: *ho = SO_REUSEADDR; return 1;  case 0x8: *ho = SO_KEEPALIVE; return 1;
        case 0x10: *ho = SO_DONTROUTE; return 1;     case 0x20: *ho = SO_BROADCAST; return 1; case 0x80: *ho = SO_LINGER; return 1;
        case 0x100: *ho = SO_OOBINLINE; return 1;    case 0x200: *ho = SO_REUSEPORT; return 1;
        case 0x1001: *ho = SO_SNDBUF; return 1;      case 0x1002: *ho = SO_RCVBUF; return 1;  case 0x1003: *ho = SO_SNDLOWAT; return 1;
        case 0x1004: *ho = SO_RCVLOWAT; return 1;    case 0x1007: *ho = SO_ERROR; return 1;   case 0x1008: *ho = SO_TYPE; return 1;
        default: return 0;   // SO_NOSIGPIPE (sends never raise SIGPIPE here), SO_SNDTIMEO / SO_RCVTIMEO (host sockets never block), the console's private ones
        }
    }
    if (level == 6) {
        *hl = IPPROTO_TCP;
        switch (opt) {
        case 1: *ho = TCP_NODELAY; return 1; case 2: *ho = TCP_MAXSEG; return 1;
        case 0x100: *ho = TCP_KEEPIDLE; return 1; case 0x200: *ho = TCP_KEEPINTVL; return 1; case 0x400: *ho = TCP_KEEPCNT; return 1;
        default: return 0;
        }
    }
    if (level == 0) {
        *hl = IPPROTO_IP;
        switch (opt) {
        case 3: *ho = IP_TOS; return 1; case 4: *ho = IP_TTL; return 1; case 9: *ho = IP_MULTICAST_IF; return 1; case 10: *ho = IP_MULTICAST_TTL; return 1;
        case 11: *ho = IP_MULTICAST_LOOP; return 1; case 12: *ho = IP_ADD_MEMBERSHIP; return 1; case 13: *ho = IP_DROP_MEMBERSHIP; return 1;
        default: return 0;
        }
    }
    return 0;
}
static nx_opt *opt_slot(int i, int level, int opt, int make) {
    for (int k = 0; k < 12; k++) if (g_fd[i].opts[k].len && g_fd[i].opts[k].level == level && g_fd[i].opts[k].opt == opt) return &g_fd[i].opts[k];
    if (make) for (int k = 0; k < 12; k++) if (!g_fd[i].opts[k].len) { g_fd[i].opts[k].level = level; g_fd[i].opts[k].opt = opt; return &g_fd[i].opts[k]; }
    return NULL;
}
int nx_setsockopt(int s, int level, int opt, const void *v, unsigned n) {
    int i = slot_of(s), hl, ho;
    if (i < 0 || g_fd[i].kind != K_SOCK) return fail(EBADF);
    if (!v && n) return fail(EINVAL);
    if (map_opt(level, opt, &hl, &ho)) {
        if (setsockopt(g_fd[i].host, hl, ho, v, n) == 0) return 0;
        int e = errno;
        if (e != ENOPROTOOPT && e != EPERM) return fail(e);   // an option the phone refuses (TOS, buffer sizes over its limit): kept below, as accepted
    }
    nx_opt *o = opt_slot(i, level, opt, 1);   // accepted and kept, so the game reads back what it set (as DEN's bsd service does)
    if (o) { unsigned c = n < sizeof o->v ? n : sizeof o->v; memset(o->v, 0, sizeof o->v); if (v) memcpy(o->v, v, c); o->len = c ? c : 4; }
    return 0;
}
int nx_getsockopt(int s, int level, int opt, void *v, unsigned *n) {
    int i = slot_of(s), hl, ho;
    if (i < 0 || g_fd[i].kind != K_SOCK) return fail(EBADF);
    if (!v || !n) return fail(EINVAL);
    nx_opt *o = opt_slot(i, level, opt, 0);
    if (o) { unsigned c = *n < o->len ? *n : o->len; memcpy(v, o->v, c); *n = c; return 0; }
    if (map_opt(level, opt, &hl, &ho)) {
        socklen_t l = *n;
        if (getsockopt(g_fd[i].host, hl, ho, v, &l)) return fail(errno);
        *n = l;
        return 0;
    }
    if (*n >= 4) { memset(v, 0, 4); *n = 4; }
    return 0;
}
int nx_fcntl(int s, int cmd, long arg) {
    int i = slot_of(s);
    if (i < 0) return fail(EBADF);
    if (cmd == 3) return g_fd[i].fl | (g_fd[i].guest_nonblock ? 0x800 : 0);   // F_GETFL: what the game set, O_NONBLOCK as the console's 0x800
    if (cmd == 4) {                                                            // F_SETFL: the console's O_NONBLOCK is 0x800 (FreeBSD's 4 is taken too)
        g_fd[i].guest_nonblock = (arg & 0x800) || (arg & 4);
        g_fd[i].fl = (int)(arg & ~0x804L);
        if (g_fd[i].kind == K_EFD) g_fd[i].efd_nonblock = g_fd[i].guest_nonblock;
        return 0;
    }
    if (cmd == 1 || cmd == 2) return 0;   // F_GETFD / F_SETFD: no exec here
    return fail(EINVAL);
}

long nx_recv(int s, void *b, unsigned long n, int flags) { return nx_recvfrom(s, b, n, flags, NULL, NULL); }
long nx_recvfrom(int s, void *b, unsigned long n, int flags, void *sa, unsigned *salen) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a; socklen_t al = sizeof a;
    if (h < 0) return fail(EBADF);
    int dg = g_fd[s - NX_FD_BASE].type == SOCK_DGRAM;
    memset(&a, 0, sizeof a);
    ssize_t r = recvfrom(h, b, n, host_flags(flags), sa || dg ? (struct sockaddr *)&a : NULL, sa || dg ? &al : NULL);
    if (r < 0) return io_err(s, errno);
    if (dg && a.sin_family == AF_INET) udp_note(s - NX_FD_BASE, &a.sin_addr, a.sin_port, 0);
    { int i = s - NX_FD_BASE; g_fd[i].rcvd += (uint64_t)r;
      if (!r && n && g_fd[i].type == SOCK_STREAM && !g_fd[i].eof_said) { g_fd[i].eof_said = 1; LOG("rustendo: socket %d: the server closed the connection (%u.%u.%u.%u:%u)", s, g_fd[i].peer[0], g_fd[i].peer[1], g_fd[i].peer[2], g_fd[i].peer[3], g_fd[i].peer_port); } }
    if (sa && salen) { if (al >= sizeof(struct sockaddr_in) - 8 && a.sin_family == AF_INET) sa_out(&a, sa, salen); else *salen = 0; }
    return (long)r;
}
long nx_send(int s, const void *b, unsigned long n, int flags) { return nx_sendto(s, b, n, flags, NULL, 0); }
long nx_sendto(int s, const void *b, unsigned long n, int flags, const void *sa, unsigned salen) {
    int h = host_of(s, K_SOCK); struct sockaddr_in a;
    if (h < 0) return fail(EBADF);
    int have = 0;
    if (sa && salen) { int r = sa_in(sa, salen, &a); if (r < 0) return fail(EAFNOSUPPORT); have = r > 0; }
    ssize_t r = sendto(h, b, n, host_flags(flags), have ? (struct sockaddr *)&a : NULL, have ? sizeof a : 0);
    if (r < 0) return io_err(s, errno);
    g_fd[s - NX_FD_BASE].sent += (uint64_t)r;
    if (have) udp_note(s - NX_FD_BASE, &a.sin_addr, a.sin_port, 1); else { uint16_t pb = htons(g_fd[s - NX_FD_BASE].peer_port); udp_note(s - NX_FD_BASE, g_fd[s - NX_FD_BASE].peer, pb, 1); }
    return (long)r;
}
// msghdr: {void *name; u32 namelen, pad; iovec *iov; u32 iovlen, pad; void *control; u32 controllen; s32 flags}, iovec {void *base; u64 len} (mkwmp's GMsgHdr)
typedef struct { void *base; uint64_t len; } g_iov;
typedef struct { void *name; uint32_t namelen, pad0; g_iov *iov; uint32_t iovlen, pad1; void *control; uint32_t controllen; int32_t flags; } g_msghdr;
static long msg_io(int s, g_msghdr *m, int flags, int reading) {
    int h = host_of(s, K_SOCK);
    if (h < 0) return fail(EBADF);
    if (!m || (m->iovlen && !m->iov) || m->iovlen > 64) return fail(EINVAL);
    struct iovec v[64]; struct sockaddr_in a; struct msghdr hm; memset(&hm, 0, sizeof hm); memset(&a, 0, sizeof a);
    for (uint32_t i = 0; i < m->iovlen; i++) { v[i].iov_base = m->iov[i].base; v[i].iov_len = (size_t)m->iov[i].len; }
    hm.msg_iov = v; hm.msg_iovlen = m->iovlen;
    if (m->name && m->namelen) {
        if (reading) { hm.msg_name = &a; hm.msg_namelen = sizeof a; }
        else { int r = sa_in(m->name, m->namelen, &a); if (r < 0) return fail(EAFNOSUPPORT); if (r) { hm.msg_name = &a; hm.msg_namelen = sizeof a; } }
    }
    ssize_t r = reading ? recvmsg(h, &hm, host_flags(flags)) : sendmsg(h, &hm, host_flags(flags));
    if (r < 0) return io_err(s, errno);
    if (hm.msg_name && a.sin_family == AF_INET) udp_note(s - NX_FD_BASE, &a.sin_addr, a.sin_port, !reading);
    else if (!reading && g_fd[s - NX_FD_BASE].peer_port) { uint16_t pb = htons(g_fd[s - NX_FD_BASE].peer_port); udp_note(s - NX_FD_BASE, g_fd[s - NX_FD_BASE].peer, pb, 1); }
    { int i = s - NX_FD_BASE; if (reading) g_fd[i].rcvd += (uint64_t)r; else g_fd[i].sent += (uint64_t)r;
      if (reading && !r && g_fd[i].type == SOCK_STREAM && !g_fd[i].eof_said) { g_fd[i].eof_said = 1; LOG("rustendo: socket %d: the server closed the connection (%u.%u.%u.%u:%u)", s, g_fd[i].peer[0], g_fd[i].peer[1], g_fd[i].peer[2], g_fd[i].peer[3], g_fd[i].peer_port); } }
    if (reading) {
        m->flags = (hm.msg_flags & MSG_TRUNC ? 0x10 : 0) | (hm.msg_flags & MSG_CTRUNC ? 0x20 : 0);
        m->controllen = 0;
        if (m->name && m->namelen) { unsigned nl = m->namelen; if (hm.msg_namelen >= 8 && a.sin_family == AF_INET) sa_out(&a, m->name, &nl); else nl = 0; m->namelen = nl; }
    }
    return (long)r;
}
long nx_sendmsg(int s, const void *msg, int flags) { return msg_io(s, (g_msghdr *)(uintptr_t)msg, flags, 0); }
long nx_recvmsg(int s, void *msg, int flags) { return msg_io(s, (g_msghdr *)msg, flags, 1); }

// ---------------------------------------------------------------- Poll / Select
typedef struct { int32_t fd; int16_t events, revents; } g_pollfd;
static short ev_in(int16_t e) { return (short)((e & 0xff) | (e & 0x100 ? POLLWRBAND : 0)); }
static int16_t ev_out(short e) { return (int16_t)((e & 0xff & ~POLLWRNORM) | (e & POLLWRNORM ? 0x4 : 0) | (e & POLLWRBAND ? 0x100 : 0)); }
static int wait_poll(struct pollfd *p, int n, int ms) {   // a wait the guest core is given up for; an endless one comes back after NX_WAIT_CAP_MS
    if (ms < 0) ms = NX_WAIT_CAP_MS;
    if (ms) dm_thread_native_wait(1);
    int r = poll(p, (nfds_t)n, ms);
    int e = errno;
    if (ms) dm_thread_native_wait(0);
    errno = e;
    return r;
}
int nx_poll(void *fds, uint64_t n, int ms) {
    g_pollfd *g = fds;
    if ((!g && n) || n > NX_POLL_MAX) return fail(EINVAL);
    struct pollfd h[NX_POLL_MAX]; int map[NX_POLL_MAX], valid = 0, bad = 0;
    for (uint64_t i = 0; i < n; i++) {
        g[i].revents = 0;
        if (g[i].fd < 0) continue;
        int hfd = host_of(g[i].fd, 0);
        if (hfd < 0) { g[i].revents = 0x20; bad++; continue; }   // POLLNVAL
        h[valid].fd = hfd; h[valid].events = ev_in(g[i].events); h[valid].revents = 0; map[valid++] = (int)i;
    }
    int r = valid ? wait_poll(h, valid, bad ? 0 : ms) : bad ? 0 : wait_poll(NULL, 0, ms);
    if (r < 0) return fail(errno);
    int ready = bad;
    for (int k = 0; k < valid; k++) if (h[k].revents) { g[map[k]].revents = ev_out(h[k].revents); ready++; }
    return ready;
}
int nx_select(int nfds, uint64_t *r, uint64_t *w, uint64_t *e, const int64_t *tv) {
    uint64_t *sets[3] = {r, w, e};
    static const short evs[3] = {POLLIN, POLLOUT, POLLPRI};
    if (nfds > 1024) nfds = 1024;
    struct pollfd h[NX_POLL_MAX]; int from_fd[NX_POLL_MAX], np = 0;
    for (int fd = 0; fd < nfds; fd++) {
        short want = 0;
        for (int k = 0; k < 3; k++) if (sets[k] && (sets[k][fd >> 6] >> (fd & 63) & 1)) want |= evs[k];
        if (!want) continue;
        int hfd = host_of(fd, 0);
        if (hfd < 0) return fail(EBADF);
        if (np == NX_POLL_MAX) return fail(EINVAL);
        h[np].fd = hfd; h[np].events = want; h[np].revents = 0; from_fd[np++] = fd;
    }
    int ms = tv ? (int)(tv[0] * 1000 + tv[1] / 1000) : -1;
    int got = wait_poll(np ? h : NULL, np, ms);
    if (got < 0) return fail(errno);
    for (int k = 0; k < 3; k++) if (sets[k]) for (int i = 0; i < np; i++) sets[k][from_fd[i] >> 6] &= ~(1ull << (from_fd[i] & 63));
    int count = 0;
    for (int i = 0; i < np; i++) {
        short re = h[i].revents; int fd = from_fd[i];
        if (r && (h[i].events & POLLIN) && (re & (POLLIN | POLLHUP | POLLERR))) { r[fd >> 6] |= 1ull << (fd & 63); count++; }
        if (w && (h[i].events & POLLOUT) && (re & (POLLOUT | POLLERR | POLLHUP))) { w[fd >> 6] |= 1ull << (fd & 63); count++; }
        if (e && (h[i].events & POLLPRI) && (re & POLLPRI)) { e[fd >> 6] |= 1ull << (fd & 63); count++; }
    }
    return count;
}

// ---------------------------------------------------------------- names for the game
// addrinfo: {s32 flags, family, socktype, protocol; u32 addrlen, pad; char *canonname; sockaddr *addr; addrinfo *next} (the C interface's, FreeBSD's order);
// nn::socket::AddrInfo (typed) has the address at +0x18 and the name at +0x20 (mkwmp)
typedef struct { int32_t flags, family, socktype, protocol; uint32_t addrlen, pad; void *a18, *a20, *next; } g_addrinfo;
_Static_assert(sizeof(g_addrinfo) == 0x30, "console addrinfo");
static int service_port(const char *svc) {
    if (!svc || !*svc) return 0;
    if (!strcmp(svc, "https")) return 443;
    if (!strcmp(svc, "http")) return 80;
    char *end; unsigned long p = strtoul(svc, &end, 10);
    return *end || p > 65535 ? -1 : (int)p;
}
int nx_getaddrinfo(const char *node, const char *service, const void *hints, void **res, int typed) {
    if (!res) return 4;   // EAI_FAIL
    *res = NULL;
    const g_addrinfo *hi = hints;
    int family = hi ? hi->family : 0, socktype = hi ? hi->socktype : 0, protocol = hi ? hi->protocol : 0;
    if (family && family != 2) return 5;   // EAI_FAMILY (the console's numbers: FreeBSD's; EAI_FAIL 4, EAI_MEMORY 6, EAI_NONAME 8, EAI_SERVICE 9)
    int port = service_port(service);
    if (port < 0) return 9;                // EAI_SERVICE
    uint8_t ip[4] = {0};
    if (!node || !*node) { if (hi && (hi->flags & 1)) memset(ip, 0, 4); else { ip[0] = 127; ip[3] = 1; } }   // AI_PASSIVE: any address, else loopback
    else if (!resolve(node, ip)) return 8;
    g_addrinfo *ai = calloc(1, sizeof *ai); uint8_t *sa = calloc(1, 16);
    if (!ai || !sa) { free(ai); free(sa); return 6; }   // EAI_MEMORY
    sa[0] = 16; sa[1] = 2;
    uint16_t be = htons((uint16_t)port); memcpy(sa + 2, &be, 2); memcpy(sa + 4, ip, 4);
    ai->family = 2; ai->socktype = socktype ? socktype : 1; ai->protocol = protocol ? protocol : ai->socktype == 2 ? 17 : 6; ai->addrlen = 16;
    if (typed) ai->a18 = sa; else ai->a20 = sa;
    *res = ai;
    return 0;
}
void nx_freeaddrinfo(void *p) {
    for (g_addrinfo *ai = p; ai;) {
        g_addrinfo *next = ai->next;
        // the address is whichever of the two slots this host filled; the other is NULL (no canonical name is ever given)
        free(ai->a18); free(ai->a20); free(ai);
        ai = next;
    }
}
void *nx_gethostbyname(const char *name) {
    // hostent: {char *h_name; char **h_aliases; s32 h_addrtype, h_length; char **h_addr_list}, a thread's own as the C library's
    static __thread struct { char *name; char **aliases; int32_t type, length; char **list; char *list_v[2]; char *alias_v[1]; uint8_t addr[4]; char text[256]; } he;
    uint8_t ip[4];
    if (!name || !resolve(name, ip)) { set_err(ENOENT); return NULL; }
    memset(&he, 0, sizeof he);
    copy_field(he.text, sizeof he.text, name);
    memcpy(he.addr, ip, 4);
    he.name = he.text; he.aliases = he.alias_v; he.type = 2; he.length = 4; he.list_v[0] = (char *)he.addr; he.list = he.list_v;
    return &he;
}

// ---------------------------------------------------------------- eventfd (gRPC's poller wakes through one; a host eventfd, so Poll sees it with the sockets)
int nx_eventfd(uint64_t initval, int flags) {
    int h = eventfd((unsigned)initval, EFD_NONBLOCK | EFD_CLOEXEC | (flags & 1 ? EFD_SEMAPHORE : 0));
    if (h < 0) return fail(errno);
    int fd = fd_new(K_EFD, h, 0);
    if (fd < 0) { close(h); return fail(EMFILE); }
    g_fd[fd - NX_FD_BASE].efd_nonblock = g_fd[fd - NX_FD_BASE].guest_nonblock = (flags & 4) != 0;
    return fd;
}
int nx_eventfd_read(int fd, uint64_t *v) {
    int i = slot_of(fd);
    if (i < 0 || g_fd[i].kind != K_EFD) return fail(EBADF);
    for (;;) {
        uint64_t x; ssize_t r = read(g_fd[i].host, &x, 8);
        if (r == 8) { if (v) *v = x; return 0; }
        if (errno != EAGAIN || g_fd[i].efd_nonblock) return fail(errno);
        struct pollfd p = {g_fd[i].host, POLLIN, 0};
        wait_poll(&p, 1, -1);   // a blocking read: waits in slices
    }
}
int nx_eventfd_write(int fd, uint64_t v) {
    int i = slot_of(fd);
    if (i < 0 || g_fd[i].kind != K_EFD) return fail(EBADF);
    return write(g_fd[i].host, &v, 8) == 8 ? 0 : fail(errno);
}

#else   // not Linux: Rustendo is an Android feature of D2N; the Mac and iOS hosts never turn it on
int nx_on(void) { return 0; }
int nx_have_session(void) { return 0; }
void nx_reload(void) {}
uint64_t nx_account_id(void) { return 0; }
const char *nx_username(void) { return ""; }
size_t nx_token(char *out, size_t cap) { (void)out; (void)cap; return 0; }
int nx_local_ip(uint8_t ip[4]) { (void)ip; return 0; }
const uint8_t *nx_ca(size_t *len) { if (len) *len = 0; return NULL; }
size_t nx_pins(char *out, size_t cap) { if (out && cap) out[0] = 0; return 0; }
int nx_is_fd(int fd) { (void)fd; return 0; }
int nx_socket(int a, int b, int c) { (void)a; (void)b; (void)c; return -1; }
int nx_bind(int s, const void *a, unsigned n) { (void)s; (void)a; (void)n; return -1; }
int nx_connect(int s, const void *a, unsigned n) { (void)s; (void)a; (void)n; return -1; }
int nx_listen(int s, int b) { (void)s; (void)b; return -1; }
int nx_accept(int s, void *a, unsigned *n) { (void)s; (void)a; (void)n; return -1; }
int nx_close(int s) { (void)s; return -1; }
int nx_host_fd(int fd) { (void)fd; return -1; }
void nx_redirect_name(char *out, size_t n) { if (n) out[0] = 0; }
int nx_shutdown(int s, int h) { (void)s; (void)h; return -1; }
int nx_getpeername(int s, void *a, unsigned *n) { (void)s; (void)a; (void)n; return -1; }
int nx_getsockname(int s, void *a, unsigned *n) { (void)s; (void)a; (void)n; return -1; }
int nx_getsockopt(int s, int l, int o, void *v, unsigned *n) { (void)s; (void)l; (void)o; (void)v; (void)n; return -1; }
int nx_setsockopt(int s, int l, int o, const void *v, unsigned n) { (void)s; (void)l; (void)o; (void)v; (void)n; return -1; }
int nx_fcntl(int s, int c, long a) { (void)s; (void)c; (void)a; return -1; }
long nx_recv(int s, void *b, unsigned long n, int f) { (void)s; (void)b; (void)n; (void)f; return -1; }
long nx_recvfrom(int s, void *b, unsigned long n, int f, void *a, unsigned *l) { (void)s; (void)b; (void)n; (void)f; (void)a; (void)l; return -1; }
long nx_send(int s, const void *b, unsigned long n, int f) { (void)s; (void)b; (void)n; (void)f; return -1; }
long nx_sendto(int s, const void *b, unsigned long n, int f, const void *a, unsigned l) { (void)s; (void)b; (void)n; (void)f; (void)a; (void)l; return -1; }
long nx_sendmsg(int s, const void *m, int f) { (void)s; (void)m; (void)f; return -1; }
long nx_recvmsg(int s, void *m, int f) { (void)s; (void)m; (void)f; return -1; }
int nx_poll(void *f, uint64_t n, int ms) { (void)f; (void)n; (void)ms; return -1; }
int nx_select(int n, uint64_t *r, uint64_t *w, uint64_t *e, const int64_t *t) { (void)n; (void)r; (void)w; (void)e; (void)t; return -1; }
int nx_getaddrinfo(const char *n, const char *s, const void *h, void **r, int t) { (void)n; (void)s; (void)h; (void)t; if (r) *r = NULL; return 4; }
void nx_freeaddrinfo(void *a) { (void)a; }
void *nx_gethostbyname(const char *n) { (void)n; return NULL; }
int nx_eventfd(uint64_t v, int f) { (void)v; (void)f; return -1; }
int nx_eventfd_read(int fd, uint64_t *v) { (void)fd; (void)v; return -1; }
int nx_eventfd_write(int fd, uint64_t v) { (void)fd; (void)v; return -1; }
#endif

// Networking (out of scope: online play/friends/store/cloud saves): all hooked up as "network unavailable", the game takes the offline branch.
// Cuts: nifm reports no network; socket only hooks up Initialize (returns success, creates no session), the rest of socket/ssl/friends are hooked up as failures when they come into use.
#include "hle.h"
#include "hle_coop.h"
#include "hle_rustendo.h"
#include "hle_nxssl.h"
#include <stdatomic.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>

HLE_FORCE("_ZN2nn6socket10InitializeERKNS0_6ConfigE", "connects to the bsd socket service; offline, creates no session (cut)", Result, h_socket_Initialize, const void *cfg) { (void)cfg; return RES_OK; }
// SDK 21 (Star Fox) inlines nn::socket::Initialize(const Config &) into the game, and the service connection is this call
HLE_FORCE("_ZN2nn6socket8internal10InitializeEi", "connects to the bsd socket service; offline, creates no session (cut)", Result, h_socket_InitializeInternal, int n) { (void)n; return RES_OK; }
HLE_FORCE("_ZN2nn4nifm10InitializeEv", "connects to the nifm network management service; offline (cut)", Result, h_nifm_Initialize, void) { return RES_OK; }
// The request is asynchronous on Horizon: SubmitNetworkRequest only hands it to the nifm service, and IsNetworkRequestOnHold stays true until the service has evaluated it, so a query
// right after the submission finds it on hold. Pikmin 4 (Unreal Engine 4.26, main+0x203f3b0) relies on that: it starts its BCAT thread, whose Run (main+0x203f510) sets its status
// to 2, submits, waits while on hold and sets 6 (done, offline), and only then stores status 1 itself; answered at once, a thread that ran first finished before that store, the 1 stayed,
// and the boot state machine (main+0x1f2f764, state 7) waited for the status forever at the black loading screen (about 1 boot in 6, 3 in 4 with four at once). Pikmin 4 sleeps 10 ms
// between its queries, so a request that is on hold at the first query is all it needs.
// Each query is an IPC to the nifm service on Horizon, which evaluates the request as it serves them (offline, a rejection), so the request is on hold for the first query after
// the submission and settled at the next. The hold used to be 50 ms of host time: Hades' NetworkPollThread (main+0x27aaa0) polls with SleepThread(0) and cancels after 2,000
// queries, 2,000 IPCs on the Switch but 0.1 ms here, so it cancelled and submitted again forever (1.17 billion queries a minute, a host core). Its stamp, now_ns() | 1, also read
// as settled at once whenever the next query came within the same 42 ns clock tick (30% of Hades' submissions)
static _Atomic int g_nifm_hold;   // queries the pending request still answers "on hold" (0 = none, or settled)
HLE_FORCE("_ZN2nn4nifm20SubmitNetworkRequestEv", "offline: the request is on hold for the first query, then settles as unavailable", void, h_nifm_Submit, void) { atomic_store(&g_nifm_hold, 1); NET_TRACE("nifm::SubmitNetworkRequest"); }
HLE_FORCE("_ZN2nn4nifm20CancelNetworkRequestEv", "offline: drops the pending request", void, h_nifm_Cancel, void) { atomic_store(&g_nifm_hold, 0); NET_TRACE("nifm::CancelNetworkRequest"); }
HLE_FORCE("_ZN2nn4nifm22IsNetworkRequestOnHoldEv", "offline: on hold for the first query after the submission", int, h_nifm_OnHold, void) {
    int h = atomic_load(&g_nifm_hold);
    while (h > 0 && !atomic_compare_exchange_weak(&g_nifm_hold, &h, h - 1)) {}
    NET_TRACE("nifm::IsNetworkRequestOnHold -> %d", h > 0);
    return h > 0;
}
// DM_ONLINE=1 (hle.h dm_online): the network is available and has a private address; no socket works, so nothing leaves the host
HLE_FORCE("_ZN2nn4nifm18IsNetworkAvailableEv", "offline: the network is unavailable (online with DM_ONLINE=1)", int, h_nifm_Available, void) { NET_TRACE("nifm::IsNetworkAvailable -> %d", dm_online()); return dm_online(); }
// Returns bool (`and w0, w0, #1`, Metroid Dread's sdk+0x336210): whether the system's network screen resolved the error
HLE_FORCE("_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", "offline: not resolved, shows no system network screen", unsigned, h_nifm_HandleErr, void) { return 0; }
HLE_FORCE_BIG("_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE", "offline: no IP (192.168.1.2 with DM_ONLINE=1)", Result, h_nifm_GetIp, uint32_t *a) { if (nx_on()) { uint8_t ip[4]; if (a && nx_local_ip(ip)) { memcpy(a, ip, 4); return RES_OK; } }
    if (a) { static const uint8_t ip[4] = {192, 168, 1, 2}; if (dm_online()) memcpy(a, ip, 4); else *a = 0; }
    NET_TRACE("nifm::GetCurrentPrimaryIpAddress -> %s", dm_online() ? "192.168.1.2" : "fail");
    return dm_online() ? RES_OK : RES_FAIL;
}
HLE_FORCE("_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE", "offline: fails (no proxy setting; DM_ONLINE=1: succeeds, proxy disabled)", Result, h_nifm_GetProxy, void *p) {
    // nn::nifm::ProxySetting (0xaa bytes): byte 0 = enabled. The game's HTTP layer (libcurl, main+0x1566948 / +0x1769210) reads a failure and a disabled proxy alike as no proxy; online, the call a console with a connection answers
    if (dm_online() && p) memset(p, 0, 0xaa);
    NET_TRACE("nifm::GetCurrentProxySetting -> %s", dm_online() ? "ok, disabled" : "fail");
    return dm_online() ? RES_OK : RES_FAIL;
}
// ---------- nsd server name resolution / pctl free communication: networking, out of scope ----------
// Offline, cut: fails. DM_ONLINE=1: succeeds with the name unchanged (nn::nsd::Fqdn: 256 bytes of text), as the service does for a name its setting file does not rename; the socket calls that follow still fail (hle_offline.c)
static Result nsd_resolve(const char *fn, void *out, const void *in) {
    NET_TRACE("nsd::%s \"%.80s\" -> %s", fn, in ? (const char *)in : "?", dm_online() ? "same name" : "fail");
    if (!dm_online() || !out || !in) return RES_FAIL;
    if (nx_on()) {   // Banana-Den: the console puts its environment in for a "%" ("lp1", as GetEnvironmentIdentifier says): Pia's and gRPC's server names come here first
        char name[256]; int n = 0;
        for (int i = 0; i < 256 && ((const char *)in)[i] && n < 255; i++) {
            char ch = ((const char *)in)[i];
            if (ch != '%') { name[n++] = ch; continue; }
            for (const char *env = "lp1"; *env && n < 255; env++) name[n++] = *env;
        }
        name[n] = 0;
        memset(out, 0, 256); memcpy(out, name, (size_t)n + 1);
        static _Atomic int said; if (atomic_fetch_add(&said, 1) < 40) LOG("rustendo: nsd %s \"%.80s\" -> \"%s\"", fn, (const char *)in, name);
        return RES_OK;
    }
    if (out != in) memcpy(out, in, 256);
    return RES_OK;
}
HLE_FORCE_BIG("_ZN2nn3nsd7ResolveEPNS0_4FqdnERKS1_", "server name resolution, networking out of scope; cut", Result, h_nsd_Resolve, void *out, const void *in) { return nsd_resolve("Resolve", out, in); }
HLE_FORCE_BIG("_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_", "server name resolution, networking out of scope; cut", Result, h_nsd_ResolveEx, void *out, const void *in) { return nsd_resolve("ResolveEx", out, in); }
HLE_FORCE("nnsslInitialize", "connects to the ssl service; the network library's global init needs it to succeed, offline creates no session (cut)", Result, h_ssl_Initialize, void) { return RES_OK; }
HLE_FORCE("nnsslFinalize", "pairs with nnsslInitialize (cut)", Result, h_ssl_Finalize, void) { return RES_OK; }

// ---------- socket: offline, all calls that contact the service return -1 in BSD convention, error code ENETDOWN ----------
// Not cut: Inet* / nnsocketInet* byte order and address text conversion (pure computation).
#define SK_ENETDOWN 50                  // Horizon sockets use FreeBSD error codes
static __thread int t_skerr = SK_ENETDOWN;
static int sk_fail(void) { t_skerr = SK_ENETDOWN; return -1; }
void dm_sk_seterr(int e) { t_skerr = e; }
int dm_sk_geterr(void) { return t_skerr; }   // hle_coop.c: the co-op module's BSD errno
#define SKF(m, cname, ...) HLE_FORCE_BIG(m, "bsd socket service (cut): returns -1/ENETDOWN", int, cname, __VA_ARGS__)
// Poll / Select with nothing to wait on: the host creates no socket, so a game's descriptors are all -1, or it passes none. POSIX and Horizon's bsd service ignore negative
// descriptors and wait out the timeout, returning 0. Failing at once made Dark Souls Remastered's network thread ("NexusRevolution Socket", main+0x92c7c4) spin a core at 100%
// on Poll(fds, 0, 33 ms), 11,000 calls a second. An endless wait on nothing never returns on hardware; here it returns 0 after 100 ms: a thread in a host hook pauses for a garbage
// collector (IL2CPP's, hle_thread.c) only once the hook returns, and the caller can still see a shutdown
void dm_guest_sleep_ns(int64_t ns);
static int sk_idle(int64_t ms) { dm_guest_sleep_ns((ms < 0 ? 100 : ms) * 1000000); return 0; }

// ---------- eventfd: a local counter, not networking, so it is served offline as well ----------
// nn::socket::EventFd is Linux's eventfd on the bsd service: a 64-bit counter that write adds to and read takes (all of it, or 1 with the semaphore flag), readable while
// it is not zero. On a console it works with no network. gRPC (in Nintendo's online library, NPLN) wakes its poller through one: The Legend of Zelda: Ocarina of Time
// (0400486024DEC000) starts that library at boot, its poll engine's initializer (main+0x21f1280) found no wakeup fd while every socket call failed, no engine started and
// gRPC aborted (main+0x21f0c7c). Descriptors 512..575: below select's 1024, and the host makes no other descriptor. Flags as Horizon numbers them (gRPC passes 6:
// nonblocking + close-on-exec); fcntl's O_NONBLOCK, F_GETFL and F_SETFL are FreeBSD's. A failed read or write also sets the C library's errno, which gRPC reads
// (Linux numbers: EAGAIN 11, EINTR 4), beside the socket error code
enum { EFD_BASE = 512, EFD_MAX = 64, EFD_SEMAPHORE = 1, EFD_NONBLOCK = 4, SK_O_NONBLOCK = 4, SK_F_GETFD = 1, SK_F_SETFD = 2, SK_F_GETFL = 3, SK_F_SETFL = 4 };
enum { SK_EBADF = 9, SK_EAGAIN = 35, SK_EINVAL = 22, LIBC_EBADF = 9, LIBC_EAGAIN = 11, LIBC_EINVAL = 22 };
enum { SK_POLLIN = 1, SK_POLLOUT = 4, SK_POLLNVAL = 0x20, SK_POLLRDNORM = 0x40, SK_POLLWRNORM = 4 };
static struct { int used, nonblock, sem; uint64_t count; } g_efd[EFD_MAX];
static pthread_mutex_t g_efd_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_efd_cv = PTHREAD_COND_INITIALIZER;   // broadcast on every change of a counter
static int efd_slot(int fd) { int i = fd - EFD_BASE; return i >= 0 && i < EFD_MAX && g_efd[i].used ? i : -1; }   // caller holds g_efd_mu
static int efd_err(int sk, int libc) {   // -1 with the socket error code and the guest's errno
    static int *(*loc)(void); t_skerr = sk;
    if (!loc) loc = guest_sym("__errno_location");
    if (loc) *loc() = libc;
    return -1;
}
static int efd_wait(int64_t ms) {   // waits for a change of any counter, at most ms (< 0: 100 ms, as an endless wait, sk_idle); 0 when the time is up. Caller holds g_efd_mu
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    int64_t ns = ts.tv_nsec + (ms < 0 || ms > 100 ? 100 : ms) * 1000000;
    ts.tv_sec += ns / 1000000000; ts.tv_nsec = ns % 1000000000;
    return pthread_cond_timedwait(&g_efd_cv, &g_efd_mu, &ts) != ETIMEDOUT;
}
static int efd_close(int fd) {   // 1 when fd was an eventfd (now closed)
    pthread_mutex_lock(&g_efd_mu); int i = efd_slot(fd); if (i >= 0) g_efd[i].used = 0; pthread_mutex_unlock(&g_efd_mu);
    return i >= 0;
}
static int efd_fcntl(int fd, int cmd, long arg, int *out) {   // 1 when fd was an eventfd (*out: the result)
    pthread_mutex_lock(&g_efd_mu); int i = efd_slot(fd);
    if (i >= 0) {
        if (cmd == SK_F_GETFL) *out = g_efd[i].nonblock ? SK_O_NONBLOCK : 0;
        else if (cmd == SK_F_SETFL) { g_efd[i].nonblock = (arg & SK_O_NONBLOCK) != 0; *out = 0; }
        else if (cmd == SK_F_GETFD || cmd == SK_F_SETFD) *out = 0;   // close-on-exec: no exec here
        else *out = efd_err(SK_EINVAL, LIBC_EINVAL);
    }
    pthread_mutex_unlock(&g_efd_mu); return i >= 0;
}
HLE_FORCE_BIG("_ZN2nn6socket7EventFdEmNS0_12EventFdFlagsE", "eventfd: a local counter (no network needed)", int, h_sk_EventFd, uint64_t v, int f) { if (nx_on()) return nx_eventfd(v, f);
    pthread_mutex_lock(&g_efd_mu); int i = 0;
    while (i < EFD_MAX && g_efd[i].used) i++;
    if (i < EFD_MAX) { g_efd[i].used = 1; g_efd[i].count = v; g_efd[i].nonblock = (f & EFD_NONBLOCK) != 0; g_efd[i].sem = (f & EFD_SEMAPHORE) != 0; }
    pthread_mutex_unlock(&g_efd_mu);
    if (i == EFD_MAX) { LOG("[RED] eventfd: more than %d open", EFD_MAX); return efd_err(24, 24); }   // EMFILE
    { static _Atomic int once; if (!atomic_exchange(&once, 1)) LOG("eventfd: served by the host (first: descriptor %d, flags %#x)", EFD_BASE + i, f); }
    return EFD_BASE + i;
}
HLE_FORCE_BIG("_ZN2nn6socket11EventFdReadEiPm", "eventfd: takes the counter (or 1 with the semaphore flag)", int, h_sk_EventFdRead, int fd, uint64_t *v) { if (nx_on()) return nx_eventfd_read(fd, v);
    pthread_mutex_lock(&g_efd_mu); int i;
    while ((i = efd_slot(fd)) >= 0 && !g_efd[i].count && !g_efd[i].nonblock) efd_wait(-1);
    int r = i < 0 ? -2 : !g_efd[i].count ? -1 : 0;
    if (!r) { uint64_t take = g_efd[i].sem ? 1 : g_efd[i].count; g_efd[i].count -= take; if (v) *v = take; pthread_cond_broadcast(&g_efd_cv); }
    pthread_mutex_unlock(&g_efd_mu);
    return r == -2 ? efd_err(SK_EBADF, LIBC_EBADF) : r ? efd_err(SK_EAGAIN, LIBC_EAGAIN) : 0;
}
HLE_FORCE_BIG("_ZN2nn6socket12EventFdWriteEim", "eventfd: adds to the counter", int, h_sk_EventFdWrite, int fd, uint64_t v) { if (nx_on()) return nx_eventfd_write(fd, v);
    pthread_mutex_lock(&g_efd_mu); int i;
    if (v == UINT64_MAX) { pthread_mutex_unlock(&g_efd_mu); return efd_err(SK_EINVAL, LIBC_EINVAL); }
    while ((i = efd_slot(fd)) >= 0 && g_efd[i].count > UINT64_MAX - 1 - v && !g_efd[i].nonblock) efd_wait(-1);
    int r = i < 0 ? -2 : g_efd[i].count > UINT64_MAX - 1 - v ? -1 : 0;
    if (!r) { g_efd[i].count += v; pthread_cond_broadcast(&g_efd_cv); }
    pthread_mutex_unlock(&g_efd_mu);
    return r == -2 ? efd_err(SK_EBADF, LIBC_EBADF) : r ? efd_err(SK_EAGAIN, LIBC_EAGAIN) : 0;
}

typedef struct { int32_t fd; int16_t events, revents; } sk_pollfd;
static int efd_ready(int i, int ev) {   // the poll events an eventfd has now. Caller holds g_efd_mu
    return (ev & (SK_POLLIN | SK_POLLRDNORM) & (g_efd[i].count ? ~0 : 0)) | (ev & (SK_POLLOUT | SK_POLLWRNORM) & (g_efd[i].count < UINT64_MAX - 1 ? ~0 : 0));
}
// Poll: eventfds are waited on (in slices of at most 100 ms, as an endless wait, sk_idle). A descriptor the host never made (it creates no socket) reports no event: Star Fox's HTTP
// thread polls two with a zero timeout, its wake-up eventfd that failed (-1) and a garbage one, and takes any failure but EINTR as fatal (main+0xbe2efc4). On a console a socket with
// nothing to say reports no event at the timeout, so that is the answer for every such descriptor: nothing ready, the timeout waited out, 0. Failing with ENETDOWN here made the loop abort
// DM_COOP: a poll that has one of the co-op module's virtual sockets in it (descriptors COOP_FD_BASE.. made by coop_vnet_socket) waits in short slices over both kinds: the module's queues for
// the virtual ones (coop_vnet_poll with no wait), the eventfd table for the others. A wait of -1 is the usual 100 ms idle, as sk_idle. The list is passed to the module 64 descriptors at
// a time, so one of any length gets every revents written
static int coop_mixed_poll(coop_node *cn, sk_pollfd *p, uint64_t n, int ms) {
    int64_t left = ms < 0 ? 100 : ms;
    for (;;) {
        int ready = 0;
        for (uint64_t base = 0; base < n;) {
            coop_pollfd v[64];
            uint64_t count = n - base < 64 ? n - base : 64;
            for (uint64_t i = 0; i < count; i++) {
                uint64_t at = base + i;
                int virt = p[at].fd >= COOP_FD_BASE && coop_vnet_is(cn, p[at].fd);
                v[i].fd = virt ? p[at].fd : -1;
                v[i].events = p[at].events;
                v[i].revents = 0;
            }
            int poll_result = coop_vnet_poll(cn, v, count, 0);
            if (poll_result < 0) return dm_coop_ret(poll_result);
            pthread_mutex_lock(&g_efd_mu);
            for (uint64_t i = 0; i < count; i++) {
                uint64_t at = base + i;
                if (v[i].fd >= 0) p[at].revents = v[i].revents;
                else {
                    int k = p[at].fd >= 0 ? efd_slot(p[at].fd) : -1;
                    p[at].revents = (int16_t)(k >= 0 ? efd_ready(k, p[at].events) : 0);
                }
                ready += p[at].revents != 0;
            }
            pthread_mutex_unlock(&g_efd_mu);
            base += count;
        }
        if (ready || left <= 0) return ready;
        dm_guest_sleep_ns(2000000);
        left -= 2;
    }
}
int dm_sk_poll(void *fds, uint64_t n, int ms) {   // also hle_offline.c's plain pollfd form
    if (nx_on()) return nx_poll(fds, n, ms);   // D2N: Rustendo's host sockets and eventfds (hle_rustendo.c)
    { coop_node *cn = dm_coop_node(); if (cn) { sk_pollfd *q = fds; for (uint64_t i = 0; i < n; i++) if (q[i].fd >= COOP_FD_BASE && coop_vnet_is(cn, q[i].fd)) return coop_mixed_poll(cn, q, n, ms); } }
    sk_pollfd *p = fds; int any = 0;
    pthread_mutex_lock(&g_efd_mu);
    for (uint64_t i = 0; i < n; i++) if (p[i].fd >= 0) {
        if (efd_slot(p[i].fd) >= 0) { any = 1; continue; }
        static int once; if (!once++) LOG("socket: Poll of %llu descriptors with one the host never made (fd %d, events %#x; %d ms): nothing ready at the timeout", (unsigned long long)n, p[i].fd, p[i].events, ms);
    }
    if (!any) { pthread_mutex_unlock(&g_efd_mu); for (uint64_t i = 0; i < n; i++) p[i].revents = 0; return sk_idle(ms); }
    int ready;
    for (int64_t left = ms;;) {
        ready = 0;
        for (uint64_t i = 0; i < n; i++) { int k = p[i].fd >= 0 ? efd_slot(p[i].fd) : -1; p[i].revents = (int16_t)(k >= 0 ? efd_ready(k, p[i].events) : 0); ready += p[i].revents != 0; }
        if (ready || !left || !efd_wait(left)) break;   // ready, a zero timeout, or a slice passed with no change
        if (left > 0) left = left > 100 ? left - 100 : 0;
    }
    pthread_mutex_unlock(&g_efd_mu);
    return ready;
}
int dm_sk_select(int nfds, const uint64_t *r, const uint64_t *w, const uint64_t *e, const int64_t *tv) {   // fd_set: 1024 bits; timeval: {i64 seconds, i64 microseconds}
    if (nx_on()) return nx_select(nfds, (uint64_t *)r, (uint64_t *)w, (uint64_t *)e, tv);
    uint64_t *sets[3] = {(uint64_t *)r, (uint64_t *)w, (uint64_t *)e}, want[3][16] = {{0}}; int any = 0;
    if (nfds > 1024) nfds = 1024;
    coop_node *cn = dm_coop_node();   // made (once) before the eventfd lock is taken
    pthread_mutex_lock(&g_efd_mu);
    for (int k = 0; k < 3; k++) for (int fd = 0; sets[k] && fd < nfds; fd++) if (sets[k][fd >> 6] >> (fd & 63) & 1) {
        if (efd_slot(fd) < 0 && !(cn && fd >= COOP_FD_BASE && coop_vnet_is(cn, fd))) { pthread_mutex_unlock(&g_efd_mu); return sk_fail(); }
        want[k][fd >> 6] |= 1ull << (fd & 63); any = 1;
    }
    pthread_mutex_unlock(&g_efd_mu);
    int64_t ms = tv ? tv[0] * 1000 + tv[1] / 1000 : -1;
    if (!any) return sk_idle(ms);
    sk_pollfd p[(EFD_MAX + DM_COOP_FD_MAX) * 3]; unsigned char from[sizeof p / sizeof *p];
    int np = 0, ev[3] = {SK_POLLIN, SK_POLLOUT, 0};
    for (int k = 0; k < 3; k++) for (int fd = 0; fd < nfds; fd++) if (want[k][fd >> 6] >> (fd & 63) & 1 && np < (EFD_MAX + DM_COOP_FD_MAX) * 3) {
        from[np] = (unsigned char)k; p[np++] = (sk_pollfd){fd, (int16_t)ev[k], 0};
    }
    int got = dm_sk_poll(p, (uint64_t)np, (int)ms);
    if (got < 0) return got;
    // A virtual socket can close after validation. Select reports EBADF, not
    // Poll's POLLNVAL; leave all caller sets untouched on this error.
    for (int i = 0; i < np; i++) if (p[i].revents & SK_POLLNVAL) return efd_err(SK_EBADF, LIBC_EBADF);
    for (int k = 0; k < 3; k++) if (sets[k]) for (int fd = 0; fd < nfds; fd++) if (want[k][fd >> 6] >> (fd & 63) & 1) sets[k][fd >> 6] &= ~(1ull << (fd & 63));
    for (int i = 0; i < np; i++) if (p[i].revents) { int k = from[i]; sets[k][p[i].fd >> 6] |= 1ull << (p[i].fd & 63); }
    return got;
}
SKF("_ZN2nn6socket6SocketENS0_6FamilyENS0_4TypeENS0_8ProtocolE", h_sk_Socket, int a, int b, int c) { if (nx_on()) return nx_socket(a, b, c); coop_node *cn = dm_coop_node(); if (cn) return dm_coop_ret(coop_vnet_socket(cn, a, b, c)); return sk_fail(); }
SKF("_ZN2nn6socket4BindEiPKNS0_8SockAddrEj", h_sk_Bind, int s, const void *a, unsigned n) { if (nx_on()) return nx_bind(s, a, n); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_bind(dm_coop_node(), s, a, n)); return sk_fail(); }
SKF("_ZN2nn6socket7ConnectEiPKNS0_8SockAddrEj", h_sk_Connect, int s, const void *a, unsigned n) { if (nx_on()) return nx_connect(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("_ZN2nn6socket6ListenEii", h_sk_Listen, int s, int n) { if (nx_on()) return nx_listen(s, n); (void)s; (void)n; return sk_fail(); }
SKF("_ZN2nn6socket6AcceptEiPNS0_8SockAddrEPj", h_sk_Accept, int s, void *a, unsigned *n) { if (nx_on()) return nx_accept(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("_ZN2nn6socket5CloseEi", h_sk_Close, int s) { if (nx_on()) return nx_close(s); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_close(dm_coop_node(), s)); return efd_close(s) ? 0 : sk_fail(); }
SKF("_ZN2nn6socket11GetPeerNameEiPNS0_8SockAddrEPj", h_sk_GetPeerName, int s, void *a, unsigned *n) { if (nx_on()) return nx_getpeername(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("_ZN2nn6socket11GetSockNameEiPNS0_8SockAddrEPj", h_sk_GetSockName, int s, void *a, unsigned *n) { if (nx_on()) return nx_getsockname(s, a, n); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_getsockname(dm_coop_node(), s, a, n)); return sk_fail(); }
SKF("_ZN2nn6socket10GetSockOptEiNS0_5LevelENS0_6OptionEPvPj", h_sk_GetSockOpt, int s, int l, int o, void *v, unsigned *n) { if (nx_on()) return nx_getsockopt(s, l, o, v, n); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_getsockopt(dm_coop_node(), s, l, o, v, n)); return sk_fail(); }
SKF("_ZN2nn6socket10SetSockOptEiNS0_5LevelENS0_6OptionEPKvj", h_sk_SetSockOpt, int s, int l, int o, const void *v, unsigned n) { if (nx_on()) return nx_setsockopt(s, l, o, v, n); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_setsockopt(dm_coop_node(), s, l, o, v, n)); return sk_fail(); }
SKF("_ZN2nn6socket5FcntlEiNS0_12FcntlCommandEz", h_sk_Fcntl, int s, int c, long a) { if (nx_on()) return nx_fcntl(s, c, a); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_fcntl(dm_coop_node(), s, c, (int)a)); int r; return efd_fcntl(s, c, a, &r) ? r : sk_fail(); }
// SDK 21 overloads Star Fox imports: plain sockaddr, the ShutdownMethod enum, Read / Write and a name lookup without options; SetAllocator keeps nothing, as no session is created
SKF("_ZN2nn6socket11GetPeerNameEiP8sockaddrPj", h_sk_GetPeerName21, int s, void *a, unsigned *n) { if (nx_on()) return nx_getpeername(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("_ZN2nn6socket8ShutdownEiNS0_14ShutdownMethodE", h_sk_Shutdown21, int s, int how) { if (nx_on()) return nx_shutdown(s, how); (void)how; if (dm_coop_vfd(s)) return 0; return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket4ReadEiPvm", "bsd socket service (cut)", long, h_sk_Read, int s, void *b, unsigned long n) { if (nx_on()) return nx_recv(s, b, n, 0); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_recvfrom(dm_coop_node(), s, b, n, 0, NULL, NULL)); return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket5WriteEiPKvm", "bsd socket service (cut)", long, h_sk_Write, int s, const void *b, unsigned long n) { if (nx_on()) return nx_send(s, b, n, 0); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_sendto(dm_coop_node(), s, b, n, 0, NULL, 0)); return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket16GetHostEntByNameEPKc", "name resolution (cut): NULL", void *, h_sk_GetHostEnt21, const char *n) { if (nx_on()) return nx_gethostbyname(n); (void)n; t_skerr = SK_ENETDOWN; return NULL; }
HLE_FORCE_BIG("_ZN2nn6socket12SetAllocatorEPNS_14MemoryResourceE", "socket library allocator; no session is created, ignored", void, h_sk_SetAlloc, void *r) { (void)r; }
SKF("_ZN2nn6socket4PollEPNS0_6PollFdEmi", h_sk_Poll, void *f, unsigned long n, int t) { return dm_sk_poll(f, n, t); }
// The C library's poll (SDK 21's nnmusl, Star Fox): it needs the socket state of the initialization cut above and fails with EFAULT without it, which the game's loop takes as fatal, so it goes
// to the host's Poll too
SKF("poll", h_libc_Poll, void *f, unsigned long n, int t) { return dm_sk_poll(f, n, t); }
SKF("_ZN2nn6socket6SelectEiPNS0_5FdSetES2_S2_PNS0_7TimeValE", h_sk_Select, int n, void *r, void *w, void *e, void *t) { return dm_sk_select(n, r, w, e, t); }
SKF("_ZN2nn6socket17ResolverGetOptionEPNS0_14ResolverOptionENS0_17ResolverOptionKeyE", h_sk_ResGet, void *o, int k) { if (nx_on()) { if (o) memset((uint8_t *)o + 16, 0, 8); return 0; } (void)o; (void)k; return sk_fail(); }
SKF("_ZN2nn6socket17ResolverSetOptionERKNS0_14ResolverOptionE", h_sk_ResSet, const void *o) { if (nx_on()) return 0; (void)o; return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket4RecvEiPvmNS0_7MsgFlagE", "bsd socket service (cut)", long, h_sk_Recv, int s, void *b, unsigned long n, int f) { if (nx_on()) return nx_recv(s, b, n, f); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_recvfrom(dm_coop_node(), s, b, n, f, NULL, NULL)); return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket8RecvFromEiPvmNS0_7MsgFlagEPNS0_8SockAddrEPj", "bsd socket service (cut)", long, h_sk_RecvFrom, int s, void *b, unsigned long n, int f, void *a, unsigned *al) { if (nx_on()) return nx_recvfrom(s, b, n, f, a, al); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_recvfrom(dm_coop_node(), s, b, n, f, a, al)); return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket4SendEiPKvmNS0_7MsgFlagE", "bsd socket service (cut)", long, h_sk_Send, int s, const void *b, unsigned long n, int f) { if (nx_on()) return nx_send(s, b, n, f); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_sendto(dm_coop_node(), s, b, n, f, NULL, 0)); return sk_fail(); }
HLE_FORCE_BIG("_ZN2nn6socket11GetAddrInfoEPKcS2_PKNS0_8AddrInfoEPPS3_", "name resolution (cut): EAI_FAIL", int, h_sk_GetAddrInfo, const char *h, const char *s, const void *hint, void **res) { if (nx_on()) return nx_getaddrinfo(h, s, hint, res, 1);
    (void)h; (void)s; (void)hint; if (res) *res = NULL; return 4;   // EAI_FAIL
}
HLE_FORCE_BIG("_ZN2nn6socket12FreeAddrInfoEPNS0_8AddrInfoE", "pairs with GetAddrInfo (cut)", void, h_sk_FreeAddrInfo, void *ai) { if (nx_on()) { nx_freeaddrinfo(ai); return; } (void)ai; }
HLE_FORCE_BIG("_ZN2nn6socket16GetHostEntByNameEPKcPKNS0_14ResolverOptionEm", "name resolution (cut): NULL", void *, h_sk_GetHostEnt, const char *n, const void *o, unsigned long c) { if (nx_on()) return nx_gethostbyname(n); (void)n; (void)o; (void)c; t_skerr = SK_ENETDOWN; return NULL; }
HLE_FORCE_BIG("_ZN2nn6socket12GetLastErrorEv", "socket error code kept by the host", int, h_sk_GetLastError, void) { return t_skerr; }
// C interface
SKF("nnsocketSocket", h_nsk_Socket, int a, int b, int c) { return h_sk_Socket(a, b, c); }
SKF("nnsocketBind", h_nsk_Bind, int s, const void *a, unsigned n) { return h_sk_Bind(s, a, n); }
SKF("nnsocketConnect", h_nsk_Connect, int s, const void *a, unsigned n) { if (nx_on()) return nx_connect(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("nnsocketClose", h_nsk_Close, int s) { return h_sk_Close(s); }
SKF("nnsocketGetPeerName", h_nsk_GetPeerName, int s, void *a, unsigned *n) { if (nx_on()) return nx_getpeername(s, a, n); (void)s; (void)a; (void)n; return sk_fail(); }
SKF("nnsocketGetSockName", h_nsk_GetSockName, int s, void *a, unsigned *n) { return h_sk_GetSockName(s, a, n); }
SKF("nnsocketGetSockOpt", h_nsk_GetSockOpt, int s, int l, int o, void *v, unsigned *n) { return h_sk_GetSockOpt(s, l, o, v, n); }
SKF("nnsocketSetSockOpt", h_nsk_SetSockOpt, int s, int l, int o, const void *v, unsigned n) { return h_sk_SetSockOpt(s, l, o, v, n); }
SKF("nnsocketFcntl", h_nsk_Fcntl, int s, int c, long a) { return h_sk_Fcntl(s, c, a); }
SKF("nnsocketPoll", h_nsk_Poll, void *f, unsigned long n, int t) { return dm_sk_poll(f, n, t); }
SKF("nnsocketResolverGetOption", h_nsk_ResGet, void *o, int k) { if (nx_on()) { if (o) memset((uint8_t *)o + 16, 0, 8); return 0; } (void)o; (void)k; return sk_fail(); }
SKF("nnsocketResolverSetOption", h_nsk_ResSet, const void *o) { if (nx_on()) return 0; (void)o; return sk_fail(); }
HLE_FORCE_BIG("nnsocketRecv", "bsd socket service (cut)", long, h_nsk_Recv, int s, void *b, unsigned long n, int f) { if (nx_on()) return nx_recv(s, b, n, f); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_recvfrom(dm_coop_node(), s, b, n, f, NULL, NULL)); return sk_fail(); }
HLE_FORCE_BIG("nnsocketSend", "bsd socket service (cut)", long, h_nsk_Send, int s, const void *b, unsigned long n, int f) { if (nx_on()) return nx_send(s, b, n, f); if (dm_coop_vfd(s)) return dm_coop_ret(coop_vnet_sendto(dm_coop_node(), s, b, n, f, NULL, 0)); return sk_fail(); }
HLE_FORCE_BIG("nnsocketGetHostByNameWithOptions", "name resolution (cut): NULL", void *, h_nsk_GetHost, const char *n, const void *o, unsigned long c) { if (nx_on()) return nx_gethostbyname(n); (void)n; (void)o; (void)c; t_skerr = SK_ENETDOWN; return NULL; }
HLE_FORCE("nnsocketGetLastErrno", "socket error code kept by the host", int, h_nsk_GetErrno, void) { return t_skerr; }
HLE_FORCE("nnsocketSetLastErrno", "socket error code kept by the host", void, h_nsk_SetErrno, int e) { t_skerr = e; }

// ---------- ssl: offline, Initialize and a context's Create / Destroy succeed, everything else that contacts the service fails ----------
// A context is a session of the local ssl service, so on Horizon Create works with no network and only a connection needs one; DRAGON QUEST BUILDERS 2 ends its startup when Create fails (main+0x861260).
// Not cut: Context / Connection construction and destruction, Context::GetContextId (only read and write game objects).
// D2N: online on Rustendo (nx_on()), the service is hle_nxssl.c's TLS client (mbedTLS); offline every call fails as before. All on the big host stack (TLS needs it)
#define SSF(m, cname, ...) HLE_FORCE_BIG(m, "ssl service: Rustendo's TLS client when online (hle_nxssl.c), else fails", Result, cname, __VA_ARGS__)
HLE_FORCE("_ZN2nn3ssl10InitializeEv", "same as nnsslInitialize: succeeds, creates no session (cut)", Result, h_ssl_InitCpp, void) { return RES_OK; }
HLE_FORCE("_ZN2nn3ssl8FinalizeEv", "pairs with Initialize (cut)", Result, h_ssl_FinCpp, void) { return RES_OK; }
HLE_FORCE_BIG("_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", "a session of the local ssl service: succeeds offline, connects to nothing (cut)", Result, h_ssl_CtxCreate, void *self, int v) { (void)v; if (nx_on()) return nxs_ctx_create(self); (void)self; return RES_OK; }
HLE_FORCE_BIG("_ZN2nn3ssl7Context7DestroyEv", "pairs with Create (cut)", Result, h_ssl_CtxDestroy, void *self) { if (nx_on()) return nxs_ctx_destroy(self); (void)self; return RES_OK; }
SSF("_ZN2nn3ssl7Context19RegisterInternalPkiEPmNS1_11InternalPkiE", h_ssl_CtxRegPki, void *self, uint64_t *id, int p) { (void)self; (void)p; if (nx_on()) { if (id) *id = 1; return RES_OK; } (void)id; return RES_FAIL; }
SSF("_ZN2nn3ssl7Context9RemovePkiEm", h_ssl_CtxRemovePki, void *self, uint64_t id) { (void)self; (void)id; return nx_on() ? RES_OK : RES_FAIL; }
SSF("_ZN2nn3ssl14BuiltInManager28GetBuiltInCertificateBufSizeEPjPNS0_15CaCertificateIdEj", h_ssl_BiBufSize, uint32_t *o, void *ids, unsigned n) { if (nx_on()) { size_t l; nx_ca(&l); if (o) *o = (uint32_t)(24 + l); return l ? RES_OK : RES_FAIL; } (void)ids; (void)n; if (o) *o = 0; return RES_FAIL; }
SSF("_ZN2nn3ssl14BuiltInManager22GetBuiltInCertificatesEPPNS1_22BuiltInCertificateInfoEPhjPNS0_15CaCertificateIdEj", h_ssl_BiCerts, void **o, uint8_t *b, unsigned bs, void *ids, unsigned n) { (void)o; (void)b; (void)bs; (void)ids; (void)n; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection6CreateEPNS0_7ContextE", h_ssl_CnCreate, void *self, void *ctx) { if (nx_on()) return nxs_cn_create(self, ctx); (void)self; (void)ctx; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection7DestroyEv", h_ssl_CnDestroy, void *self) { if (nx_on()) return nxs_cn_destroy(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection11DoHandshakeEv", h_ssl_CnHandshake, void *self) { if (nx_on()) return nxs_cn_handshake(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_Pcj", h_ssl_CnHandshake4, void *self, uint32_t *sz, uint32_t *cnt, char *b, unsigned bs) { (void)b; (void)bs; if (sz) *sz = 0; if (cnt) *cnt = 0; if (nx_on()) return nxs_cn_handshake(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection11SetHostNameEPKcj", h_ssl_CnHost, void *self, const char *h, unsigned n) { if (nx_on()) return nxs_cn_set_host(self, h, n); (void)self; (void)h; (void)n; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection9SetIoModeENS1_6IoModeE", h_ssl_CnIoMode, void *self, int m) { if (nx_on()) return nxs_cn_set_iomode(self, m); (void)self; (void)m; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection15SetVerifyOptionENS1_12VerifyOptionE", h_ssl_CnVerify, void *self, int v) { if (nx_on()) return nxs_cn_set_verify(self, v); (void)self; (void)v; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection19SetSessionCacheModeENS1_16SessionCacheModeE", h_ssl_CnCache, void *self, int m) { (void)m; if (nx_on()) return nxs_cn_ok(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection20SetRenegotiationModeENS1_17RenegotiationModeE", h_ssl_CnReneg, void *self, int m) { (void)m; if (nx_on()) return nxs_cn_ok(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection9SetOptionENS1_10OptionTypeEb", h_ssl_CnOption, void *self, int o, int v) { (void)o; (void)v; if (nx_on()) return nxs_cn_ok(self); (void)self; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection19SetSocketDescriptorEi", h_ssl_CnSock, void *self, int s) { if (nx_on()) return nxs_cn_set_socket(self, s); (void)self; (void)s; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection19GetSocketDescriptorEPi", h_ssl_CnGetSock, void *self, int *s) { if (nx_on()) return nxs_cn_get_socket(self, s); (void)self; if (s) *s = -1; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection15GetConnectionIdEPm", h_ssl_CnId, void *self, uint64_t *o) { if (nx_on()) return nxs_cn_id(self, o); (void)self; if (o) *o = 0; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection12GetLastErrorEPNS_6ResultE", h_ssl_CnLastErr, void *self, uint32_t *r) { if (nx_on()) return nxs_cn_last_error(self, r); (void)self; if (r) *r = RES_FAIL; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection18GetVerifyCertErrorEPNS_6ResultE", h_ssl_CnVerifyErr, void *self, uint32_t *r) { if (nx_on()) return nxs_cn_verify_error(self, r); (void)self; if (r) *r = RES_FAIL; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection4PeekEPcPij", h_ssl_CnPeek, void *self, char *b, int *o, unsigned n) { if (nx_on()) { long r = nxs_cn_read(self, b, n, 1); if (o) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(self, &e); return e; } (void)self; (void)b; (void)n; if (o) *o = 0; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection4ReadEPcPij", h_ssl_CnReadR, void *self, char *b, int *o, unsigned n) { if (nx_on()) { long r = nxs_cn_read(self, b, n, 0); if (o) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(self, &e); return e; } (void)self; (void)b; (void)n; if (o) *o = 0; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection5WriteEPKcPij", h_ssl_CnWriteR, void *self, const char *b, int *o, unsigned n) { if (nx_on()) { long r = nxs_cn_write(self, b, n); if (o) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(self, &e); return e; } (void)self; (void)b; (void)n; if (o) *o = 0; return RES_FAIL; }
SSF("_ZN2nn3ssl10Connection4PollEPNS1_9PollEventES3_j", h_ssl_CnPoll, void *self, uint32_t *o, uint32_t *i, unsigned t) { if (nx_on()) return nxs_cn_poll(self, o, i, t); (void)self; (void)o; (void)i; (void)t; return RES_FAIL; }
HLE_FORCE_BIG("_ZN2nn3ssl10Connection7PendingEv", "ssl service: bytes in hand (hle_nxssl.c when online), else 0", int, h_ssl_CnPending, void *self) { if (nx_on()) return nxs_cn_pending(self); (void)self; return 0; }
HLE_FORCE_BIG("_ZN2nn3ssl10Connection4ReadEPcj", "ssl service: Rustendo's TLS client when online (hle_nxssl.c), else read returns -1", int, h_ssl_CnRead, void *self, char *b, unsigned n) { if (nx_on()) return (int)nxs_cn_read(self, b, n, 0); (void)self; (void)b; (void)n; return -1; }
HLE_FORCE_BIG("_ZN2nn3ssl10Connection5WriteEPKcj", "ssl service: Rustendo's TLS client when online (hle_nxssl.c), else write returns -1", int, h_ssl_CnWrite, void *self, const char *b, unsigned n) { if (nx_on()) return (int)nxs_cn_write(self, b, n); (void)self; (void)b; (void)n; return -1; }
// C interface (nnssl*, Nintendo's libcurl uses it: Mario Kart 8 Deluxe): each is the C++ call with the object first and the Result form of Read / Write / Peek (count through
// a pointer). Online on Rustendo, hle_nxssl.c serves them as the C++ take-overs above; offline they fail as before. A pointer argument is written only when it points into
// the guest's memory (dm_guest_as_contains), so a signature read wrong cannot write through a count or a size
int dm_guest_as_contains(uintptr_t a);
static int gp(const void *p) { return p && dm_guest_as_contains((uintptr_t)p); }
#define SSC(m, cname, ...) HLE_FORCE_BIG(m, "ssl service, C interface: Rustendo's TLS client when online (hle_nxssl.c), else fails", Result, cname, __VA_ARGS__)
SSC("nnsslConnectionCreate", h_nssl_Create, void *c, void *ctx) { return nx_on() ? nxs_cn_create(c, ctx) : RES_FAIL; }
SSC("nnsslConnectionDestroy", h_nssl_Destroy, void *c) { return nx_on() ? nxs_cn_destroy(c) : RES_FAIL; }
SSC("nnsslConnectionDoHandshake", h_nssl_Handshake0, void *c) { return nx_on() ? nxs_cn_handshake(c) : RES_FAIL; }
SSC("nnsslConnectionDoHandshakeWithCertBuffer", h_nssl_Handshake, void *c) { return nx_on() ? nxs_cn_handshake(c) : RES_FAIL; }   // (the certificate outputs are left as they are: nothing is verified)
SSC("nnsslConnectionGetConnectionId", h_nssl_GetId, void *c, uint64_t *o) { if (!nx_on()) return RES_FAIL; uint64_t id = 0; uint32_t r = nxs_cn_id(c, &id); if (gp(o)) *o = id; return r; }
SSC("nnsslConnectionGetNextAlpnProto", h_nssl_GetAlpn, void *c, int *state, int *len, char *b, unsigned n) { (void)b; (void)n; if (!nx_on()) return RES_FAIL; if (gp(state)) *state = 0; if (gp(len)) *len = 0; return nxs_cn_ok(c); }   // (0: not negotiated; the server is http/1.1)
SSC("nnsslConnectionGetVerifyCertError", h_nssl_VerifyErr, void *c, uint32_t *r) { if (!nx_on()) return RES_FAIL; uint32_t e = 0; nxs_cn_verify_error(c, &e); if (gp(r)) *r = e; return RES_OK; }
SSC("nnsslConnectionPeek", h_nssl_Peek, void *c, char *b, int *o, unsigned n) { if (!nx_on()) return RES_FAIL; long r = nxs_cn_read(c, b, n, 1); if (gp(o)) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(c, &e); return e; }
SSC("nnsslConnectionRead", h_nssl_Read, void *c, char *b, int *o, unsigned n) { if (!nx_on()) return RES_FAIL; long r = nxs_cn_read(c, b, n, 0); if (gp(o)) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(c, &e); return e; }
SSC("nnsslConnectionWrite", h_nssl_Write, void *c, const char *b, int *o, unsigned n) { if (!nx_on()) return RES_FAIL; long r = nxs_cn_write(c, b, n); if (gp(o)) *o = r < 0 ? 0 : (int)r; uint32_t e = RES_OK; if (r < 0) nxs_cn_last_error(c, &e); return e; }
// Pending: the count through a pointer when the second argument is one, else as the return value (both forms are seen in SDKs)
SSC("nnsslConnectionPending", h_nssl_Pending, void *c, int *o) { if (!nx_on()) return RES_FAIL; int n = nxs_cn_pending(c); if (gp(o)) { *o = n; return RES_OK; } return (Result)n; }
SSC("nnsslConnectionPoll", h_nssl_Poll, void *c, uint32_t *o, uint32_t *i, unsigned t) { if (!nx_on()) return RES_FAIL; uint32_t in = gp(i) ? *i : 1, out = 0; uint32_t r = nxs_cn_poll(c, &out, &in, t); if (gp(o)) *o = out; return r; }
SSC("nnsslConnectionSetHostName", h_nssl_SetHost, void *c, const char *h, unsigned n) { return nx_on() && gp(h) ? nxs_cn_set_host(c, h, n) : RES_FAIL; }
SSC("nnsslConnectionSetIoMode", h_nssl_SetIo, void *c, int m) { return nx_on() ? nxs_cn_set_iomode(c, m) : RES_FAIL; }
SSC("nnsslConnectionSetNextAlpnProto", h_nssl_SetAlpn, void *c) { return nx_on() ? nxs_cn_ok(c) : RES_FAIL; }   // (the client offers http/1.1, as DEN did for Nextendo)
SSC("nnsslConnectionSetOption", h_nssl_SetOpt, void *c) { return nx_on() ? nxs_cn_ok(c) : RES_FAIL; }
SSC("nnsslConnectionSetSessionCacheMode", h_nssl_SetCache, void *c) { return nx_on() ? nxs_cn_ok(c) : RES_FAIL; }
SSC("nnsslConnectionSetSocketDescriptor", h_nssl_SetSock, void *c, int s) { return nx_on() ? nxs_cn_set_socket(c, s) : RES_FAIL; }
SSC("nnsslConnectionSetVerifyOption", h_nssl_SetVerify, void *c, int v) { return nx_on() ? nxs_cn_set_verify(c, v) : RES_FAIL; }
SSC("nnsslConnectionGetSocketDescriptor", h_nssl_GetSock, void *c, int *o) { if (!nx_on()) return RES_FAIL; int s = -1; uint32_t r = nxs_cn_get_socket(c, &s); if (gp(o)) *o = s; return r; }
SSC("nnsslContextCreate", h_nssl_CtxCreate, void *x) { return nx_on() ? nxs_ctx_create(x) : RES_OK; }   // (offline it succeeds, as the C++ Create: a context needs no network)
SSC("nnsslContextDestroy", h_nssl_CtxDestroy, void *x) { return nx_on() ? nxs_ctx_destroy(x) : RES_OK; }
SSC("nnsslContextGetContextId", h_nssl_CtxGetId, void *x, uint64_t *o) { (void)x; if (!nx_on()) return RES_FAIL; if (gp(o)) *o = 1; return RES_OK; }
SSC("nnsslContextRegisterInternalPki", h_nssl_CtxRegPki, void *x, uint64_t *o) { (void)x; if (!nx_on()) return RES_FAIL; if (gp(o)) *o = 1; return RES_OK; }
SSC("nnsslContextImportServerPki", h_nssl_CtxImpSrv, void *x, uint64_t *o) { (void)x; if (!nx_on()) { if (gp(o)) *o = 0; return RES_FAIL; } if (gp(o)) *o = 2; return RES_OK; }   // (the server is checked by its key in hle_nxssl.c, not by the game's PKI)

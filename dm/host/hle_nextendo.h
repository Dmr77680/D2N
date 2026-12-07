// Banana-Den: online play on Nextendo Network (a community replacement for the console maker's servers), off unless DM_NEXTENDO=1.
// With it the host's socket, name resolution, nifm, account, friends and ssl takeovers (hle_net.c, hle_offline.c, hle_account.c, hle_friends.c) stop answering
// "network unavailable" and answer through real sockets of the phone instead:
//   - every socket is a host socket (always non-blocking on the host side), under a guest descriptor NX_FD_BASE.. (below select's 1024); eventfds are host eventfds,
//     so Poll and Select see sockets and eventfds alike;
//   - names follow Nextendo's emulator rules: nncs2-*.n.n.srv.nintendo.net -> the session's NAT host, every other name under the console maker's domains -> its server
//     host, an IPv4 literal as it is, anything else -> the phone's DNS;
//   - the network service account is the session's: its id from the Nextendo pid, its id token a JWT whose "nnex" claim carries the session's nx2 token
//     (the only claim Nextendo reads), the nickname the Nextendo username;
//   - the ssl built-in certificates are Nextendo's CA, which the game's own TLS (embedded OpenSSL of its gRPC channel) then trusts.
// The session comes from the launcher (Nextendo.java): DM_NX_SESSION names a file of key=value lines (token, expires, pid, account, username, server, nat, ca),
// read at start and again at each token load. The nx2 token is never logged.
// Constants on the guest side are Horizon's (FreeBSD's): sockaddr with a length byte, SOL_SOCKET 0xffff, SO_* and MSG_* values, O_NONBLOCK 0x800; error codes are
// the Linux numbers the bsd service and the game's C library use (EAGAIN 11, EINPROGRESS 115).
// Thanks to mkwmp by anarqz (GPL-3.0-or-later; native/probe/src/nextendo.c, npln.c, lobby_ca.c), whose rules, token claims, addrinfo layouts and certificate
// answer for Mario Kart World these follow (android/NOTICE.md).
#pragma once
#include <stddef.h>
#include <stdint.h>

int nx_on(void);                         // DM_NEXTENDO=1 (read once)
int nx_have_session(void);               // a session with a token was read
void nx_reload(void);                    // read DM_NX_SESSION again (each token load)

// ---- account / nifm / ssl ----
uint64_t nx_account_id(void);            // never 0 while a session is in hand
const char *nx_username(void);           // "" without a session
const char *nx_country(void);            // the account's country ("FR"), "" without one
size_t nx_token(char *out, size_t cap);  // the id token (JWT); 0 without a session or when it does not fit
int nx_local_ip(uint8_t ip[4]);          // the phone's address on the default route; 1 when known
const uint8_t *nx_ca(size_t *len);       // Nextendo's CA in DER; NULL without one

// ---- sockets: guest conventions in, guest conventions out (-1 and the error code set) ----
int nx_is_fd(int fd);
int nx_host_fd(int fd);                  // the phone's socket under a guest socket descriptor, -1 (hle_nxssl.c)
void nx_redirect_name(char *out, size_t n);   // the last name sent to the Nextendo server, "" (a TLS server name when the game sets none)
int nx_socket(int family, int type, int protocol);
int nx_bind(int s, const void *sa, unsigned n);
int nx_connect(int s, const void *sa, unsigned n);
int nx_listen(int s, int backlog);
int nx_accept(int s, void *sa, unsigned *n);
int nx_close(int s);
int nx_shutdown(int s, int how);
int nx_getpeername(int s, void *sa, unsigned *n);
int nx_getsockname(int s, void *sa, unsigned *n);
int nx_getsockopt(int s, int level, int opt, void *v, unsigned *n);
int nx_setsockopt(int s, int level, int opt, const void *v, unsigned n);
int nx_fcntl(int s, int cmd, long arg);
long nx_recv(int s, void *b, unsigned long n, int flags);
long nx_recvfrom(int s, void *b, unsigned long n, int flags, void *sa, unsigned *salen);
long nx_send(int s, const void *b, unsigned long n, int flags);
long nx_sendto(int s, const void *b, unsigned long n, int flags, const void *sa, unsigned salen);
long nx_sendmsg(int s, const void *msg, int flags);
long nx_recvmsg(int s, void *msg, int flags);
int nx_poll(void *fds, uint64_t n, int ms);                                             // pollfd {s32 fd; s16 events; s16 revents}
int nx_select(int nfds, uint64_t *r, uint64_t *w, uint64_t *e, const int64_t *tv);      // fd_set: 1024 bits; timeval {i64 s, i64 us}
int nx_getaddrinfo(const char *node, const char *service, const void *hints, void **res, int typed);   // typed: nn::socket::AddrInfo (address at +0x18)
void nx_freeaddrinfo(void *ai);
void *nx_gethostbyname(const char *name);                                               // a thread's own hostent, as the C library's
int nx_eventfd(uint64_t initval, int flags);                                            // nn::socket::EventFdFlags: 1 semaphore, 4 non-blocking
int nx_eventfd_read(int fd, uint64_t *v);
int nx_eventfd_write(int fd, uint64_t v);

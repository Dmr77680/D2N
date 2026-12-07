// D2N: nn::ssl for Nextendo (hle_nxssl.c), called by the ssl take-overs of hle_net.c when nx_on(). Results are nn::Result values (0: success)
#pragma once
#include <stdint.h>

uint32_t nxs_ctx_create(void *self);
uint32_t nxs_ctx_destroy(void *self);
uint32_t nxs_cn_create(void *self, void *ctx);
uint32_t nxs_cn_destroy(void *self);
uint32_t nxs_cn_set_socket(void *self, int s);
uint32_t nxs_cn_get_socket(void *self, int *out);
uint32_t nxs_cn_set_host(void *self, const char *h, unsigned n);
uint32_t nxs_cn_set_iomode(void *self, int m);
uint32_t nxs_cn_set_verify(void *self, int v);
uint32_t nxs_cn_ok(void *self);
uint32_t nxs_cn_id(void *self, uint64_t *out);
uint32_t nxs_cn_handshake(void *self);
long nxs_cn_read(void *self, void *b, unsigned n, int peek);   // count, 0 at the end, -1 with nxs_cn_last_error's result
long nxs_cn_write(void *self, const void *b, unsigned n);
int nxs_cn_pending(void *self);
uint32_t nxs_cn_poll(void *self, uint32_t *out, const uint32_t *in, unsigned ms);
uint32_t nxs_cn_last_error(void *self, uint32_t *out);
uint32_t nxs_cn_verify_error(void *self, uint32_t *out);

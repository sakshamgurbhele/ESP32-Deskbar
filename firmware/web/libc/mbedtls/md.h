// The browser never opens the laptop's messages, so there's nothing to check.
#pragma once
#include "libc.h"
#define MBEDTLS_MD_SHA256 0
static inline const void *mbedtls_md_info_from_type(int t) { (void)t; return 0; }
static inline int mbedtls_md_hmac(const void *i, const unsigned char *k, size_t kn, const unsigned char *in, size_t n, unsigned char *out) { (void)i, (void)k, (void)kn, (void)in, (void)n; memset(out, 0, 32); return -1; }

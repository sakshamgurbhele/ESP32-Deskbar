// On the Mac: the same HMAC from the system's own library.
#pragma once
#include <CommonCrypto/CommonHMAC.h>
typedef int mbedtls_md_info_t;
#define MBEDTLS_MD_SHA256 0
static inline const mbedtls_md_info_t *mbedtls_md_info_from_type(int t) { (void)t; return 0; }
static inline int mbedtls_md_hmac(const mbedtls_md_info_t *i, const unsigned char *k, size_t kn, const unsigned char *in, size_t n, unsigned char *out) { (void)i; CCHmac(kCCHmacAlgSHA256, k, kn, in, n, out); return 0; }

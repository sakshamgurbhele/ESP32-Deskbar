// On the Mac: the same fingerprint from the system's own library.
#pragma once
#include <CommonCrypto/CommonDigest.h>
static inline int mbedtls_sha256(const unsigned char *in, size_t n, unsigned char out[32], int is224) { (void)is224; CC_SHA256(in, (CC_LONG)n, out); return 0; }

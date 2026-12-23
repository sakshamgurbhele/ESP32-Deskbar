// Mac stand-ins for mbedTLS: reads and writes go to the test's pretend speaker (tests only)
#pragma once
#include <stddef.h>
typedef int mbedtls_ssl_context, mbedtls_ssl_config, mbedtls_ctr_drbg_context, mbedtls_entropy_context;
typedef struct { int fd; } mbedtls_net_context;
#define MBEDTLS_ERR_SSL_WANT_READ (-0x6900)
#define MBEDTLS_ERR_SSL_WANT_WRITE (-0x6880)
#define MBEDTLS_ERR_SSL_TIMEOUT (-0x6800)
#define MBEDTLS_NET_PROTO_TCP 0
#define MBEDTLS_SSL_IS_CLIENT 0
#define MBEDTLS_SSL_TRANSPORT_STREAM 0
#define MBEDTLS_SSL_PRESET_DEFAULT 0
#define MBEDTLS_SSL_VERIFY_NONE 0
int mbedtls_ssl_write(mbedtls_ssl_context *s, const unsigned char *b, size_t n);
int mbedtls_ssl_read(mbedtls_ssl_context *s, unsigned char *b, size_t n);
#define OK_(n) static inline int n(void *a, ...) { (void)a; return 0; }
OK_(mbedtls_net_init_) OK_(mbedtls_net_connect) OK_(mbedtls_ssl_setup) OK_(mbedtls_ssl_handshake) OK_(mbedtls_ctr_drbg_seed) OK_(mbedtls_ssl_config_defaults)
#define mbedtls_net_init(x) ((void)(x))
#define mbedtls_net_free(x) ((void)(x))
#define mbedtls_ssl_init(x) ((void)(x))
#define mbedtls_ssl_free(x) ((void)(x))
#define mbedtls_ssl_config_init(x) ((void)(x))
#define mbedtls_ctr_drbg_init(x) ((void)(x))
#define mbedtls_entropy_init(x) ((void)(x))
#define mbedtls_ssl_set_bio(...) ((void)0)
#define mbedtls_ssl_conf_authmode(...) ((void)0)
#define mbedtls_ssl_conf_rng(...) ((void)0)
#define mbedtls_ssl_conf_read_timeout(...) ((void)0)
#define mbedtls_entropy_func NULL

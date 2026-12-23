// The bar uses the unpacker in its ROM; on the Mac zlib does the same job (tests only)
#pragma once
#include <zlib.h>
typedef int tinfl_decompressor, tinfl_status;
#define TINFL_STATUS_DONE 0
#define TINFL_FLAG_PARSE_ZLIB_HEADER 1
#define TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF 4
#define tinfl_init(t) (*(t) = 0)
static inline int tinfl_decompress(int *t, const unsigned char *in, size_t *n, unsigned char *start, unsigned char *out, size_t *got, int f) {
    (void)t, (void)start, (void)f;
    uLongf g = *got;
    int r = uncompress(out, &g, in, *n);
    *got = g;
    return r == Z_OK ? 0 : -1;
}

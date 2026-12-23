// HTTPS downloads straight from the internet (no Mac in between).
#pragma once

// GET an https:// address into out (always 0-terminated). Certificates are
// checked against the built-in bundle. Returns the HTTP status, -1 when it
// couldn't connect, -2 for a bad address, -3 when the answer didn't fit.
int fetch_https(const char *url, char *out, int out_max, int *out_len);

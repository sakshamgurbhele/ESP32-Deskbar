// Cleans text from the internet for the bar's fonts: accents stay, emoji go.
#pragma once
#include <stdbool.h>
#include <stddef.h>

void text_clean(const char *in, char *out, size_t out_len);

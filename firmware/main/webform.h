// Small text helpers for the setup page (plain C, tested on the Mac by tests/).
#pragma once
#include <stdbool.h>
#include <stddef.h>

// HTML-escape in into out (Wi-Fi network names come from strangers). Returns the length.
int webform_escape(char *out, size_t n, const char *in);

// Value of key in an application/x-www-form-urlencoded body, decoded ("" if missing).
void webform_value(const char *body, const char *key, char *out, size_t n);

// A calendar address the bar can download (not Google's sharing or web page links).
bool webform_is_ical(const char *link);

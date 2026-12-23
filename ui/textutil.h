/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Bounded text into fixed buffers. Truncation is allowed (labels, names), but never inside a UTF-8 character.
 * Header-only, so the host tests that build single modules need no extra source. */
#ifndef TEXTUTIL_H
#define TEXTUTIL_H
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Drop a UTF-8 sequence cut short at the end of s (and a stray continuation byte there). */
static inline void text_utf8_trim(char *s) {
    size_t n = strlen(s), i = n;
    while (i > 0 && n - i < 4 && ((unsigned char)s[i-1] & 0xC0) == 0x80) i--;   /* over the continuation bytes */
    if (i == 0) return;
    unsigned char lead = (unsigned char)s[i-1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (need > 1 && n - (i-1) < need) s[i-1] = 0;
    else if (need == 1 && lead >= 0x80) s[i-1] = 0;   /* a stray continuation byte */
}

/* Copy src into dst (n bytes, always terminated); a cut lands on a character boundary. Returns strlen(dst). */
static inline size_t text_copy(char *dst, size_t n, const char *src) {
    if (!n) return 0;
    size_t len = strlen(src);
    if (len < n) {
        memcpy(dst, src, len + 1);
        return len;
    }
    memcpy(dst, src, n - 1);
    dst[n-1] = 0;
    text_utf8_trim(dst);
    return strlen(dst);
}

/* snprintf into dst, then drop a character the cut split. Returns what snprintf returned. */
static inline int text_format(char *dst, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static inline int text_format(char *dst, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(dst, n, fmt, ap);
    va_end(ap);
    if (n && r >= 0 && (size_t)r >= n) text_utf8_trim(dst);
    return r;
}

/* ASCII-lowercase copy of s into o (n bytes, always terminated). */
static inline void text_lower(char *o, size_t n, const char *s) {
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) o[i] = (s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i];
    o[i] = 0;
}

#endif

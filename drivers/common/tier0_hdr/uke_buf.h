// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 freestanding zero-CRT buffer utilities.
 * Explicit byte loops avoid hidden CRT memcpy/memset imports in boot/dump builds.
 */

#include "uke_types.h"

static inline void UkeBufZero(void *dst, uke_usize len)
{
    volatile uke_u8 *p = (volatile uke_u8 *)dst;
    uke_usize i;
    if (p == NULL) {
        return;
    }
    for (i = 0; i < len; ++i) {
        p[i] = 0U;
    }
}

static inline void UkeBufCopy(void *dst, const void *src, uke_usize len)
{
    uke_u8 *d = (uke_u8 *)dst;
    const uke_u8 *s = (const uke_u8 *)src;
    uke_usize i;
    if (d == NULL || s == NULL) {
        return;
    }
    for (i = 0; i < len; ++i) {
        d[i] = s[i];
    }
}

static inline uke_bool UkeAsciiEq(const char *a, const char *b)
{
    uke_usize i = 0;
    if (a == NULL || b == NULL) {
        return UKE_FALSE;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return UKE_FALSE;
        }
        ++i;
    }
    return (a[i] == '\0' && b[i] == '\0') ? UKE_TRUE : UKE_FALSE;
}

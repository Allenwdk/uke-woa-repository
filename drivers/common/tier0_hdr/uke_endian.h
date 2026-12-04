// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 freestanding unaligned endian load/store helpers.
 * Zero OS / WDK / CRT dependencies.
 */

#include "uke_types.h"

static inline uke_u16 UkeReadLe16(const uke_u8 *p)
{
    return (uke_u16)((uke_u16)p[0] | ((uke_u16)p[1] << 8));
}

static inline uke_u32 UkeReadLe32(const uke_u8 *p)
{
    return ((uke_u32)p[0]) |
           ((uke_u32)p[1] << 8) |
           ((uke_u32)p[2] << 16) |
           ((uke_u32)p[3] << 24);
}

static inline uke_u64 UkeReadLe64(const uke_u8 *p)
{
    return ((uke_u64)UkeReadLe32(p)) |
           (((uke_u64)UkeReadLe32(p + 4)) << 32);
}

static inline void UkeWriteLe16(uke_u8 *p, uke_u16 v)
{
    p[0] = (uke_u8)(v & 0xFFU);
    p[1] = (uke_u8)((v >> 8) & 0xFFU);
}

static inline void UkeWriteLe32(uke_u8 *p, uke_u32 v)
{
    p[0] = (uke_u8)(v & 0xFFU);
    p[1] = (uke_u8)((v >> 8) & 0xFFU);
    p[2] = (uke_u8)((v >> 16) & 0xFFU);
    p[3] = (uke_u8)((v >> 24) & 0xFFU);
}

static inline uke_u16 UkeReadBe16(const uke_u8 *p)
{
    return (uke_u16)(((uke_u16)p[0] << 8) | (uke_u16)p[1]);
}

static inline uke_u32 UkeReadBe32(const uke_u8 *p)
{
    return ((uke_u32)p[0] << 24) |
           ((uke_u32)p[1] << 16) |
           ((uke_u32)p[2] << 8) |
           ((uke_u32)p[3]);
}

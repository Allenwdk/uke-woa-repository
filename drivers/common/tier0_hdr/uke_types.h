// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 freestanding fixed-width primitive types & bit utilities.
 * Zero OS / WDK / CRT dependencies; safe at any IRQL including StorPort boot/dump.
 */

#if defined(_MSC_VER)
typedef unsigned __int8  uke_u8;
typedef unsigned __int16 uke_u16;
typedef unsigned __int32 uke_u32;
typedef unsigned __int64 uke_u64;

typedef __int8           uke_i8;
typedef __int16          uke_i16;
typedef __int32          uke_i32;
typedef __int64          uke_i64;

typedef unsigned __int64 uke_usize;
#else
#include <stdint.h>
#include <stddef.h>

typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;

typedef int8_t   uke_i8;
typedef int16_t  uke_i16;
typedef int32_t  uke_i32;
typedef int64_t  uke_i64;

typedef size_t   uke_usize;
#endif

#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif

typedef uke_u32 uke_bool;

#ifndef UKE_FALSE
#define UKE_FALSE 0U
#endif

#ifndef UKE_TRUE
#define UKE_TRUE  1U
#endif

#ifndef UKE_ARRAY_COUNT
#define UKE_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#endif

#ifndef UKE_BIT
#define UKE_BIT(n) (1U << (n))
#endif

#ifndef UKE_BIT64
#define UKE_BIT64(n) (1ULL << (n))
#endif

#ifndef UKE_MIN
#define UKE_MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif

#ifndef UKE_MAX
#define UKE_MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif

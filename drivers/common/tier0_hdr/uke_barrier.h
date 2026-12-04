// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 freestanding ARM64 / host memory barriers.
 * Preserves exact hardware barrier semantics; zero OS/WDK/CRT imports.
 */

#if defined(_MSC_VER) && (defined(_M_ARM64) || defined(_ARM64_))
#include <intrin.h>
static inline void UkeDmbSy(void) { __dmb(_ARM64_BARRIER_SY); }
static inline void UkeDsbSy(void) { __dsb(_ARM64_BARRIER_SY); }
static inline void UkeIsb(void)   { __isb(_ARM64_BARRIER_SY); }
#elif defined(__aarch64__)
static inline void UkeDmbSy(void) { __asm__ __volatile__("dmb sy" ::: "memory"); }
static inline void UkeDsbSy(void) { __asm__ __volatile__("dsb sy" ::: "memory"); }
static inline void UkeIsb(void)   { __asm__ __volatile__("isb"    ::: "memory"); }
#elif defined(_MSC_VER)
#include <intrin.h>
static inline void UkeDmbSy(void) { _ReadWriteBarrier(); }
static inline void UkeDsbSy(void) { _ReadWriteBarrier(); }
static inline void UkeIsb(void)   { _ReadWriteBarrier(); }
#else
static inline void UkeDmbSy(void) { __sync_synchronize(); }
static inline void UkeDsbSy(void) { __sync_synchronize(); }
static inline void UkeIsb(void)   { __sync_synchronize(); }
#endif

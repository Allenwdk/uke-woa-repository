/* SPDX-License-Identifier: MIT */
/*
 * uke_gpu_platform.h - Unified platform abstraction for uke-gpu core modules.
 *
 * Consolidates basic integer/status types, status codes, memory zeroing, and
 * lock primitives shared by context, smmu, va, and wddm/{alloc,fault,sched}
 * across both host unit tests and ARM64 Windows kernel builds.
 */
#ifndef UKE_GPU_PLATFORM_H
#define UKE_GPU_PLATFORM_H

#if defined(UKE_GPU_HOST_TEST) || defined(UKE_SMMU_HOST_TEST) || \
    defined(UKE_VA_HOST_TEST) || defined(UKE_CONTEXT_HOST_TEST) || \
    defined(UKE_ALLOC_HOST_TEST) || defined(UKE_FAULT_HOST_TEST) || \
    defined(UKE_SCHED_HOST_TEST)
#define UKE_GPU_PLATFORM_HOST 1
#endif

#ifdef UKE_GPU_PLATFORM_HOST

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef UKE_PLATFORM_BASIC_TYPES
#define UKE_PLATFORM_BASIC_TYPES
typedef uint64_t uke_u64;
typedef uint32_t uke_u32;
typedef int32_t  uke_status;
typedef uint8_t  uke_u8;
#endif /* UKE_PLATFORM_BASIC_TYPES */

#define UKE_STATUS_SUCCESS                ((uke_status)0)
#define UKE_STATUS_UNSUCCESSFUL           ((uke_status)0xC0000001)
#define UKE_STATUS_NOT_IMPLEMENTED        ((uke_status)0xC0000002)
#define UKE_STATUS_INVALID_PARAMETER      ((uke_status)0xC000000D)
#define UKE_STATUS_CONFLICTING_ADDRESSES  ((uke_status)0xC0000018)
#define UKE_STATUS_BUFFER_TOO_SMALL       ((uke_status)0xC0000023)
#define UKE_STATUS_INSUFFICIENT_RESOURCES ((uke_status)0xC000009A)
#define UKE_STATUS_TIMEOUT                ((uke_status)0xC00000B5)
#define UKE_STATUS_NOT_SUPPORTED          ((uke_status)0xC00000BB)
#define UKE_STATUS_NOT_MAPPED             ((uke_status)0xC0000142)
#define UKE_STATUS_INVALID_STATE          ((uke_status)0xC0000184)
#define UKE_STATUS_HARDWARE_FAULT         ((uke_status)0xC0000185)
#define UKE_STATUS_NOT_FOUND              ((uke_status)0xC0000225)

#define UKE_ZERO(p, s) memset((p), 0, (s))

typedef int UKE_GPU_LOCK;
typedef int UKE_GPU_LOCK_IRQL;
#define UKE_GPU_LOCK_INIT(l)          do { *(l) = 0; } while (0)
#define UKE_GPU_LOCK_ACQUIRE(l, irql) do { *(irql) = 0; (void)(l); } while (0)
#define UKE_GPU_LOCK_RELEASE(l, irql) do { (void)(l); (void)(irql); } while (0)

#else /* Windows kernel build */

#include <ntddk.h>

#ifndef UKE_PLATFORM_BASIC_TYPES
#define UKE_PLATFORM_BASIC_TYPES
typedef ULONG64 uke_u64;
typedef ULONG   uke_u32;
typedef LONG64  uke_status;
typedef UCHAR   uke_u8;
#endif /* UKE_PLATFORM_BASIC_TYPES */

#define UKE_STATUS_SUCCESS                ((uke_status)STATUS_SUCCESS)
#define UKE_STATUS_UNSUCCESSFUL           ((uke_status)STATUS_UNSUCCESSFUL)
#define UKE_STATUS_NOT_IMPLEMENTED        ((uke_status)STATUS_NOT_IMPLEMENTED)
#define UKE_STATUS_INVALID_PARAMETER      ((uke_status)STATUS_INVALID_PARAMETER)
#define UKE_STATUS_CONFLICTING_ADDRESSES  ((uke_status)STATUS_CONFLICTING_ADDRESSES)
#define UKE_STATUS_BUFFER_TOO_SMALL       ((uke_status)STATUS_BUFFER_TOO_SMALL)
#define UKE_STATUS_INSUFFICIENT_RESOURCES ((uke_status)STATUS_INSUFFICIENT_RESOURCES)
#define UKE_STATUS_TIMEOUT                ((uke_status)STATUS_IO_TIMEOUT)
#define UKE_STATUS_NOT_SUPPORTED          ((uke_status)STATUS_NOT_SUPPORTED)
#define UKE_STATUS_NOT_MAPPED             ((uke_status)STATUS_NOT_FOUND)
#define UKE_STATUS_INVALID_STATE          ((uke_status)STATUS_INVALID_DEVICE_STATE)
#define UKE_STATUS_HARDWARE_FAULT         ((uke_status)STATUS_DEVICE_HARDWARE_ERROR)
#define UKE_STATUS_NOT_FOUND              ((uke_status)STATUS_NOT_FOUND)

#define UKE_ZERO(p, s) RtlZeroMemory((p), (s))

typedef KSPIN_LOCK UKE_GPU_LOCK;
typedef KIRQL      UKE_GPU_LOCK_IRQL;
#define UKE_GPU_LOCK_INIT(l)          KeInitializeSpinLock(l)
#define UKE_GPU_LOCK_ACQUIRE(l, irql) KeAcquireSpinLock((l), (irql))
#define UKE_GPU_LOCK_RELEASE(l, irql) KeReleaseSpinLock((l), *(irql))

#endif /* UKE_GPU_PLATFORM_HOST */

#endif /* UKE_GPU_PLATFORM_H */

/* SPDX-License-Identifier: MIT */
/*
 * uke_wpss_qmi_internal.h - Internal shared helpers across GLink/QRTR/QMI layers.
 */
#ifndef UKE_WPSS_QMI_INTERNAL_H
#define UKE_WPSS_QMI_INTERNAL_H

#include "uke_wpss_qmi.h"

static __inline void UkeQmiZeroMem(void *ptr, UINT32 size)
{
    UINT8 *p = (UINT8 *)ptr;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        p[i] = 0U;
    }
}

static __inline void UkeQmiCopyMem(void *dst, const void *src, UINT32 size)
{
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        d[i] = s[i];
    }
}

static __inline UINT32 UkeQmiStrLen(const char *s, UINT32 maxLen)
{
    UINT32 n = 0U;
    if (s == 0) {
        return 0U;
    }
    while (n < maxLen && s[n] != '\0') {
        n++;
    }
    return n;
}

static __inline UINT16 UkeRdLe16(const UINT8 *p)
{
    return (UINT16)((UINT16)p[0] | ((UINT16)p[1] << 8U));
}

static __inline UINT32 UkeRdLe32(const UINT8 *p)
{
    return ((UINT32)p[0]) |
           (((UINT32)p[1]) << 8U) |
           (((UINT32)p[2]) << 16U) |
           (((UINT32)p[3]) << 24U);
}

static __inline UINT64 UkeRdLe64(const UINT8 *p)
{
    return ((UINT64)UkeRdLe32(p)) | (((UINT64)UkeRdLe32(p + 4U)) << 32U);
}

static __inline void UkeWrLe16(UINT8 *p, UINT16 v)
{
    p[0] = (UINT8)(v & 0xFFU);
    p[1] = (UINT8)((v >> 8U) & 0xFFU);
}

static __inline void UkeWrLe32(UINT8 *p, UINT32 v)
{
    p[0] = (UINT8)(v & 0xFFU);
    p[1] = (UINT8)((v >> 8U) & 0xFFU);
    p[2] = (UINT8)((v >> 16U) & 0xFFU);
    p[3] = (UINT8)((v >> 24U) & 0xFFU);
}

static __inline void UkeWrLe64(UINT8 *p, UINT64 v)
{
    UkeWrLe32(p, (UINT32)(v & 0xFFFFFFFFULL));
    UkeWrLe32(p + 4U, (UINT32)((v >> 32U) & 0xFFFFFFFFULL));
}

static __inline UINT64 UkeGlinkNowUs(const UKE_GLINK_CTX *glink, UINT64 fallbackUs)
{
    if (glink != 0 && glink->Ops.GetTimeUs != 0) {
        return glink->Ops.GetTimeUs(glink->Ops.UserCtx);
    }
    return fallbackUs;
}

static __inline void UkeGlinkDelayStep(const UKE_GLINK_CTX *glink, UINT32 stepUs, UINT64 *fallbackUs)
{
    if (glink != 0 && glink->Ops.DelayUs != 0) {
        glink->Ops.DelayUs(glink->Ops.UserCtx, stepUs);
    }
    if (fallbackUs != 0) {
        *fallbackUs += (UINT64)stepUs;
    }
}

/* Internal GLink primitives shared with QRTR layer (uke_wpss_glink.c). */
UINT32 UkeGlinkTxWrite(
    UKE_GLINK_CTX *glink,
    const UINT8 *hdr,
    UINT32 hdrLen,
    const UINT8 *data,
    UINT32 dataLen);

UKE_GLINK_REMOTE_INTENT *UkeGlinkAcquireRemoteIntent(UKE_GLINK_CTX *glink, UINT32 minSize);

#endif /* UKE_WPSS_QMI_INTERNAL_H */

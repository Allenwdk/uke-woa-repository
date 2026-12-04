; SPDX-License-Identifier: MIT
;
; uke_wpss_smc.asm
; ARM64 SMCCC v1.1+ SMC invoker & D-cache PoC clean+invalidate helper
; for Xiaomi Pad 7 (SM7675 / xiaomi-uke)
; Backed by Pad 7 qcom-scm.ko::__scm_smc_call (0x810c..0x8124) and
; PILDxe.efi / ScmDxeCompat.efi cache maintenance (Spec 01 Sec 3.2 & 3.3).
;
; Prototypes:
;   VOID UkeArmSmcccSmc(
;       UINT64 X0,          ; x0 = function ID (0x4200xxxx SMC64 or 0x0200xxxx SMC32)
;       UINT64 X1,          ; x1 = param_id
;       UINT64 X2,          ; x2 = arg0
;       UINT64 X3,          ; x3 = arg1
;       UINT64 X4,          ; x4 = arg2
;       UINT64 X5,          ; x5 = arg3
;       UKE_SMC_RESULT *Out ; x6 = output struct (R0, R1, R2, R3, Retries, Reserved)
;   );
;
;   VOID UkeArmDcCivacRange(
;       PVOID  Va,          ; x0 = virtual start address
;       SIZE_T Len          ; x1 = byte length
;   );
;

    AREA |.text|, CODE, READONLY, ALIGN=4

    EXPORT UkeArmSmcccSmc
    EXPORT UkeArmDcCivacRange

UkeArmSmcccSmc PROC
    stp     x29, x30, [sp, #-64]!
    mov     x29, sp
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    str     x25, [sp, #-16]!

    ; Preserve Out pointer, retry counter, and original x1..x5 (NEVER touch x18!)
    mov     x19, x6
    mov     x21, x1
    mov     x22, x2
    mov     x23, x3
    mov     x24, x4
    mov     x25, x5
    mov     x6, xzr
    mov     x7, xzr
    mov     w20, #0

    dsb     sy
    isb

UkeSmcRetryLoop
    smc     #0
    ; Spec 01 Sec 3.2 / qcom-scm.ko:0x8110:
    ; Resume ONLY on (INT64)x0 == 1 (QCOM_SCM_INTERRUPTED), preserving x6 session_id.
    cmp     x0, #1
    bne     UkeSmcDone
    cmp     w20, #1, lsl #12
    bhs     UkeSmcDone
    add     w20, w20, #1
    ; Keep x0 (== 1) and x6 (session_id returned by TZ); restore x1..x5, clear x7.
    mov     x1, x21
    mov     x2, x22
    mov     x3, x23
    mov     x4, x24
    mov     x5, x25
    mov     x7, xzr
    b       UkeSmcRetryLoop

UkeSmcDone
    cbz     x19, UkeSmcEpilogue
    stp     x0, x1, [x19, #0]
    stp     x2, x3, [x19, #16]
    str     w20, [x19, #32]
    str     wzr, [x19, #36]

UkeSmcEpilogue
    ldr     x25, [sp], #16
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret
    ENDP

UkeArmDcCivacRange PROC
    cbz     x0, UkeDcDone
    cbz     x1, UkeDcDone

    ; Read CTR_EL0.DminLine (bits [19:16]): line_bytes = 4 << DminLine
    mrs     x2, CTR_EL0
    ubfx    x2, x2, #16, #4
    mov     x3, #4
    lsl     x2, x3, x2
    sub     x3, x2, #1

    ; Compute end = Va + Len (guard against unsigned overflow)
    adds    x1, x0, x1
    bcs     UkeDcDone

    ; Align start down to D-cache line boundary
    bic     x0, x0, x3

UkeDcLoop
    dc      civac, x0
    add     x0, x0, x2
    cmp     x0, x1
    blo     UkeDcLoop

UkeDcDone
    dsb     sy
    isb
    ret
    ENDP

    END

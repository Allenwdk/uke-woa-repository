/* SPDX-License-Identifier: MIT */
#pragma once

/*
 * uke_bridge_core.h - pure resident-mode state machine, error classification,
 * reconnect backoff, and single-instance lock policy for UkePenBridge.
 *
 * Kept header-contained so UkePenBridge.c stays a single translation unit
 * (compatible with drivers/uke-pen/build.py) while uke_bridge_host_test.c
 * tests the exact same production logic on x64.
 */

#include <windows.h>
#include <stdint.h>
#include "uke_pen_abi.h"

#define UKE_BRIDGE_DEFAULT_MUTEX_NAME L"Local\\UkePenBridgeResident"

/* Resident poll & reconnect backoff timings (ms). */
#define UKE_BRIDGE_RESCAN_IDLE_MS     2000U
#define UKE_BRIDGE_BACKOFF_INIT_MS    500U
#define UKE_BRIDGE_BACKOFF_MAX_MS     2000U
#define UKE_BRIDGE_WAIT_SLICE_MS      100U

#define UKE_PEN_VID                  0x0022U
#define UKE_PEN_PID_FOCUS            0x4D80U
#define UKE_PEN_PID_FOCUS_PRO        0x5081U

typedef enum {
    KIND_UNKNOWN = 0,
    KIND_TOUCH,
    KIND_BLE_PRESSURE,
    KIND_BLE_MOTION = 4,
    KIND_BLE_OTHER
} READER_KIND;

static __inline READER_KIND UkeBridgeClassifyHid(USHORT vid, USHORT pid, USHORT page,
                                                USHORT usage, USHORT inputLen)
{
    if (page == 0x0DU && usage == 0x04U) {
        return KIND_TOUCH;
    }
    if (vid != UKE_PEN_VID ||
        (pid != UKE_PEN_PID_FOCUS && pid != UKE_PEN_PID_FOCUS_PRO)) {
        return KIND_UNKNOWN;
    }
    if (page == 0x07U && usage == 0x57U &&
        inputLen == UKE_PEN_BLE_BODY_LEN_PRESSURE + 1U) {
        return KIND_BLE_PRESSURE;
    }
    if (pid == UKE_PEN_PID_FOCUS_PRO && page == 0x20U && usage == 0x20U &&
        inputLen == UKE_PEN_BLE_BODY_LEN_MOTION + 1U) {
        return KIND_BLE_MOTION;
    }
    return KIND_BLE_OTHER;
}

static __inline BOOL UkeBridgeMatchesBleReport(READER_KIND reader, UCHAR id, DWORD bytes)
{
    return (reader == KIND_BLE_PRESSURE && id == UKE_PEN_BLE_ID_PRESSURE &&
            bytes == UKE_PEN_BLE_BODY_LEN_PRESSURE + 1U) ||
           (reader == KIND_BLE_MOTION && id == UKE_PEN_BLE_ID_MOTION &&
            bytes == UKE_PEN_BLE_BODY_LEN_MOTION + 1U);
}

typedef enum {
    UKE_BRIDGE_READ_OK = 0,
    UKE_BRIDGE_READ_PENDING,
    UKE_BRIDGE_READ_DISCONNECT
} UKE_BRIDGE_READ_ACTION;

typedef enum {
    UKE_BRIDGE_INSTANCE_ACQUIRED = 0,
    UKE_BRIDGE_INSTANCE_ALREADY_RUNNING,
    UKE_BRIDGE_INSTANCE_ERROR
} UKE_BRIDGE_INSTANCE_STATUS;

typedef struct {
    ULONGLONG earliestScanMs;
    ULONGLONG nextPollMs;
    ULONG backoffMs;
    ULONG consecutiveFailures;
} UKE_BRIDGE_BACKOFF;

typedef struct {
    BOOL driverOpen;
    BOOL linkUp;
    BOOL disconnectPending;
    UCHAR lastModel;
    ULONG connectSubmits;
    ULONG disconnectSubmits;
    ULONG bleSubmits;
    ULONG driverReopens;
    ULONG driverLosses;
} UKE_BRIDGE_LINK_TRACKER;

static __inline void UkeBridgeBackoffInit(UKE_BRIDGE_BACKOFF *b, ULONGLONG nowMs)
{
    if (b == NULL) {
        return;
    }
    b->earliestScanMs = nowMs;
    b->nextPollMs = nowMs;
    b->backoffMs = UKE_BRIDGE_BACKOFF_INIT_MS;
    b->consecutiveFailures = 0U;
}

static __inline void UkeBridgeBackoffReset(UKE_BRIDGE_BACKOFF *b)
{
    if (b == NULL) {
        return;
    }
    b->backoffMs = UKE_BRIDGE_BACKOFF_INIT_MS;
    b->consecutiveFailures = 0U;
}

/* Called whenever a HID reader fails (sleep/disconnect/EOF/fatal read error).
 * Advances earliestScanMs with exponential backoff (500 -> 1000 -> 2000 ms)
 * so a flapping or dying BLE HID node cannot trigger a 100% CPU rescan spin. */
static __inline void UkeBridgeBackoffOnFailure(UKE_BRIDGE_BACKOFF *b, ULONGLONG nowMs)
{
    ULONG delay;
    if (b == NULL) {
        return;
    }
    delay = b->backoffMs;
    if (delay < UKE_BRIDGE_BACKOFF_INIT_MS) {
        delay = UKE_BRIDGE_BACKOFF_INIT_MS;
    }
    if (delay > UKE_BRIDGE_BACKOFF_MAX_MS) {
        delay = UKE_BRIDGE_BACKOFF_MAX_MS;
    }
    b->earliestScanMs = nowMs + (ULONGLONG)delay;
    b->nextPollMs = b->earliestScanMs;
    b->consecutiveFailures++;
    if (b->backoffMs < UKE_BRIDGE_BACKOFF_MAX_MS) {
        ULONG doubled = b->backoffMs * 2U;
        b->backoffMs = (doubled > UKE_BRIDGE_BACKOFF_MAX_MS)
                           ? UKE_BRIDGE_BACKOFF_MAX_MS
                           : doubled;
    }
}

static __inline void UkeBridgeBackoffScheduleNextPoll(UKE_BRIDGE_BACKOFF *b, ULONGLONG nowMs)
{
    ULONGLONG nextPoll;
    if (b == NULL) {
        return;
    }
    nextPoll = nowMs + (ULONGLONG)UKE_BRIDGE_RESCAN_IDLE_MS;
    if (nextPoll < b->earliestScanMs) {
        nextPoll = b->earliestScanMs;
    }
    b->nextPollMs = nextPoll;
}

static __inline BOOL UkeBridgeBackoffCanScan(
    const UKE_BRIDGE_BACKOFF *b,
    ULONGLONG nowMs,
    BOOL eventTriggered)
{
    if (b == NULL) {
        return TRUE;
    }
    if (nowMs < b->earliestScanMs) {
        return FALSE;
    }
    if (eventTriggered) {
        return TRUE;
    }
    return nowMs >= b->nextPollMs;
}

/* Compute an idle wait timeout in ms that never spins (always >= 10 ms when
 * waiting for a future timer) and wakes promptly for the next scheduled scan
 * or session deadline. */
static __inline DWORD UkeBridgeComputeWaitMs(
    const UKE_BRIDGE_BACKOFF *b,
    ULONGLONG nowMs,
    ULONGLONG endMs,
    BOOL hasActiveReaders,
    BOOL eventPending)
{
    ULONGLONG targetMs;
    ULONGLONG delta;
    DWORD capMs = hasActiveReaders ? UKE_BRIDGE_WAIT_SLICE_MS : UKE_BRIDGE_RESCAN_IDLE_MS;

    if (b == NULL) {
        return capMs;
    }
    targetMs = eventPending ? b->earliestScanMs : b->nextPollMs;
    if (targetMs < b->earliestScanMs) {
        targetMs = b->earliestScanMs;
    }
    if (endMs != 0ULL && endMs < targetMs) {
        targetMs = endMs;
    }
    if (targetMs <= nowMs) {
        return 10U;
    }
    delta = targetMs - nowMs;
    if (delta > (ULONGLONG)capMs) {
        delta = (ULONGLONG)capMs;
    }
    if (delta < 10ULL) {
        delta = 10ULL;
    }
    return (DWORD)delta;
}

/* Classify a HID overlapped read completion error.
 * Only ERROR_IO_INCOMPLETE means the read is still pending.
 * Every device-gone / sleep / abort / generic failure error triggers a clean
 * disconnect + handle close so pressure never sticks and PnP teardown is
 * never blocked by a stale handle. */
static __inline UKE_BRIDGE_READ_ACTION UkeBridgeClassifyReadError(DWORD err)
{
    if (err == ERROR_SUCCESS) {
        return UKE_BRIDGE_READ_OK;
    }
    if (err == ERROR_IO_INCOMPLETE || err == ERROR_IO_PENDING) {
        return UKE_BRIDGE_READ_PENDING;
    }
    return UKE_BRIDGE_READ_DISCONNECT;
}

/* Returns TRUE when a DeviceIoControl error on \\.\UkePen indicates the
 * driver handle is stale or the driver restarted and must be reopened. */
static __inline BOOL UkeBridgeIsDriverFatalError(DWORD err)
{
    switch (err) {
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_GEN_FAILURE:
    case ERROR_INVALID_HANDLE:
    case ERROR_OPERATION_ABORTED:
    case ERROR_NO_SUCH_DEVICE:
    case ERROR_FILE_NOT_FOUND:
    case ERROR_BAD_COMMAND:
    case ERROR_NOT_READY:
    case ERROR_PIPE_NOT_CONNECTED:
    case ERROR_BROKEN_PIPE:
        return TRUE;
    default:
        return FALSE;
    }
}

/* Acquire a single-instance named mutex.  Treats both ERROR_ALREADY_EXISTS and
 * ERROR_ACCESS_DENIED (when an elevated instance owns the same session mutex)
 * as ALREADY_RUNNING so duplicate launches exit gracefully without fighting
 * over COL03. */
static __inline UKE_BRIDGE_INSTANCE_STATUS UkeBridgeAcquireSingleInstance(
    const WCHAR *mutexName,
    HANDLE *outHandle,
    DWORD *outErr)
{
    HANDLE h;
    DWORD err;

    if (outHandle != NULL) {
        *outHandle = NULL;
    }
    if (outErr != NULL) {
        *outErr = ERROR_SUCCESS;
    }
    if (mutexName == NULL || mutexName[0] == L'\0') {
        mutexName = UKE_BRIDGE_DEFAULT_MUTEX_NAME;
    }

    SetLastError(ERROR_SUCCESS);
    h = CreateMutexW(NULL, FALSE, mutexName);
    err = GetLastError();
    if (outErr != NULL) {
        *outErr = err;
    }
    if (h == NULL) {
        if (err == ERROR_ACCESS_DENIED) {
            return UKE_BRIDGE_INSTANCE_ALREADY_RUNNING;
        }
        return UKE_BRIDGE_INSTANCE_ERROR;
    }
    if (err == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        return UKE_BRIDGE_INSTANCE_ALREADY_RUNNING;
    }
    if (outHandle != NULL) {
        *outHandle = h;
    }
    return UKE_BRIDGE_INSTANCE_ACQUIRED;
}

static __inline void UkeBridgeReleaseSingleInstance(HANDLE *handle)
{
    if (handle != NULL && *handle != NULL) {
        CloseHandle(*handle);
        *handle = NULL;
    }
}

/* Pure link-state transition helper used by both UkePenBridge.c and unit tests.
 * Ensures:
 *  - If the driver handle was lost or reopened, linkUp resets so the newly
 *    opened driver always receives SubmitConnected(1, model) when a BLE reader
 *    is active.
 *  - If a BLE reader disappears/disconnects while linkUp==TRUE, the caller is
 *    instructed to send UKE_PEN_SUBMIT_DISCONNECT immediately.
 *  - linkUp only becomes TRUE when SubmitConnected actually succeeded. */
typedef BOOL (*UKE_BRIDGE_SUBMIT_CONNECTED_FN)(void *ctx, UCHAR connected, UCHAR penModel);
typedef BOOL (*UKE_BRIDGE_SUBMIT_DISCONNECT_FN)(void *ctx);

static __inline BOOL UkeBridgeSyncLink(
    UKE_BRIDGE_LINK_TRACKER *trk,
    BOOL blePresent,
    UCHAR penModel,
    UKE_BRIDGE_SUBMIT_CONNECTED_FN submitConnected,
    UKE_BRIDGE_SUBMIT_DISCONNECT_FN submitDisconnect,
    void *ctx,
    BOOL *outStateChanged)
{
    if (outStateChanged != NULL) {
        *outStateChanged = FALSE;
    }
    if (trk == NULL) {
        return FALSE;
    }
    if (!trk->driverOpen) {
        /* Driver is not currently open: never claim the driver knows we are up. */
        trk->linkUp = FALSE;
        return FALSE;
    }
    if (trk->disconnectPending || (!blePresent && trk->linkUp)) {
        trk->disconnectPending = TRUE;
        trk->linkUp = FALSE;
        trk->lastModel = UKE_PEN_MODEL_DEFAULT;
        if (submitDisconnect == NULL || !submitDisconnect(ctx)) {
            return FALSE;
        }
        trk->disconnectPending = FALSE;
        trk->disconnectSubmits++;
        if (outStateChanged != NULL) {
            *outStateChanged = TRUE;
        }
        if (!blePresent) return TRUE;
    }
    if (blePresent == trk->linkUp) {
        if (blePresent && penModel != trk->lastModel && submitConnected != NULL) {
            if (submitConnected(ctx, 1U, penModel)) {
                trk->lastModel = penModel;
                trk->connectSubmits++;
                if (outStateChanged != NULL) {
                    *outStateChanged = TRUE;
                }
                return TRUE;
            }
        }
        return FALSE;
    }
    if (submitConnected == NULL || !submitConnected(ctx, 1U, penModel)) return FALSE;
    trk->linkUp = TRUE;
    trk->lastModel = penModel;
    trk->connectSubmits++;
    if (outStateChanged != NULL) {
        *outStateChanged = TRUE;
    }
    return TRUE;
}

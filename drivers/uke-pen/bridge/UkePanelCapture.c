/* SPDX-License-Identifier: MIT */
/* Capture cached panel frames. An explicit flag enables one timed M80p trial. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../uke-touch-hid/src/uke_touch_pen_abi.h"

typedef struct PANEL_CAPTURE {
    UKE_PEN_FRAME Frame;
    BYTE Raw[UKE_TOUCH_PEN_RAW_FRAME_SIZE];
} PANEL_CAPTURE;
C_ASSERT(sizeof(PANEL_CAPTURE) == UKE_TOUCH_PEN_CAPTURE_SIZE);

static HANDLE OpenPanel(BOOL trial)
{
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVINTERFACE_UKE_TOUCH_PEN, NULL, NULL,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    SP_DEVICE_INTERFACE_DATA first = { sizeof(SP_DEVICE_INTERFACE_DATA) };
    SP_DEVICE_INTERFACE_DATA extra = { sizeof(SP_DEVICE_INTERFACE_DATA) };
    PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail = NULL;
    DWORD size = 0, error = ERROR_SUCCESS;
    HANDLE panel = INVALID_HANDLE_VALUE;
    if (set == INVALID_HANDLE_VALUE) return panel;
    if (!SetupDiEnumDeviceInterfaces(set, NULL, &GUID_DEVINTERFACE_UKE_TOUCH_PEN, 0, &first)) {
        error = GetLastError();
        goto done;
    }
    if (SetupDiEnumDeviceInterfaces(set, NULL, &GUID_DEVINTERFACE_UKE_TOUCH_PEN, 1, &extra)) {
        error = ERROR_DUP_NAME;
        goto done;
    }
    if (GetLastError() != ERROR_NO_MORE_ITEMS) { error = GetLastError(); goto done; }
    SetupDiGetDeviceInterfaceDetailW(set, &first, NULL, 0, &size, NULL);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < sizeof(*detail)) {
        error = ERROR_INVALID_DATA;
        goto done;
    }
    detail = calloc(1, size);
    if (!detail) { error = ERROR_OUTOFMEMORY; goto done; }
    detail->cbSize = sizeof(*detail);
    if (!SetupDiGetDeviceInterfaceDetailW(set, &first, detail, size, NULL, NULL)) {
        error = GetLastError();
        goto done;
    }
    panel = CreateFileW(detail->DevicePath, GENERIC_READ | (trial ? GENERIC_WRITE : 0), FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, OPEN_EXISTING, 0, NULL);
    if (panel == INVALID_HANDLE_VALUE) error = GetLastError();
done:
    free(detail);
    SetupDiDestroyDeviceInfoList(set);
    SetLastError(error);
    return panel;
}

static BOOL GetInfo(HANDLE panel, UKE_PEN_INFO *info)
{
    DWORD bytes = 0;
    if (!DeviceIoControl(panel, IOCTL_UKE_TOUCH_GET_PEN_INFO, NULL, 0,
                         info, sizeof(*info), &bytes, NULL)) return FALSE;
    if (bytes != sizeof(*info) || info->Size != sizeof(*info) ||
        info->Version != UKE_TOUCH_PEN_ABI_VERSION ||
        info->FrameRecordSize != sizeof(UKE_PEN_FRAME) ||
        info->CaptureSize != sizeof(PANEL_CAPTURE)) {
        SetLastError(ERROR_REVISION_MISMATCH);
        return FALSE;
    }
    return TRUE;
}

int wmain(int argc, wchar_t **argv)
{
    HANDLE panel, file;
    WCHAR *end = NULL;
    unsigned long seconds;
    UKE_PEN_INFO info = {0};
    PANEL_CAPTURE capture;
    ULONGLONG deadline;
    ULONG last, frames = 0, touch = 0, hand = 0, posture = 0;
    DWORD received, written, error = ERROR_SUCCESS;
    DWORD trialIoctl = 0;
    if (argc == 4 && wcscmp(argv[3], L"--trial-m80p") == 0) {
        trialIoctl = IOCTL_UKE_TOUCH_TRIAL_M80P;
    } else if (argc == 4 && wcscmp(argv[3], L"--trial-p81c") == 0) {
        trialIoctl = IOCTL_UKE_TOUCH_TRIAL_P81C;
    }
    if (argc != 3 && trialIoctl == 0) {
        fprintf(stderr, "Usage: UkePanelCapture NEW_OUTPUT.bin SECONDS(1..60) [--trial-m80p | --trial-p81c]\n");
        return 2;
    }
    seconds = wcstoul(argv[2], &end, 10);
    if (seconds < 1 || seconds > 60 || !end || *end) {
        fprintf(stderr, "Usage: UkePanelCapture NEW_OUTPUT.bin SECONDS(1..60) [--trial-m80p | --trial-p81c]\n");
        return 2;
    }
    panel = OpenPanel(trialIoctl != 0);
    if (panel == INVALID_HANDLE_VALUE || !GetInfo(panel, &info)) {
        fprintf(stderr, "open/get-info error=%lu\n", GetLastError());
        if (panel != INVALID_HANDLE_VALUE) CloseHandle(panel);
        return 3;
    }
    file = CreateFileW(argv[1], GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "output error=%lu\n", GetLastError());
        CloseHandle(panel);
        return 4;
    }
    if (trialIoctl && !DeviceIoControl(panel, trialIoctl, NULL, 0, NULL, 0, &received, NULL)) {
        fprintf(stderr, "trial failed error=%lu\n", GetLastError());
        CloseHandle(file);
        CloseHandle(panel);
        return 6;
    }
    last = info.Sequence;
    printf("initial_sequence=%u pen_enable=%u switch=%u published_hand=%u\n",
           info.Sequence, info.PenEnable, info.PenSwitchState, info.HandFrames);
    deadline = GetTickCount64() + seconds * 1000ull;
    do {
        if (!DeviceIoControl(panel, IOCTL_UKE_TOUCH_GET_PEN_FRAME, NULL, 0,
                             &capture, sizeof(capture), &received, NULL)) {
            error = GetLastError();
            if (error != ERROR_NOT_READY) break;
            error = ERROR_SUCCESS;
        } else if (received != sizeof(capture) || capture.Frame.Size != sizeof(capture.Frame) ||
                   capture.Frame.Version != UKE_TOUCH_PEN_ABI_VERSION) {
            error = ERROR_INVALID_DATA;
            break;
        } else if (capture.Frame.Sequence != last && (capture.Frame.Flags & UKE_PEN_FRAME_FLAG_VALID)) {
            BYTE subtype = capture.Raw[UKE_TOUCH_PEN_FRAME_SUBTYPE_OFFSET];
            if (!WriteFile(file, &capture, sizeof(capture), &written, NULL)) { error = GetLastError(); break; }
            if (written != sizeof(capture)) { error = ERROR_WRITE_FAULT; break; }
            last = capture.Frame.Sequence;
            ++frames;
            touch += (subtype == UKE_TOUCH_PEN_SUBTYPE_TOUCH);
            hand += (subtype == UKE_TOUCH_PEN_SUBTYPE_HAND);
            posture += (subtype == UKE_TOUCH_PEN_SUBTYPE_POSTURE);
        }
        Sleep(5);
    } while (GetTickCount64() < deadline);
    if (!FlushFileBuffers(file) && !error) error = GetLastError();
    CloseHandle(file);
    CloseHandle(panel);
    printf("records=%lu touch=%lu hand=%lu posture=%lu other=%lu last_sequence=%lu error=%lu\n",
           frames, touch, hand, posture, frames-touch-hand-posture, last, error);
    if (error) return 4;
    return frames ? 0 : 5;
}

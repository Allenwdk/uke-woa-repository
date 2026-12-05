/* SPDX-License-Identifier: MIT */
/*
 * UkeCameraMfProbe.c - Minimal Windows Media Foundation / FrameServer live verifier
 * for Xiaomi Pad 7 AVStream Dual-Camera driver (uke_camera 2.0.0.1).
 *
 * Enumerates KSCATEGORY_VIDEO_CAMERA devices via MFEnumDeviceSources, opens each
 * camera through IMFSourceReader, captures live NV12 frames, and reports media
 * type, measured cadence and luma statistics. It does not save images.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void PrintHr(const char *step, HRESULT hr)
{
    printf("  [ERR] %s failed: hr=0x%08lX\n", step, (unsigned long)hr);
}

typedef struct {
    HANDLE Finished;
    DWORD TimeoutMs;
} CAPTURE_WATCHDOG;

static DWORD WINAPI WatchCapture(void *parameter)
{
    const CAPTURE_WATCHDOG *watchdog = (const CAPTURE_WATCHDOG *)parameter;
    if (WaitForSingleObject(watchdog->Finished, watchdog->TimeoutMs) == WAIT_TIMEOUT) {
        fputs("MF_PROBE_STATUS=FAIL (Media Foundation capture did not return before timeout)\n", stderr);
        ExitProcess(2);
    }
    return 0;
}

static int TestCameraSource(IMFActivate *act, int idx, int targetFrames, int targetSeconds)
{
    WCHAR *name = NULL;
    UINT32 nameLen = 0;
    WCHAR *sym = NULL;
    UINT32 symLen = 0;
    IMFMediaSource *source = NULL;
    IMFAttributes *readerAttrs = NULL;
    IMFSourceReader *reader = NULL;
    IMFMediaType *curType = NULL;
    UINT32 width = 0, height = 0;
    GUID subtype = { 0 };
    HRESULT hr;
    int got = 0;
    int attempts = 0;
    ULONGLONG tStart = 0, tFirst = 0, tLast = 0;
    LONGLONG firstTs = 0, lastTs = 0;
    ULONGLONG cadence = 0, maxGap = 0;
    ULONGLONG estimatedMissing = 0;
    unsigned int invalidBuffers = 0, nonmonotonic = 0, streamTicks = 0;
    unsigned long long sumY = 0;
    unsigned long minY = 255, maxY = 0;
    unsigned long nonZeroBytes = 0, sampledPixels = 0;
    UINT64 yPlaneBytes = 0;
    CAPTURE_WATCHDOG watchdog = { 0 };
    HANDLE watchdogThread = NULL;

    if (SUCCEEDED(IMFActivate_GetAllocatedString(act, &MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nameLen))) {
        printf("\n=== Camera[%d]: %ls ===\n", idx, name);
    } else {
        printf("\n=== Camera[%d]: (unknown) ===\n", idx);
    }
    if (SUCCEEDED(IMFActivate_GetAllocatedString(act, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &sym, &symLen))) {
        printf("  SymLink: %ls\n", sym);
    }

    if (targetSeconds != 0) {
        watchdog.Finished = CreateEventW(NULL, TRUE, FALSE, NULL);
        watchdog.TimeoutMs = (DWORD)(targetSeconds + 30) * 1000U;
        if (watchdog.Finished != NULL) {
            watchdogThread = CreateThread(NULL, 0U, WatchCapture, &watchdog, 0U, NULL);
        }
        if (watchdogThread == NULL) {
            PrintHr("capture watchdog", HRESULT_FROM_WIN32(GetLastError()));
            goto done;
        }
    }
    hr = IMFActivate_ActivateObject(act, &IID_IMFMediaSource, (void **)&source);
    if (FAILED(hr)) {
        PrintHr("ActivateObject(IMFMediaSource)", hr);
        goto done;
    }

    hr = MFCreateAttributes(&readerAttrs, 1);
    if (FAILED(hr)) {
        PrintHr("MFCreateAttributes", hr);
        goto done;
    }

    hr = MFCreateSourceReaderFromMediaSource(source, readerAttrs, &reader);
    if (FAILED(hr)) {
        PrintHr("MFCreateSourceReaderFromMediaSource", hr);
        goto done;
    }

    hr = IMFSourceReader_GetCurrentMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType);
    if (SUCCEEDED(hr) && curType != NULL) {
        UINT64 frameSize = 0;
        UINT64 frameRate = 0;
        (void)IMFMediaType_GetGUID(curType, &MF_MT_SUBTYPE, &subtype);
        if (SUCCEEDED(IMFMediaType_GetUINT64(curType, &MF_MT_FRAME_SIZE, &frameSize))) {
            width  = (UINT32)(frameSize >> 32);
            height = (UINT32)(frameSize & 0xFFFFFFFFU);
        }
        yPlaneBytes = (UINT64)width * height;
        (void)IMFMediaType_GetUINT64(curType, &MF_MT_FRAME_RATE, &frameRate);
        if ((frameRate >> 32U) != 0U) {
            cadence = (10000000ULL * (UINT32)frameRate) / (frameRate >> 32U);
        }
        printf("  MediaType: %ux%u subtype=0x%08lX fps=%u/%u\n", width, height,
               (unsigned long)subtype.Data1, (UINT32)(frameRate >> 32U), (UINT32)frameRate);
        IMFMediaType_Release(curType);
        curType = NULL;
    }
    if (yPlaneBytes == 0U || yPlaneBytes > MAXDWORD || !IsEqualGUID(&subtype, &MFVideoFormat_NV12)) {
        PrintHr("NV12 format", MF_E_INVALIDMEDIATYPE);
        goto done;
    }

    tStart = GetTickCount64();
    while (targetSeconds != 0 ? (tLast - tFirst) < (ULONGLONG)targetSeconds * 1000ULL
                              : (got < targetFrames && attempts < targetFrames * 4 + 20)) {
        DWORD streamIdx = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;
        attempts++;

        hr = IMFSourceReader_ReadSample(
            reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
            &streamIdx, &flags, &ts, &sample);
        if (FAILED(hr)) {
            PrintHr("ReadSample", hr);
            break;
        }
        if ((flags & MF_SOURCE_READERF_STREAMTICK) != 0U) {
            ++streamTicks;
        }
        if ((flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR |
                      MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) != 0U) {
            printf("  [ERR] Capture stream ended or changed format: flags=0x%lX\n", (unsigned long)flags);
            if (sample != NULL) IMFSample_Release(sample);
            break;
        }
        if (attempts <= 3 || (sample == NULL && attempts % 120 == 0)) {
            printf("  [sample#%d] flags=0x%lX ts=%lld hasSample=%d\n",
                   attempts, (unsigned long)flags, (long long)ts, sample != NULL ? 1 : 0);
        }
        if (sample != NULL) {
            IMFMediaBuffer *buf = NULL;
            BOOL valid = FALSE;
            if (SUCCEEDED(IMFSample_ConvertToContiguousBuffer(sample, &buf)) && buf != NULL) {
                BYTE *data = NULL;
                DWORD maxLen = 0, curLen = 0;
                if (SUCCEEDED(IMFMediaBuffer_Lock(buf, &data, &maxLen, &curLen))) {
                    if (data != NULL && curLen >= yPlaneBytes + yPlaneBytes / 2U) {
                        const DWORD step = yPlaneBytes > 4096U ? (DWORD)((yPlaneBytes + 4095U) / 4096U) : 1U;
                        sumY = 0U;
                        minY = 255U;
                        maxY = 0U;
                        nonZeroBytes = 0U;
                        sampledPixels = 0U;
                        for (UINT64 i = 0; i < yPlaneBytes; i += step) {
                            const unsigned long v = data[i];
                            if (v != 0U) ++nonZeroBytes;
                            if (v < minY) minY = v;
                            if (v > maxY) maxY = v;
                            sumY += v;
                            ++sampledPixels;
                        }
                        valid = TRUE;
                    }
                    IMFMediaBuffer_Unlock(buf);
                }
                IMFMediaBuffer_Release(buf);
            }
            IMFSample_Release(sample);
            if (valid) {
                tLast = GetTickCount64();
                if (got == 0) {
                    tFirst = tLast;
                    firstTs = ts;
                } else if (ts > lastTs) {
                    const ULONGLONG gap = (ULONGLONG)ts - (ULONGLONG)lastTs;
                    if (gap > maxGap) maxGap = gap;
                    if (cadence > 0 && gap >= cadence + cadence / 2) {
                        estimatedMissing += gap / cadence - 1U + (gap % cadence >= (cadence + 1U) / 2U);
                    }
                } else {
                    ++nonmonotonic;
                }
                lastTs = ts;
                ++got;
            } else {
                ++invalidBuffers;
            }
        }
        if (targetSeconds != 0 && GetTickCount64() - tStart > ((ULONGLONG)targetSeconds + 20U) * 1000ULL) {
            break;
        }
    }

    {
        double elapsedSec = (tLast > tFirst) ? ((double)(tLast - tFirst) / 1000.0) : 0.0;
        double fps = (got > 1 && elapsedSec > 0.0) ? ((double)(got - 1) / elapsedSec) : 0.0;
        double meanY = sampledPixels != 0U ? (double)sumY / sampledPixels : 0.0;
        printf("  Result: frames=%d requested_frames=%d requested_seconds=%d observed_seconds=%.3f "
               "startup_ms=%llu stream_fps=%.2f sample_span_100ns=%llu max_gap_100ns=%llu "
               "estimated_missing=%llu nonmonotonic=%u stream_ticks=%u invalid_buffers=%u "
               "sample_nz=%lu last_Y(min=%lu max=%lu mean=%.1f)\n",
               got, targetFrames, targetSeconds, elapsedSec,
               (unsigned long long)((tFirst >= tStart) ? (tFirst - tStart) : 0),
               fps, lastTs > firstTs ? (ULONGLONG)lastTs - (ULONGLONG)firstTs : 0ULL, maxGap,
               (unsigned long long)estimatedMissing, nonmonotonic, streamTicks,
               invalidBuffers, nonZeroBytes, minY, maxY, meanY);
    }

done:
    if (reader != NULL) IMFSourceReader_Release(reader);
    if (readerAttrs != NULL) IMFAttributes_Release(readerAttrs);
    if (source != NULL) {
        (void)IMFMediaSource_Shutdown(source);
        IMFMediaSource_Release(source);
    }
    if (watchdogThread != NULL) {
        SetEvent(watchdog.Finished);
        (void)WaitForSingleObject(watchdogThread, INFINITE);
        CloseHandle(watchdogThread);
    }
    if (watchdog.Finished != NULL) CloseHandle(watchdog.Finished);
    if (sym != NULL) CoTaskMemFree(sym);
    if (name != NULL) CoTaskMemFree(name);
    if (invalidBuffers != 0U || nonmonotonic != 0U) return 1;
    if (targetSeconds == 0) return got >= targetFrames ? 0 : 1;
    return got >= 2 && (tLast - tFirst) >= (ULONGLONG)targetSeconds * 1000ULL ? 0 : 1;
}

int main(int argc, char **argv)
{
    int targetFrames = 20;
    int targetSeconds = 0;
    int onlyIdx = -1;
    const char *indexArg = NULL;
    IMFAttributes *enumAttrs = NULL;
    IMFActivate **devices = NULL;
    UINT32 count = 0;
    UINT32 i;
    HRESULT hr;
    int failures = 0;

    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc >= 2 && strcmp(argv[1], "--seconds") == 0) {
        char *end = NULL;
        long seconds = argc >= 3 ? strtol(argv[2], &end, 10) : 0;
        if (seconds < 1 || seconds > 300 || end == NULL || *end != '\0' || argc > 4) {
            fputs("Usage: UkeCameraMfProbe.exe --seconds 1..300 [camera_index]\n", stderr);
            return 2;
        }
        targetSeconds = (int)seconds;
        targetFrames = 0;
        if (argc == 4) indexArg = argv[3];
    } else {
        if (argc >= 2) {
            targetFrames = atoi(argv[1]);
            if (targetFrames <= 0 || targetFrames > 300) targetFrames = 20;
        }
        if (argc >= 3) indexArg = argv[2];
    }
    if (indexArg != NULL) {
        char *end = NULL;
        long value = strtol(indexArg, &end, 10);
        if (value < -1 || end == indexArg || *end != '\0') {
            fputs("Camera index must be numeric. Use -1 to capture all devices.\n", stderr);
            return 2;
        }
        onlyIdx = (int)value;
    }

    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        PrintHr("CoInitializeEx", hr);
        return 1;
    }
    hr = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
    if (FAILED(hr)) {
        PrintHr("MFStartup", hr);
        CoUninitialize();
        return 1;
    }

    hr = MFCreateAttributes(&enumAttrs, 1);
    if (SUCCEEDED(hr)) {
        hr = IMFAttributes_SetGUID(
            enumAttrs,
            &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
            &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    }
    if (SUCCEEDED(hr)) {
        hr = MFEnumDeviceSources(enumAttrs, &devices, &count);
    }
    if (FAILED(hr)) {
        PrintHr("MFEnumDeviceSources", hr);
        failures = 1;
    } else {
        printf("MF_VIDEO_CAPTURE_DEVICES=%u\n", count);
        if (count == 0 || (onlyIdx >= 0 && (UINT32)onlyIdx >= count)) {
            failures = 1;
        }
        for (i = 0; i < count; ++i) {
            if (onlyIdx >= 0 && (int)i != onlyIdx) {
                continue;
            }
            if (TestCameraSource(devices[i], (int)i, targetFrames, targetSeconds) != 0) {
                failures++;
            }
        }
    }

    if (devices != NULL) {
        for (i = 0; i < count; ++i) {
            if (devices[i] != NULL) IMFActivate_Release(devices[i]);
        }
        CoTaskMemFree(devices);
    }
    if (enumAttrs != NULL) IMFAttributes_Release(enumAttrs);
    MFShutdown();
    CoUninitialize();
    printf("\nMF_PROBE_STATUS=%s (failures=%d)\n", (failures == 0) ? "PASS" : "FAIL", failures);
    return (failures == 0) ? 0 : 1;
}

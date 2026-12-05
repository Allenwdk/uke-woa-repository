/* SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static BOOL WINAPI DelayCancellation(HANDLE handle, LPOVERLAPPED overlapped);

#define CancelIoEx DelayCancellation
#define main bridge_main
#include "UkePenBridge.c"
#undef main
#undef CancelIoEx

static unsigned cancelCalls;
static LPOVERLAPPED cancelledRead;

static BOOL WINAPI DelayCancellation(HANDLE handle, LPOVERLAPPED overlapped)
{
    UNREFERENCED_PARAMETER(handle);
    ++cancelCalls;
    cancelledRead = overlapped;
    return TRUE;
}

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "reader test line %d: %s (Win32 %lu)\n", \
                __LINE__, #expr, (unsigned long)GetLastError()); \
        rc = 1; \
        goto cleanup; \
    } \
} while (0)

int main(void)
{
    static READER readers[MAX_READERS];
    READER *pressure = &readers[0];
    READER *motion = &readers[1];
    WCHAR path[100];
    HANDLE server = INVALID_HANDLE_VALUE;
    HANDLE clientPipe = INVALID_HANDLE_VALUE;
    DWORD written;
    DWORD error;
    int count = 2;
    int rc = 0;

    for (int i = 0; i < MAX_READERS; ++i) {
        readers[i].h = INVALID_HANDLE_VALUE;
    }
    swprintf_s(path, _countof(path), L"\\\\.\\pipe\\UkePenReaderTest-%lu",
               (unsigned long)GetCurrentProcessId());
    server = CreateNamedPipeW(path, PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
                              PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                              1, 256, 256, 0, NULL);
    CHECK(server != INVALID_HANDLE_VALUE);
    clientPipe = CreateFileW(path, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                             FILE_FLAG_OVERLAPPED, NULL);
    CHECK(clientPipe != INVALID_HANDLE_VALUE);
    pressure->h = clientPipe;
    CHECK(ConnectNamedPipe(server, NULL) || GetLastError() == ERROR_PIPE_CONNECTED);
    pressure->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(pressure->ev != NULL);
    pressure->kind = KIND_BLE_PRESSURE;
    pressure->pid = UKE_PEN_PID_FOCUS_PRO;
    motion->h = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(motion->h != NULL);
    motion->kind = KIND_BLE_MOTION;
    g_activePenAncestor[0] = L'P';

    CHECK(IssueRead(pressure, &error));
    CHECK(WaitForSingleObject(pressure->ev, 0) == WAIT_TIMEOUT);
    CHECK(FindPressureReader(readers, count) == pressure);
    CloseUnanchoredMotion(readers, count);
    CHECK(ReaderActive(motion));

    CloseReader(pressure);
    CHECK(cancelCalls == 1 && cancelledRead == &pressure->ov);
    CHECK(pressure->retiring && pressure->readOutstanding);
    CHECK(pressure->h != INVALID_HANDLE_VALUE && pressure->ev != NULL);
    CHECK(AcquireReaderSlot(readers, &count) == &readers[2]);
    CHECK(FindPressureReader(readers, count) == NULL);
    CloseUnanchoredMotion(readers, count);
    CHECK(motion->h == INVALID_HANDLE_VALUE && g_activePenAncestor[0] == L'\0');

    CloseReader(pressure);
    CHECK(cancelCalls == 1 && pressure->retiring);
    CHECK(WriteFile(server, "x", 1, &written, NULL) && written == 1);
    CHECK(WaitForSingleObject(pressure->ev, 1000) == WAIT_OBJECT_0);
    CHECK(pressure->buf[0] == 'x');
    CloseReader(pressure);
    CHECK(pressure->h == INVALID_HANDLE_VALUE && pressure->ev == NULL);
    clientPipe = INVALID_HANDLE_VALUE;
    CHECK(AcquireReaderSlot(readers, &count) == pressure);
    puts("UKE_BRIDGE_READER_TEST=PASS");

cleanup:
    if (clientPipe != INVALID_HANDLE_VALUE) {
        if (pressure->h == clientPipe) {
            pressure->h = INVALID_HANDLE_VALUE;
        }
        CloseHandle(clientPipe);
        clientPipe = INVALID_HANDLE_VALUE;
    }
    if (pressure->h != INVALID_HANDLE_VALUE) {
        CloseHandle(pressure->h);
        pressure->h = INVALID_HANDLE_VALUE;
    }
    if (pressure->ev != NULL) {
        CloseHandle(pressure->ev);
        pressure->ev = NULL;
    }
    if (motion->h != INVALID_HANDLE_VALUE) {
        CloseHandle(motion->h);
        motion->h = INVALID_HANDLE_VALUE;
    }
    if (server != INVALID_HANDLE_VALUE) {
        CloseHandle(server);
        server = INVALID_HANDLE_VALUE;
    }
    return rc;
}

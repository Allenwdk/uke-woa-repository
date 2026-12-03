# SPDX-License-Identifier: MIT
"""Run the UMDF thread-join routine against a real Windows synchronous pipe read."""
from pathlib import Path
import os
import subprocess
import tempfile

DRIVER = Path(__file__).resolve().parents[1]
VC = Path(os.environ.get("UKE_MSVC_DIR", ""))
if not VC.is_dir():
    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")
SDK = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10"))
SDK_VERSION = "10.0.26100.0"

SOURCE = r"""
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdio.h>
static HANDLE gate, readPipe;
static LONG cancelCalls;

static DWORD WINAPI Reader(void *unused) {
    DWORD bytes;
    char byte;
    (void)unused;
    WaitForSingleObject(gate, INFINITE);
    if (ReadFile(readPipe, &byte, sizeof(byte), &bytes, NULL)) return ERROR_SUCCESS;
    return GetLastError();
}

static BOOL CancelThenAllowRead(HANDLE thread) {
    BOOL result = CancelSynchronousIo(thread);
    if (InterlockedIncrement(&cancelCalls) == 1) SetEvent(gate);
    return result;
}

#define CancelSynchronousIo CancelThenAllowRead
DRIVER_JOIN
#undef CancelSynchronousIo

int main(void) {
    HANDLE writePipe, worker, observer;
    DWORD code = STILL_ACTIVE, waited;
    gate = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!gate || !CreatePipe(&readPipe, &writePipe, NULL, 0)) return 2;
    worker = CreateThread(NULL, 0, Reader, NULL, 0, NULL);
    if (!worker || !DuplicateHandle(GetCurrentProcess(), worker, GetCurrentProcess(), &observer,
                                    0, FALSE, DUPLICATE_SAME_ACCESS)) return 3;
    JoinWorker(&worker);
    waited = WaitForSingleObject(observer, 0);
    GetExitCodeThread(observer, &code);
    CloseHandle(writePipe);
    WaitForSingleObject(observer, 5000);
    CloseHandle(observer); CloseHandle(readPipe); CloseHandle(gate);
    printf("join_wait=%lu exit=%lu cancels=%ld\n", waited, code, cancelCalls);
    return (worker == NULL && waited == WAIT_OBJECT_0 && code == ERROR_OPERATION_ABORTED) ? 0 : 1;
}
"""

OLD_JOIN = """static VOID JoinWorker(HANDLE *Thread) {
    (void)CancelSynchronousIo(*Thread);
    WaitForSingleObject(*Thread, 2000);
    CloseHandle(*Thread);
    *Thread = NULL;
}"""


def main():
    source = (DRIVER / "src/uke_sensors.c").read_text()
    start = source.index("static VOID JoinWorker(")
    end = source.index("static VOID StopWorkerThreads(", start)
    env = dict(os.environ)
    env["INCLUDE"] = os.pathsep.join(map(str, [
        VC / "include", *(SDK / "Include" / SDK_VERSION / name for name in ("shared", "um", "ucrt")),
    ]))
    env["LIB"] = os.pathsep.join(map(str, [
        VC / "lib/x64", *(SDK / "Lib" / SDK_VERSION / name / "x64" for name in ("um", "ucrt")),
    ]))
    compiler = VC / "bin/Hostx64/x64/cl.exe"
    env["PATH"] = str(compiler.parent) + os.pathsep + env["PATH"]
    with tempfile.TemporaryDirectory() as tmp:
        unit = Path(tmp) / "join.c"
        for label, body, expected in (("baseline", OLD_JOIN, 1), ("candidate", source[start:end], 0)):
            unit.write_text(SOURCE.replace("DRIVER_JOIN", body))
            subprocess.run([compiler, "/nologo", "/W4", "/WX", "/O2", unit], check=True, env=env, cwd=tmp)
            run = subprocess.run([Path(tmp) / "join.exe"], capture_output=True, text=True, timeout=10)
            print(label, run.stdout.strip(), flush=True)
            if run.returncode != expected:
                raise RuntimeError(f"{label} exit {run.returncode}, expected {expected}")
    print("UKE_SENSOR_WORKER_SHUTDOWN=PASS")


if __name__ == "__main__":
    main()

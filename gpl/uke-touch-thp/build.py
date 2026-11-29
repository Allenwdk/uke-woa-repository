# SPDX-License-Identifier: GPL-3.0-or-later
"""Build Windows x64/ARM64 replay components with installed MSVC; no install."""
from pathlib import Path
import hashlib
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parent
VC = Path(os.environ.get("UKE_MSVC_DIR", ""))
if not VC.is_dir():
    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")
SDK = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10"))
VERSION = '10.0.26100.0'
results = []
for architecture in ['x64', 'arm64']:
    output = ROOT / 'out' / architecture
    output.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment['PATH'] = str(VC / f'bin/Hostx64/{architecture}') + os.pathsep + environment['PATH']
    environment['INCLUDE'] = os.pathsep.join(str(p) for p in [VC/'include',
        SDK/f'Include/{VERSION}/ucrt', SDK/f'Include/{VERSION}/shared', SDK/f'Include/{VERSION}/um'])
    environment['LIB'] = os.pathsep.join(str(p) for p in [VC/f'lib/{architecture}',
        SDK/f'Lib/{VERSION}/ucrt/{architecture}', SDK/f'Lib/{VERSION}/um/{architecture}'])
    exe = output / 'uke-thp-replay.exe'
    command = [str(VC / f'bin/Hostx64/{architecture}/cl.exe'), '/nologo', '/std:c++20',
        '/EHsc', '/permissive-', '/W4', '/WX', '/MT', '/O2', '/utf-8', '/DWIN32_LEAN_AND_MEAN',
        '/DNOMINMAX', '/I'+str(ROOT), '/Fe'+str(exe),
        str(ROOT/'uke_thp_replay.cpp'), str(ROOT/'vendor/nvt_touch_core.cpp'),
        '/link', '/incremental:no', 'bcrypt.lib']
    result = subprocess.run(command, cwd=output, env=environment, capture_output=True)
    log = result.stdout + result.stderr
    (output/'build.log').write_bytes(log)
    if result.returncode:
        print(log.decode('utf-8', errors='replace'))
        raise SystemExit(result.returncode)
    results.append({'architecture': architecture, 'size': exe.stat().st_size,
        'sha256': hashlib.file_digest(exe.open('rb'), 'sha256').hexdigest(),
        'scope': 'OFFLINE REPLAY ONLY; no SPI/GPIO/HID device driver'})
record = {'status': 'BUILT; PHYSICAL TOUCH UNVERIFIED', 'artifacts': results}
(ROOT/'out/build-manifest.json').write_text(json.dumps(record, indent=2), encoding='utf-8')
print(json.dumps(record, indent=2))

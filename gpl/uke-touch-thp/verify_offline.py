# SPDX-License-Identifier: GPL-3.0-or-later
"""Persist offline qualification evidence; never access any device."""
from pathlib import Path
import hashlib
import json
import struct
import subprocess

ROOT = Path(__file__).resolve().parent
WORKSPACE = ROOT.parents[2]
OUT = ROOT / 'out'
TESTS = OUT / 'verification'
TESTS.mkdir(exist_ok=True)
EXE = OUT / 'x64/uke-thp-replay.exe'
CONFIG = WORKSPACE / 'Recovery/odm_fw/o82_nova_thp_config.ini'
OTHER_CONFIG = WORKSPACE / 'Recovery/odm_fw/o82_nova_tm_thp_config.ini'

def digest(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()

def run(args, expected):
    result = subprocess.run([str(EXE), *[str(a) for a in args]], capture_output=True)
    record = {'arguments': [str(a) for a in args], 'exit': result.returncode,
              'stdout': result.stdout.decode('utf-8', errors='replace'),
              'stderr': result.stderr.decode('utf-8', errors='replace')}
    assert result.returncode == expected, record
    return record

def packet():
    # Independent binary input for CLI/file-boundary checks, no hardware capture.
    data = bytearray(5432)
    h = 256
    data[h:h+2] = b'\xa5\x61'
    struct.pack_into('<I', data, h+8, 0x4bf)
    struct.pack_into('<I', data, h+16, (~0x4bf) & 0xffffffff)
    struct.pack_into('<H', data, h+12, 65535)
    data[h+24] = 4
    data[h+48] = 60
    data[h+49] = 40
    data[h+56] = 3
    total = sum(struct.unpack_from('<H', data, h+20+i)[0] for i in range(0, 0x4bf*4, 2))
    struct.pack_into('<H', data, h+20+0x4bf*4-2, (-total) & 65535)
    return data

reference = TESTS / 'SYNTHETIC-reference.bin'
capture = TESTS / 'SYNTHETIC-capture.bin'
reference.write_bytes(packet())
capture.write_bytes(packet() * 2)
checks = []
o82_config_present = CONFIG.is_file() and OTHER_CONFIG.is_file()
if o82_config_present:
    checks.extend([run(['--self-test', CONFIG], 0), run(['--self-test', OTHER_CONFIG], 1)])
    good = run([CONFIG, reference, capture], 0)
    frames = [json.loads(line) for line in good['stdout'].splitlines()]
    assert len(frames) == 2 and all(f['valid'] and f['contacts'] == [] for f in frames)
    checks.append(good)
    bad = packet()
    bad[320] ^= 1
    capture.write_bytes(packet() + bad)
    checks.append(run([CONFIG, reference, capture], 2))
    capture.write_bytes(packet()[:-1])
    checks.append(run([CONFIG, reference, capture], 1))
    reference.write_bytes(packet() + b'\0')
    checks.append(run([CONFIG, reference, capture], 1))
    tampered = TESTS / 'SYNTHETIC-tampered-config.ini'
    data = bytearray(CONFIG.read_bytes())
    data[0] ^= 1
    tampered.write_bytes(data)
    checks.append(run(['--self-test', tampered], 1))
else:
    # Standalone open-source mode: proprietary O82 OEM config is intentionally excluded from the repo.
    # Verify CLI rejects synthetic/unqualified configs and bad invocation cleanly.
    synth_cfg = TESTS / 'SYNTHETIC-unqualified.ini'
    synth_cfg.write_bytes(b'unqualified_synthetic_config\n')
    checks.append(run(['--self-test', synth_cfg], 1))
    checks.append(run([synth_cfg, reference, capture], 1))

patches = {
    'nt36532-thp-runtime-geometry.patch': '9f2a0b03e9ca59df095a36e3c314d16e67273735328348f1213848b7988f40c7',
    'nt36532-thp-bounded-assignment.patch': '8073e96d009d74a8b9586586479f8092ac8ac1321d7ef5e1acdc845d091030b2',
    'nt36532-thp-tracking-id-wrap.patch': 'c3bdd3150e23fee5d987a77b1a2e1ffa0566eb0bb3d68537aa00e0fdec1c28db',
    'nt36532-thp-lifetime-counters.patch': '7d47078ea987e2a2784c995ba65fba5e4ecf7eb1c66daca2d6836a6264f5ee0e'}
for name, expected in patches.items():
    path = ROOT / 'patches' / name
    normalized = path.read_bytes().replace(b'\r\n', b'\n').rstrip(b'\n') + b'\n'
    assert hashlib.sha256(normalized).hexdigest() == expected
    path.write_bytes(normalized)

def pe_info(path):
    data = path.read_bytes()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    assert data[pe:pe+4] == b'PE\0\0'
    opt = pe + 24
    assert struct.unpack_from('<H', data, opt)[0] == 0x20b
    machine, sections = struct.unpack_from('<HH', data, pe+4)
    size = struct.unpack_from('<H', data, pe+20)[0]
    ranges = []
    for i in range(sections):
        offset = opt + size + i * 40
        _, va, count, raw = struct.unpack_from('<IIII', data, offset+8)
        ranges.append((va, count, raw))
    def position(rva):
        return next(raw+rva-va for va, count, raw in ranges if va <= rva < va+count)
    modules = []
    imports = struct.unpack_from('<I', data, opt+112+8)[0]
    if imports:
        offset = position(imports)
        while True:
            _, _, _, name, _ = struct.unpack_from('<IIIII', data, offset)
            if not name:
                break
            index = position(name)
            modules.append(data[index:data.index(b'\0', index)].decode('ascii'))
            offset += 20
    return {'path': str(path.relative_to(ROOT)), 'machine': hex(machine),
            'subsystem': struct.unpack_from('<H', data, opt+68)[0],
            'imports': modules, 'sha256': digest(path), 'size': len(data)}

artifacts = [pe_info(OUT/'x64/uke-thp-replay.exe'), pe_info(OUT/'arm64/uke-thp-replay.exe')]
assert artifacts[0]['machine'] == '0x8664' and artifacts[1]['machine'] == '0xaa64'
baseline = WORKSPACE / 'WoA/deployments/2026-10-22-winpe-diag/driver-research/touch-baseline-build/nt36xxx-upstream-UNVERIFIED.sys'
driver = None
if baseline.is_file():
    driver = pe_info(baseline)
    assert driver['machine'] == '0xaa64' and driver['subsystem'] == 1
    assert not any(name.lower() in ['kernel32.dll', 'user32.dll', 'msvcrt.dll'] for name in driver['imports'])
record = {'qualification': 'OFFLINE ONLY; no physical device, ARM64 execution, input or firmware validation',
    'o82_config_present': o82_config_present,
    'config_sha256': digest(CONFIG) if o82_config_present else None,
    'checks': checks, 'executed_architecture': 'x64',
    'artifacts': artifacts, 'upstream_driver_baseline': driver,
    'source_commits': {'algorithm': '34046210932d654a4c0df0121ecc31c008f8148c',
        'uke_linux': '5e583fe91832e0079e7cd4dbe4dfc684a62902b1'},
    'verified_patch_sha256': patches,
    'source_files': [{'path': str(p.relative_to(ROOT)), 'sha256': digest(p)}
        for p in sorted(ROOT.rglob('*')) if p.is_file() and 'out' not in p.relative_to(ROOT).parts]}
(OUT/'offline-verification.json').write_text(json.dumps(record, indent=2), encoding='utf-8')
print('PASS:', len(checks), 'offline CLI checks; x64/ARM64 PE checks; NO DEVICE VALIDATION')

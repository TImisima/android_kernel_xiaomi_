#!/usr/bin/env python3
"""Compile and audit alioth stage-0 DT; this does NOT produce a boot image."""
import json
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out/alioth-stage0'
OUT.mkdir(parents=True, exist_ok=True)
SOURCE = ROOT / 'arch/arm64/boot/dts/qcom/sm8250-xiaomi-alioth-stage0.dts'
DTB = OUT / 'alioth-stage0-OFFLINE-ONLY.dtb'
command = ['cpp', '-nostdinc', '-undef', '-x', 'assembler-with-cpp',
           '-I' + str(ROOT / 'include'),
           '-I' + str(ROOT / 'arch/arm64/boot/dts'),
           '-I' + str(SOURCE.parent), str(SOURCE)]
preprocessed = subprocess.check_output(command)
with (OUT / 'dtc-warnings.txt').open('wb') as warnings:
    subprocess.run(['dtc', '-I', 'dts', '-O', 'dtb', '-o', str(DTB), '-'],
                   input=preprocessed, stderr=warnings, check=True)

def get(path, prop, kind='x'):
    return subprocess.check_output(['fdtget', '-t' + kind, str(DTB), path, prop], text=True).strip()

def cells(path, prop):
    return [int(value, 16) for value in get(path, prop).split()]

def require(test, message):
    if not test:
        raise SystemExit(message)

require(get('/', 'compatible', 's') == 'xiaomi,alioth qcom,sm8250', 'Wrong root compatible')
require(cells('/', 'qcom,board-id') == [44, 0], 'Wrong board ID')
expected = {
    'memory@87800000': [0, 0x87800000, 0, 0x1400000],
    'memory@88c00000': [0, 0x88c00000, 0, 0x2f00000],
    'memory@8bb00000': [0, 0x8bb00000, 0, 0x2500000],
    'memory@8e000000': [0, 0x8e000000, 0, 0x100000],
    'memory@8e100000': [0, 0x8e100000, 0, 0x4600000],
    'ramoops@b0000000': [0, 0xb0000000, 0, 0x400000],
    'memory@b0400000': [0, 0xb0400000, 0, 0x1000000],
}
for name, values in expected.items():
    require(cells('/reserved-memory/' + name, 'reg') == values, 'Incorrect reservation: ' + name)
children = subprocess.check_output(['fdtget', '-l', str(DTB), '/reserved-memory'], text=True).split()
intervals = []
for name in children:
    values = cells('/reserved-memory/' + name, 'reg')
    require(len(values) == 4, 'Unexpected reservation encoding: ' + name)
    start = values[0] << 32 | values[1]
    size = values[2] << 32 | values[3]
    if size:
        intervals.append((start, start + size, name))
intervals.sort()
for left, right in zip(intervals, intervals[1:]):
    require(left[1] <= right[0], 'Overlapping reservations: ' + left[2] + ', ' + right[2])
require(cells('/reserved-memory/ramoops@b0000000', 'console-size') == [0x200000], 'Wrong console size')
require(cells('/reserved-memory/ramoops@b0000000', 'pmsg-size') == [0x200000], 'Wrong pmsg size')
rendered = subprocess.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', str(DTB)], text=True)
require('xiaomi,psyche' not in rendered and 'xiaomi,l3a' not in rendered and 'st,spi' not in rendered,
        'psyche-only hardware leaked into alioth candidate')
for node in ('display-subsystem@ae00000', 'gpu@3d00000', 'gmu@3d6a000',
             'remoteproc@17300000', 'remoteproc@8300000', 'remoteproc@5c00000',
             'video-codec@aa00000', 'camss@ac6a000', 'pcie@1c00000', 'pcie@1c08000', 'pcie@1c10000'):
    require(get('/soc@0/' + node, 'status', 's') == 'disabled', 'Unsafe enabled device: ' + node)
(OUT / 'alioth-stage0.dts').write_text(rendered)
summary = {'status': 'offline DT checks passed', 'bootable': False,
           'board_id': [44, 0], 'verified_fixed_reservations': expected,
           'scope': 'No Image, no ramdisk, no flash ZIP; UFS/USB/panel/touch port remains pending'}
(OUT / 'verification.json').write_text(json.dumps(summary, indent=2))
(OUT / 'DO-NOT-FLASH.txt').write_text(summary['scope'] + '\nThis incomplete DT must not be flashed.\n')
print(json.dumps(summary, indent=2))

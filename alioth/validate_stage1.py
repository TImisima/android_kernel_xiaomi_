#!/usr/bin/env python3
"""Static wiring checks only: not dtbs_check, device probing or encryption tests."""
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
subprocess.run([sys.executable, str(ROOT / 'alioth/validate_stage0.py')], check=True)
OUT = ROOT / 'out/alioth-stage1'
OUT.mkdir(parents=True, exist_ok=True)
SOURCE = ROOT / 'arch/arm64/boot/dts/qcom/sm8250-xiaomi-alioth-stage1.dts'
DTB = OUT / 'alioth-stage1-OFFLINE-ONLY.dtb'
cpp = subprocess.check_output(['cpp', '-nostdinc', '-undef', '-x', 'assembler-with-cpp',
    '-I' + str(ROOT / 'include'), '-I' + str(ROOT / 'arch/arm64/boot/dts'),
    '-I' + str(SOURCE.parent), str(SOURCE)])
with (OUT / 'dtc-warnings.txt').open('wb') as warnings:
    subprocess.run(['dtc', '-I', 'dts', '-O', 'dtb', '-o', str(DTB), '-'],
                   input=cpp, stderr=warnings, check=True)

def get(path, prop, kind='x'):
    return subprocess.check_output(['fdtget', '-t' + kind, str(DTB), path, prop], text=True).strip()

def cells(path, prop):
    return [int(x, 16) for x in get(path, prop).split()]

def require(test, message):
    if not test:
        raise SystemExit(message)

SOC = '/soc@0'
UFS = SOC + '/ufshc@1d84000'
PHY = SOC + '/phy@1d87000'
USB = SOC + '/usb@a6f8800'
DWC = USB + '/usb@a600000'
HS = SOC + '/phy@88e3000'
require(get('/', 'compatible', 's') == 'xiaomi,alioth qcom,sm8250', 'Wrong board')
require(cells('/', 'qcom,board-id') == [44, 0], 'Wrong board ID')
require(cells(UFS, 'reg') == [0, 0x1d84000, 0, 0x3000, 0, 0x1d90000, 0, 0x8000], 'Wrong UFS/ICE registers')
require(get(UFS, 'reg-names', 's') == 'std ice', 'Wrong ICE resource name')
names = get(UFS, 'clock-names', 's').split()
require(len(names) == 9 and names[-1] == 'ice_core_clk', 'Wrong clock names')
clocks = cells(UFS, 'clocks')
require(len(clocks) == 18, 'Wrong clock cells')
# Verify the symbolic GCC constant; do not assume downstream numeric IDs.
import re
header = (ROOT / 'include/dt-bindings/clock/qcom,gcc-sm8250.h').read_text()
clock_id = int(re.search(r'#define\s+GCC_UFS_PHY_ICE_CORE_CLK\s+(\d+)', header)[1])
require(clocks[-2] == clocks[0] and clocks[-1] == clock_id, 'Wrong ICE clock provider/ID')
for opp in ('opp-37500000', 'opp-300000000'):
    rates = cells(UFS + '/opp-table/' + opp, 'opp-hz')
    require(len(rates) == 2 * len(names) and rates[-2:] == [0, 0], 'Clock/OPP mismatch')
for path in (UFS, PHY, USB, HS):
    require(get(path, 'status', 's') == 'okay', 'Disabled resource: ' + path)
require(get(DWC, 'dr_mode', 's') == 'peripheral', 'USB host must stay disabled')
require(get(DWC, 'maximum-speed', 's') == 'high-speed', 'USB3 not validated')
require(get(DWC, 'phy-names', 's') == 'usb2-phy', 'Wrong USB PHY list')
require(cells(DWC, 'phys') == cells(HS, 'phandle'), 'USB2 PHY reference mismatch')
rendered = subprocess.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', str(DTB)], text=True)
# Index phandles so each supply can be checked against its exact PMIC rail.
def walk(path):
    yield path
    for node in subprocess.check_output(['fdtget', '-l', str(DTB), path], text=True).split():
        yield from walk(path.rstrip('/') + '/' + node)
handles = {}
for path in walk('/'):
    props = subprocess.check_output(['fdtget', '-p', str(DTB), path], text=True).split()
    if 'phandle' in props:
        handles[cells(path, 'phandle')[0]] = path

def supply(consumer, name, rail, low, high):
    handle = cells(consumer, name + '-supply')
    require(len(handle) == 1 and handle[0] in handles, 'Missing supply: ' + name)
    target = handles[handle[0]]
    require(target.endswith('/regulators-alioth/' + rail), 'Wrong rail: ' + name)
    require(cells(target, 'regulator-min-microvolt') == [low] and
            cells(target, 'regulator-max-microvolt') == [high], 'Wrong voltage: ' + name)

supply(UFS, 'vcc', 'ldo17', 2496000, 3008000)
supply(UFS, 'vccq', 'ldo6', 1200000, 1200000)
supply(UFS, 'vccq2', 'smps4', 1800000, 1920000)
supply(PHY, 'vdda-phy', 'ldo5', 880000, 880000)
supply(PHY, 'vdda-pll', 'ldo9', 1200000, 1200000)
supply(HS, 'vdda-pll', 'ldo5', 880000, 880000)
supply(HS, 'vdda18', 'ldo12', 1800000, 1800000)
supply(HS, 'vdda33', 'ldo2', 3072000, 3072000)
for node in ('display-subsystem@ae00000', 'gpu@3d00000', 'gmu@3d6a000',
             'remoteproc@17300000', 'remoteproc@8300000', 'remoteproc@5c00000',
             'camss@ac6a000', 'video-codec@aa00000', 'pcie@1c00000', 'pcie@1c08000', 'pcie@1c10000'):
    require(get(SOC + '/' + node, 'status', 's') == 'disabled', 'Unvalidated device enabled')
require(not any(x in rendered for x in ('xiaomi,psyche', 'xiaomi,l3a', 'st,spi')), 'psyche hardware leaked')
# Check ALL inherited fixed regions again after stage-1 overrides.
regions = []
for node in subprocess.check_output(['fdtget', '-l', str(DTB), '/reserved-memory'], text=True).split():
    reg = cells('/reserved-memory/' + node, 'reg')
    require(len(reg) == 4, 'Unsupported reservation encoding')
    start, length = (reg[0] << 32) | reg[1], (reg[2] << 32) | reg[3]
    regions.append((start, start + length, node))
regions.sort()
for left, right in zip(regions, regions[1:]):
    require(left[1] <= right[0], 'Overlapping regions')
(OUT / 'alioth-stage1.dts').write_text(rendered)
summary = {'status': 'offline UFS/ICE/USB wiring checks passed', 'bootable': False,
           'checks': ['UFS/ICE MMIO', '9 clock/OPP rates', 'PM8150 supply phandles and voltage ranges',
                      'peripheral-only USB2', 'fixed reservation non-overlap'],
           'remaining': ['full memory-map review', 'supply parent votes/reset/PHY runtime',
                         'ICE firmware keys and userdata compatibility', 'alioth kernel config/Image',
                         'K11A/FocalTech and vendor ABI', 'boot packaging/rollback/device test']}
(OUT / 'verification.json').write_text(json.dumps(summary, indent=2))
(OUT / 'DO-NOT-FLASH.txt').write_text('OFFLINE ONLY: incomplete candidate, not runtime-tested, no boot image.\n')
print(json.dumps(summary, indent=2))

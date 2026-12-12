#!/usr/bin/env python3
"""Keep device names in sync with the installed ColorOS vendor ramdisk."""

import argparse
import re
import subprocess
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('source', type=Path)
parser.add_argument('target', type=Path)
parser.add_argument('--ufs-ice', action='store_true')
parser.add_argument('--panel-gpios-only', action='store_true')
parser.add_argument('--kgsl-standard', action='store_true')
args = parser.parse_args()
source, target = args.source, args.target
dts = subprocess.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', str(source)], text=True)
for old_name, new_name in [('soc@0', 'soc'), ('usb@a600000', 'dwc3@a600000')]:
    dts, count = re.subn(r'(?m)^(\s*)' + re.escape(old_name) + r'\s*\{',
                         lambda match: match[1] + new_name + ' {', dts)
    if count != 1:
        raise SystemExit(f'Expected one DT node named {old_name}, got {count}')
    dts = dts.replace('/' + old_name + '/', '/' + new_name + '/')
    dts = dts.replace('/' + old_name + '"', '/' + new_name + '"')
subprocess.run(['dtc', '-q', '-I', 'dts', '-O', 'dtb', '-o', str(target), '-'],
               input=dts, text=True, check=True)

if args.panel_gpios_only:
    # The earlier boot probe deferred all TLMM access. Try only the GPIOs
    # confirmed by the stock display tree while bringing up the panel.
    subprocess.run(['fdtput', '-t', 'u', target, '/soc/pinctrl@f100000',
                    'gpio-reserved-ranges', '0', '12', '13', '53', '67', '114'],
                   check=True)

if args.ufs_ice:
    ufs = '/soc/ufshc@1d84000'
    registers = subprocess.check_output(['fdtget', '-tx', target, ufs, 'reg'], text=True).split()
    clocks = subprocess.check_output(['fdtget', '-tx', target, ufs, 'clocks'], text=True).split()
    names = subprocess.check_output(['fdtget', '-ts', target, ufs, 'clock-names'], text=True).split()
    if registers != ['0', '1d84000', '0', '3000'] or len(clocks) != 2 * len(names):
        raise SystemExit('Unexpected SM8250 UFS resources')

    # The UFS OPP parser requires one 64-bit rate for every clock name.
    # ICE manages its own clock, so a zero rate leaves it out of OPP scaling.
    opp_table = f'{ufs}/opp-table'
    opp_nodes = subprocess.check_output(['fdtget', '-l', target, opp_table], text=True).split()
    if not opp_nodes:
        raise SystemExit('Expected SM8250 UFS operating points')
    opp_rates = {}
    for node in opp_nodes:
        opp = f'{opp_table}/{node}'
        cells = subprocess.check_output(['fdtget', '-tx', target, opp, 'opp-hz'], text=True).split()
        if len(cells) != 2 * len(names):
            raise SystemExit(f'Unexpected UFS OPP rate count at {opp}')
        opp_rates[opp] = cells

    # The 4.19 psyche tree maps ICE at 0x1d90000 and uses the UFS PHY ICE core clock.
    # The 6.18 Qualcomm ICE driver also accepts UFS-owned register and clock resources.
    for kind, prop, values in (
        ('x', 'reg', [*registers, '0', '1d90000', '0', '8000']),
        ('s', 'reg-names', ['std', 'ice']),
        ('x', 'clocks', [*clocks, clocks[0], 'a4']),  # GCC_UFS_PHY_ICE_CORE_CLK
        ('s', 'clock-names', [*names, 'ice_core_clk']),
    ):
        subprocess.run(['fdtput', '-t', kind, target, ufs, prop, *values], check=True)
    for opp, cells in opp_rates.items():
        subprocess.run(['fdtput', '-t', 'x', target, opp, 'opp-hz', *cells, '0', '0'], check=True)

if args.kgsl_standard:
    gpu = '/soc/gpu@3d00000'
    status = subprocess.check_output(['fdtget', '-ts', target, gpu, 'status'], text=True).strip()
    if status != 'okay':
        raise SystemExit('KGSL packaging requires an enabled standard GPU node')
    # Stock psyche DT uses UBWC4. KGSL needs this field without a global
    # UBWC config node; its default minimum access length is already 32.
    for prop, value in [('qcom,ubwc-mode', '4')]:
        subprocess.run(['fdtput', '-t', 'u', target, gpu, prop, value], check=True)

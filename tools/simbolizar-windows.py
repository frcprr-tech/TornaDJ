#!/usr/bin/env python3
"""Traduce las pilas del registro de rendimiento de Windows («TornaDJ.exe+0x1a2b3c …») a nombres de funciones.
Uso: simbolizar-windows.py TornaDJ.map rendimiento.log"""
import re, sys, bisect, subprocess
mp, log = sys.argv[1], sys.argv[2]
syms = []
for l in open(mp, errors='replace'):
    m = re.match(r'\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})', l)
    if m: syms.append((int(m.group(2), 16), m.group(1)))
syms.sort(); addrs = [a for a, _ in syms]
def demangle(n):
    try: return subprocess.run(['llvm-cxxfilt-20'], input=n, capture_output=True, text=True).stdout.strip() or n
    except Exception: return n
for line in open(log, errors='replace'):
    if 'pila:' not in line: print(line.rstrip()); continue
    print(line.rstrip())
    for m in re.finditer(r'(\S+)\+0x([0-9a-fA-F]+)', line):
        mod, off = m.group(1), int(m.group(2), 16)
        if mod.lower() != 'tornadj.exe': print(f'      {mod}+0x{off:x}'); continue
        a = 0x140000000 + off; i = bisect.bisect_right(addrs, a) - 1
        print(f'      {demangle(syms[i][1]) if i >= 0 else "?"} +0x{a - addrs[i]:x}' if i >= 0 else f'      ? 0x{off:x}')

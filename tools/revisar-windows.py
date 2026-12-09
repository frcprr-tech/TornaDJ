#!/usr/bin/env python3
"""Busca rutas de Linux escritas a mano en el código («/usr/bin/…», «/proc/…», «/dev/…»…) que romperían algo en Windows.
Cada una debe estar dentro de un bloque #if JUCE_LINUX / ! JUCE_WINDOWS, o en la lista de permitidas
(tools/revisar-windows-permitidas.txt: archivo:texto  # motivo). Sale con error si encuentra alguna sin justificar."""
import os, re, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
allow = set()
af = os.path.join(root, 'tools/revisar-windows-permitidas.txt')
if os.path.exists(af):
    for l in open(af, encoding='utf-8'):
        l = l.split('#')[0].strip()
        if l: allow.add(l)
pat = re.compile(r'"(/(?:usr|bin|proc|dev|sys|tmp|etc)/[^"]*)"')
bad = []
for d, _, fs in os.walk(os.path.join(root, 'src')):
    for f in fs:
        if not f.endswith(('.cpp', '.h')): continue
        p = os.path.join(d, f); rel = os.path.relpath(p, os.path.join(root, 'src'))
        stack = []  # True si el bloque actual es solo de Linux
        for i, line in enumerate(open(p, encoding='utf-8', errors='replace'), 1):
            s = line.strip()
            if s.startswith('#if'):
                lin = bool(re.search(r'JUCE_LINUX|JUCE_BSD|! *JUCE_WINDOWS|ifndef _WIN32', s)) and 'JUCE_WINDOWS ||' not in s and '|| JUCE_WINDOWS' not in s
                win = bool(re.search(r'^#if\s+JUCE_WINDOWS\s*$|^#ifdef\s+_WIN32', s))
                stack.append([lin, win])
            elif s.startswith('#else') and stack: stack[-1] = [stack[-1][1], stack[-1][0]]
            elif s.startswith('#elif') and stack: stack[-1] = [False, False]
            elif s.startswith('#endif') and stack: stack.pop()
            if any(x[0] for x in stack): continue
            for m in pat.finditer(line):
                key = f'{rel}:{m.group(1)}'
                if key not in allow: bad.append(f'{rel}:{i}: {m.group(1)}')
for b in bad: print('  RUTA DE LINUX  ' + b)
print(f'{len(bad)} rutas sin justificar')
sys.exit(1 if bad else 0)

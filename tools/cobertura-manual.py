#!/usr/bin/env python3
"""Comprueba que el manual explique todo lo que se ve en TornaDJ.
Saca de las fuentes los textos de menús, botones, casillas y secciones de ajustes, y busca cada uno en el
manual (sin mayúsculas, acentos, «…», «▾» ni lo que va entre paréntesis). Sale con error si falta alguno
que no esté en la lista de excepciones (tools/cobertura-excepciones.txt, con el motivo)."""
import re, sys, os, unicodedata, html
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, 'src')
man = open(os.path.join(root, 'docs/manual/manual.html'), encoding='utf-8').read()
man = html.unescape(re.sub(r'<[^>]+>', ' ', man))
def norm(t, parens=True):
    t = unicodedata.normalize('NFD', t.lower())
    t = ''.join(c for c in t if unicodedata.category(c) != 'Mn')
    if parens: t = re.sub(r'\([^)]*\)', ' ', t)
    t = t.replace('(', ' ').replace(')', ' ')
    t = re.sub(r'[«»"“”…▾▸►•·:¿?¡!.,;]', ' ', t)
    return re.sub(r'\s+', ' ', t).strip()
mann = norm(man, parens=False) + ' | ' + norm(man)
pat = re.compile(r'(?:addItem|addSubMenu|addSectionHeader|setButtonText|addTab|addToggle|setTooltipTitle|drawText|drawFittedText|TextButton|ToggleButton)\s*\(\s*(?:[\w:]+\s*,\s*)?(?:T|juce::String::fromUTF8|U)?\s*\(?\s*"((?:[^"\\]|\\.){3,})"')
found = {}
for d, _, files in os.walk(src):
    for f in files:
        if not f.endswith('.cpp'): continue
        p = os.path.join(d, f)
        for i, line in enumerate(open(p, encoding='utf-8', errors='replace'), 1):
            lits = [m for m in pat.finditer(line)]
            if 'addItemList' in line: lits += list(re.finditer(r'T \("((?:[^"\\]|\\.){3,})"', line))
            for m in lits:
                label = m.group(1).encode().decode('unicode_escape').encode('latin-1', 'ignore').decode('utf-8', 'ignore')
                key = norm(label)
                words = key.split()
                # los textos largos de ayuda que se ven en pantalla se explican solos; los que terminan en «: » llevan un dato detrás
                if len(label) > 70 or '\\n' in m.group(1) or label.rstrip() != label and label.rstrip().endswith(':'): continue
                if len(words) == 0 or len(key) < 4 or re.fullmatch(r'[\d\s%x/+-]+', key): continue
                # lo esencial: hasta las 4 primeras palabras con contenido
                core = ' '.join(words[:4])
                found.setdefault(core, (label, os.path.relpath(p, root), i))
exc_file = os.path.join(root, 'tools/cobertura-excepciones.txt')
exc = set()
if os.path.exists(exc_file):
    for l in open(exc_file, encoding='utf-8'):
        l = l.split('#')[0].strip()
        if l: exc.add(' '.join(norm(l).split()[:4]))
missing = [(k, v) for k, v in sorted(found.items()) if k not in mann and k not in exc]
print(f'Textos de la interfaz: {len(found)} · en el manual: {len(found) - len(missing)} · faltan: {len(missing)}')
for k, (label, f, i) in missing:
    print(f'  FALTA  «{label}»  ({f}:{i})')
sys.exit(1 if missing else 0)

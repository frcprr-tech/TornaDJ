#!/usr/bin/env python3
"""Genera el índice alfabético del manual (capítulo 50) y pone un id a cada apartado que no lo tenga.
Entradas: los títulos de capítulos y apartados, y los términos del glosario. Se puede ejecutar las veces que haga falta."""
import re, os, unicodedata, html
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
p = os.path.join(root, 'docs/manual/manual.html')
s = open(p, encoding='utf-8').read()
s = re.sub(r'<!--INDICE-ALFABETICO-->.*?<!--FIN-INDICE-->', '<!--INDICE-ALFABETICO-->', s, flags=re.S)
def plain(t): return html.unescape(re.sub(r'<[^>]+>', '', t)).strip()
def key(t):
    t = unicodedata.normalize('NFD', t.lower()); t = ''.join(c for c in t if unicodedata.category(c) != 'Mn')
    return re.sub(r'^[^a-z0-9]+', '', t)
used = set(re.findall(r'id="([^"]+)"', s))
def slug(t):
    b = re.sub(r'[^a-z0-9]+', '-', key(t)).strip('-')[:40] or 'apartado'
    x, n = b, 2
    while x in used: x = f'{b}-{n}'; n += 1
    used.add(x); return x
def addid(m):
    tag, attrs, text = m.group(1), m.group(2), m.group(3)
    if 'id=' in attrs: return m.group(0)
    return f'<{tag}{attrs} id="{slug(plain(text))}">{text}</{tag}>'
s = re.sub(r'<(h3|h4)([^>]*)>(.*?)</\1>', addid, s)
entries = []
chapter = ''
for m in re.finditer(r'<(h2|h3|h4)[^>]*id="([^"]+)"[^>]*>(.*?)</\1>', s):
    tag, ident, text = m.groups(); t = plain(text)
    if tag == 'h2':
        chapter = re.match(r'(\d+)\.', t).group(1) if re.match(r'\d+\.', t) else ''
        t = re.sub(r'^\d+\.\s*', '', t)
    if not t or ident == 'indice-alfabetico': continue
    entries.append((t, ident, chapter))
gm = re.search(r'<h2 id="glosario">(\d+)\.', s)
glos_ch = gm.group(1) if gm else ''
g = re.search(r'<h2 id="glosario".*?</table>', s, re.S)
if g:
    for term in re.findall(r'<tr><td><b>(.*?)</b></td>', g.group(0)):
        entries.append((plain(term) + ' (glosario)', 'glosario', glos_ch))
seen = set(); out = {}
for t, i, c in sorted(entries, key=lambda e: key(e[0])):
    k = (key(t), i)
    if k in seen: continue
    seen.add(k)
    letter = key(t)[:1].upper() or '#'
    if letter.isdigit(): letter = '0–9'
    out.setdefault(letter, []).append(f'<li><a href="#{i}">{html.escape(t)}</a> <span class="pg">cap. {c}</span></li>')
parts = ['<!--INDICE-ALFABETICO-->', '<h2 id="indice-alfabetico">' + str(len(re.findall(r'<h2 id="(?!indice-alfabetico)[^"]+">\d+\.', s)) + 1) + '. Índice alfabético</h2>',
         '<p>Cada entrada lleva al apartado del manual. En el PDF también puedes buscar cualquier palabra con <kbd>Ctrl</kbd>+<kbd>F</kbd> y usar los marcadores del lector.</p>',
         '<div class="abc">' + ' '.join(f'<a href="#abc-{l}">{l}</a>' for l in out) + '</div>']
for l, items in out.items():
    parts.append(f'<h4 id="abc-{l}" class="abc-letra">{l}</h4><ul class="indice">' + ''.join(items) + '</ul>')
parts.append('<!--FIN-INDICE-->')
s = s.replace('<!--INDICE-ALFABETICO-->', '\n'.join(parts), 1)
if '.indice{' not in s:
    s = s.replace('</style>', '.indice{columns:2;column-gap:28px;list-style:none;padding-left:0;font-size:14px}.indice li{break-inside:avoid;margin:2px 0}.indice .pg{color:var(--soft);font-size:12px}.abc a{display:inline-block;margin:0 6px 6px 0;font-weight:700}.abc-letra{margin:18px 0 6px;border-bottom:1px solid var(--line)}\n</style>', 1)
open(p, 'w', encoding='utf-8').write(s)
print(sum(len(v) for v in out.values()), 'entradas')

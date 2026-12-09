#!/usr/bin/env python3
"""Numera los capítulos del manual en orden (1, 2, 3…) y pone al día todo lo que depende del número:
el índice de la izquierda, los enlaces «capítulo N» (según el apartado al que apuntan) y las menciones sueltas.
Ejecutar después de añadir o quitar un capítulo, y antes de tools/indice-alfabetico.py."""
import re, os, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
p = os.path.join(root, 'docs/manual/manual.html')
s = open(p, encoding='utf-8').read()
version = sys.argv[1] if len(sys.argv) > 1 else None
main_at = s.index('<main>')
h2 = list(re.finditer(r'<h2 id="([^"]+)">(\d+)\.\s*(.*?)</h2>', s[main_at:]))
new_of_id, old_to_new, n = {}, {}, 0
for m in h2:
    ident, old = m.group(1), int(m.group(2))
    if ident == 'indice-alfabetico': continue
    n += 1
    new_of_id[ident] = n
    old_to_new.setdefault(old, n)   # si había dos con el mismo número, la primera
index_num = n + 1
# capítulo al que pertenece cada id
chapter_of = {}
cur = None
for m in re.finditer(r'<h2 id="([^"]+)"|\sid="([^"]+)"', s[main_at:]):
    if m.group(1): cur = new_of_id.get(m.group(1), index_num if m.group(1) == 'indice-alfabetico' else cur); chapter_of[m.group(1)] = cur
    elif cur is not None: chapter_of.setdefault(m.group(2), cur)
# títulos de capítulo
def fix_h2(m):
    ident = m.group(1)
    num = index_num if ident == 'indice-alfabetico' else new_of_id[ident]
    return f'<h2 id="{ident}">{num}. {m.group(3)}</h2>'
body = re.sub(r'<h2 id="([^"]+)">(\d+)\.\s*(.*?)</h2>', fix_h2, s[main_at:])
# enlaces «capítulo N» y «cap. N»
body = re.sub(r'(<a href="#([^"]+)">)capítulo \d+(</a>)', lambda m: f'{m.group(1)}capítulo {chapter_of.get(m.group(2), "?")}{m.group(3)}' if m.group(2) in chapter_of else m.group(0), body)
# menciones sin enlace: «capítulo 14»
def plain(m):
    pre = body_pre[max(0, m.start() - 40):m.start()]
    return m.group(0)
parts = re.split(r'(<a href="#[^"]+">capítulo \d+</a>)', body)
for i in range(0, len(parts), 2):
    parts[i] = re.sub(r'(?<![#\w])capítulo (\d+)', lambda m: f'capítulo {old_to_new.get(int(m.group(1)), int(m.group(1)))}', parts[i])
body = ''.join(parts)
head = s[:main_at]
# índice de la izquierda
def fix_nav(m):
    ident = m.group(1)
    if ident == 'indice-alfabetico': return f'<a href="#{ident}">{index_num}. {m.group(3)}</a>'
    return f'<a href="#{ident}">{new_of_id.get(ident, m.group(2))}. {m.group(3)}</a>' if ident in new_of_id else m.group(0)
head = re.sub(r'<a href="#([^"]+)">(\d+)\.\s*([^<]*)</a>', fix_nav, head)
if version:
    head = re.sub(r'(<div class="brand"><img[^>]*>)TornaDJ [0-9.]+', r'\g<1>TornaDJ ' + version, head)
    body = re.sub(r'(<p class="lead">.*?Versión )[0-9.]+', r'\g<1>' + version, body, 1)
s = head + body
open(p, 'w', encoding='utf-8').write(s)
print(n, 'capítulos; índice alfabético =', index_num)

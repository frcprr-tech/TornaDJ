#!/usr/bin/env python3
"""Genera el manual en PDF: texto buscable, índice y referencias con enlaces, y marcadores (capítulos y apartados).
Uso: manual-pdf.py <salida.pdf> <versión>"""
import asyncio, sys, os
from playwright.async_api import async_playwright
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out, version = sys.argv[1], sys.argv[2]
async def main():
    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path='/usr/bin/google-chrome')
        pg = await b.new_page(viewport={'width': 1400, 'height': 900})
        await pg.goto('file://' + os.path.join(root, 'docs/manual/manual.html'))
        await pg.wait_for_timeout(800)
        # en el PDF, el índice del principio (la barra lateral) va como una página de contenido con enlaces
        await pg.evaluate("""() => {
            const nav = document.querySelector('nav'); const main = document.querySelector('main');
            const toc = document.createElement('section'); toc.id = 'indice-pdf';
            toc.innerHTML = '<h2 style="break-before:auto">Índice</h2>' + Array.from(nav.children).map(e =>
                e.tagName === 'A' ? '<div style="margin:3px 0 3px 18px"><a href="' + e.getAttribute('href') + '">' + e.textContent + '</a></div>'
              : e.tagName === 'B' ? '<div style="margin:12px 0 4px;font-weight:700">' + e.textContent + '</div>' : '').join('');
            const first = main.querySelector('p.part') || main.querySelector('h2');
            main.insertBefore(toc, first);
            const st = document.createElement('style');
            st.textContent = '#indice-pdf{break-after:page;font-size:14px} #indice-pdf a{text-decoration:none}';
            document.head.appendChild(st);
        }""")
        await pg.pdf(path=out, format='A4', print_background=True, outline=True, tagged=True,
                     margin={'top': '18mm', 'bottom': '18mm', 'left': '16mm', 'right': '16mm'},
                     display_header_footer=True, header_template='<span></span>',
                     footer_template='<div style="font-size:9px;width:100%;text-align:center;color:#777">Manual de TornaDJ ' + version + ' · página <span class="pageNumber"></span> de <span class="totalPages"></span></div>')
        await b.close()
asyncio.run(main())

#!/usr/bin/env python3
"""Склеивает страницу в ОДИН .html: подставляет prism.js и файлы <script type="text/prism" src="x.pr"> внутрь.
Такой файл открывается двойным кликом (file://), без сервера.   python3 prism-pack.py page.html [out.html]"""
import re, sys, os
src = sys.argv[1]; out = sys.argv[2] if len(sys.argv) > 2 else os.path.splitext(src)[0] + '.packed.html'
base = os.path.dirname(os.path.abspath(src))
html = open(src, encoding='utf-8').read()
def rd(p): return open(os.path.join(base, p), encoding='utf-8').read()
def js(m):
    return '<script>' + rd(m.group(1)).replace('</script', '<\\/script') + '</script>'
def pr(m):
    return '<script type="text/prism">\n' + rd(m.group(1)).replace('</script', '<\\/script') + '\n</script>'
html = re.sub(r'<script\s+src="([^"]+\.js)"\s*>\s*</script>', js, html)
html = re.sub(r'<script\s+type="text/prism"\s+src="([^"]+)"\s*>\s*</script>', pr, html)
open(out, 'w', encoding='utf-8').write(html)
print('written', out, len(html), 'bytes')

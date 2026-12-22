#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Usage: package.py <version>   (after build.sh)
# The archive carries the full name and version; the drawer inside is shorter, because Amiga file systems allow only
# 30 characters per name including ".info".
# Builds the LhA archive for the Amiga: texts in Latin-1, icons, commented source code.
import os, shutil, subprocess, sys
V = sys.argv[1]; A = 'GoodNewsScreenSaverAmiga-' + V; N = 'GoodNewsScreenSaver'; D = 'build/' + N; I = 'build/icons/'
shutil.rmtree(D, ignore_errors=True); os.makedirs(D + '/src')
subprocess.check_call([sys.executable, 'tools/make_icons.py', 'build/icons'])
shutil.copy('bin/GoodNews', D); shutil.copy(I + 'GoodNews.info', D)
for f in ('Install', 'LiesMich.txt', 'ReadMe.txt', 'feeds.txt'):
    open(D + '/' + f, 'wb').write(open('pkg/' + f, encoding='utf-8').read().encode('cp1252'))
for f in ('LICENSE', 'NOTICE'): shutil.copy(f, D)
shutil.copy(I + 'install.info', D + '/Install.info')
for f in ('LiesMich.txt', 'ReadMe.txt'): shutil.copy(I + 'doc.info', D + '/' + f + '.info')
for f in sorted(os.listdir('src')): shutil.copy('src/' + f, D + '/src')
os.makedirs(D + '/src/tools'); shutil.copy('tools/make_icons.py', D + '/src/tools'); shutil.copy('tools/lha.py', D + '/src/tools')
s = open('build.sh').read()
open(D + '/src/build.sh', 'w').write(s.replace('src/$f.c', '$f.c'))
shutil.copy(I + 'drawer.info', 'build/' + N + '.info')
sys.path.insert(0, 'tools'); import lha
files = [(N + '.info', 'build/' + N + '.info', 0)]
for root, _, names in os.walk(D):
    for f in sorted(names):
        p = os.path.join(root, f)
        files.append((os.path.relpath(p, 'build'), p, 0x40 if f == 'Install' else 0))   # 0x40: script bit
z = 'build/' + A + '.lha'
lha.pack(z, sorted(files))
print(z, os.path.getsize(z))

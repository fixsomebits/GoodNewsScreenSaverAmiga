#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small LhA packer: writes archives with the method -lh5- and level 0 headers, as used on the Amiga.

How -lh5- works: repeated text is replaced by a reference (length 3..256, distance up to 8192 bytes). The remaining
bytes, the lengths and the distances are then written with Huffman codes: frequent values get short codes. The data is
divided into blocks, each with its own code tables.
"""
import heapq, os, struct, time

DICT, MAXMATCH, THRESHOLD = 8192, 256, 3
NC, NP, NT = 510, 14, 19                      # number of symbols: bytes + lengths, distances, code lengths

def crc16(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8): crc = crc >> 1 ^ (0xA001 if crc & 1 else 0)
    return crc

class Bits:
    def __init__(self): self.out, self.acc, self.n = bytearray(), 0, 0
    def put(self, n, v):
        self.acc = self.acc << n | v; self.n += n
        while self.n >= 8: self.n -= 8; self.out.append(self.acc >> self.n & 255)
        self.acc &= (1 << self.n) - 1
    def done(self):
        if self.n: self.put(8 - self.n, 0)
        return bytes(self.out)

def huffman(freq):
    """returns (code lengths, codes, only symbol or None); no code is longer than 16 bits"""
    used = [i for i, f in enumerate(freq) if f]
    if len(used) < 2: return [0] * len(freq), [0] * len(freq), used[0] if used else 0
    f = list(freq)
    while True:
        heap = [(f[i], i, (i,)) for i in used]; heapq.heapify(heap)
        length = [0] * len(freq); k = len(freq)
        while len(heap) > 1:
            a, b = heapq.heappop(heap), heapq.heappop(heap)
            for i in a[2] + b[2]: length[i] += 1
            heapq.heappush(heap, (a[0] + b[0], k, a[2] + b[2])); k += 1
        if max(length) <= 16: break
        f = [(v + 1) // 2 for v in f]         # flatten the distribution and try again
    code, codes = 0, [0] * len(freq)
    for l in range(1, 17):
        for i in used:
            if length[i] == l: codes[i] = code; code += 1
        code <<= 1
    return length, codes, None

def tokens(d):
    """splits the data into bytes and (length, distance) references"""
    heads, i, n = {}, 0, len(d)
    def find(i):
        best, dist = 0, 0
        for j in reversed(heads.get(d[i:i + 3], ())[-64:]):
            if i - j > DICT: break
            l, m = 3, min(MAXMATCH, n - i)
            while l < m and d[j + l] == d[i + l]: l += 1
            if l > best: best, dist = l, i - j
            if l == m: break
        return best, dist
    def add(i): heads.setdefault(d[i:i + 3], []).append(i)
    while i < n:
        l, dist = find(i) if i + 3 <= n else (0, 0)
        add(i)
        if l >= THRESHOLD and l < 32 and i + 4 <= n and find(i + 1)[0] > l: l = 0   # the next position is better
        if l < THRESHOLD: yield d[i], 0; i += 1
        else:
            yield l - THRESHOLD + 256, dist
            for k in range(i + 1, i + l): add(k)
            i += l

def put_lengths(b, length, nbit, special):
    n = len(length)
    while n and not length[n - 1]: n -= 1
    b.put(nbit, n); i = 0
    while i < n:
        k = length[i]; i += 1
        if k <= 6: b.put(3, k)
        else: b.put(k - 3, (1 << (k - 3)) - 2)
        if i == special:
            while i < 6 and not length[i]: i += 1
            b.put(2, i - 3)

def runs(length):
    """code lengths of the main table as (symbol, extra bits, value); runs of zeros are shortened"""
    n = len(length)
    while n and not length[n - 1]: n -= 1
    out, i = [], 0
    while i < n:
        k = length[i]; i += 1
        if k: out.append((k + 2, 0, 0)); continue
        c = 1
        while i < n and not length[i]: i += 1; c += 1
        if c <= 2: out += [(0, 0, 0)] * c
        elif c <= 18: out.append((1, 4, c - 3))
        elif c == 19: out += [(0, 0, 0), (1, 4, 15)]
        else: out.append((2, 9, c - 20))
    return n, out

def lh5(d):
    b, t = Bits(), list(tokens(d))
    for s in range(0, len(t), 16000):
        blk = t[s:s + 16000]
        fc, fp = [0] * NC, [0] * NP
        for c, dist in blk:
            fc[c] += 1
            if dist: fp[(dist - 1).bit_length()] += 1
        b.put(16, len(blk))
        lc, cc, only = huffman(fc)
        if only is None:
            n, r = runs(lc)
            ft = [0] * NT
            for x in r: ft[x[0]] += 1
            lt, ct, o = huffman(ft)
            if o is None: put_lengths(b, lt, 5, 3)
            else: b.put(5, 0); b.put(5, o)
            b.put(9, n)
            for sym, eb, ev in r: b.put(lt[sym], ct[sym]); b.put(eb, ev)
        else: b.put(5, 0); b.put(5, 0); b.put(9, 0); b.put(9, only)
        lp, cp, o = huffman(fp)
        if o is None: put_lengths(b, lp, 4, -1)
        else: b.put(4, 0); b.put(4, o)
        for c, dist in blk:
            b.put(lc[c], cc[c])
            if dist:
                k = (dist - 1).bit_length()
                b.put(lp[k], cp[k])
                if k > 1: b.put(k - 1, (dist - 1) & ((1 << (k - 1)) - 1))
    return b.done()

def pack(archive, files):
    """files: list of (name in the archive, path, AmigaDOS protection bits)"""
    with open(archive, 'wb') as out:
        for name, path, prot in files:
            d = open(path, 'rb').read(); m = b'-lh5-'; z = lh5(d)
            if len(z) >= len(d): m, z = b'-lh0-', d     # not compressible: store
            t = time.localtime(os.path.getmtime(path))
            dos = (t.tm_year - 1980) << 25 | t.tm_mon << 21 | t.tm_mday << 16 | t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
            n = name.encode('latin-1')
            h = m + struct.pack('<IIIBBB', len(z), len(d), dos, prot, 0, len(n)) + n + struct.pack('<H', crc16(d))
            out.write(bytes([len(h), sum(h) & 255]) + h + z)
        out.write(b'\0')

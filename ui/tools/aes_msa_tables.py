#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Works out the tables in vendor/libsmb2/lib/aes128ccm-msa.c and prints them. Nothing runs this during a build.

The AES S-box as 16-entry byte shuffles, the method of Mike Hamburg, "Accelerating AES with Vector Permute Instructions"
(CHES 2009): a byte becomes two elements of GF(16), 1/x is worked out there, and the last step looks up two 4-bit indexes
whose XOR is any linear function of 1/x. Which field and which basis allow that is found by trying."""
from itertools import product
import sys

INFINITY = 0x80      # a shuffle gives 0 for an index with its top bit set


def times(a, b, poly, top):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a = (a << 1) ^ (poly if a & top else 0)
        b >>= 1
    return r


def aes(a, b):
    return times(a, b, 0x11b, 0x80)


def gf16(a, b):
    return times(a, b, 0x13, 8)


def tower(x, y, n):
    """In GF(16)[t]/(t^2+t+n)"""
    a, b, c, d = x >> 4, x & 15, y >> 4, y & 15
    ac = gf16(a, c)
    return (gf16(a, d) ^ gf16(b, c) ^ ac) << 4 | gf16(b, d) ^ gf16(ac, n)


def sbox(x):
    b = next((b for b in range(1, 256) if aes(x, b) == 1), 0)
    r = 0x63
    for i in range(5):
        r ^= (b << i | b >> (8 - i)) & 255
    return r


def solve(rows, values):
    """32 unknown bytes from equations over single bits; None if they contradict each other"""
    pivot = {}
    for r, v in zip(rows, values):
        while r:
            h = r.bit_length() - 1
            if h not in pivot:
                pivot[h] = r, v
                break
            r, v = r ^ pivot[h][0], v ^ pivot[h][1]
        else:
            if v:
                return None
    x = [0] * 32
    for h in sorted(pivot):
        r, x[h] = pivot[h]
        for k in range(h):
            if r >> k & 1:
                x[h] ^= x[k]
    return x


def look(table, i):
    return 0 if i & 0xc0 else table[i & 15]


def fields():
    """Every way to write an AES byte as a tower field element, as a list of 256"""
    for n in range(1, 16):
        if any(gf16(z, z) ^ z == n for z in range(16)):
            continue
        for g in range(2, 256):
            p = [1]
            for _ in range(8):
                p.append(tower(p[-1], g, n))
            if p[8] ^ p[4] ^ p[3] ^ p[1] ^ p[0]:
                continue
            phi = [0] * 256
            for x in range(256):
                for i in range(8):
                    if x >> i & 1:
                        phi[x] ^= p[i]
            if len(set(phi)) == 256:
                yield phi


def tables():
    inverse = [0] + [next(b for b in range(1, 16) if gf16(a, b) == 1) for a in range(1, 16)]
    linear = [sbox(x) ^ 0x63 for x in range(256)]
    for field in fields():
        for a, c, d in product(range(1, 16), range(1, 16), range(16)):
            phi = [gf16(c, v >> 4) << 4 | (v & 15) ^ gf16(d, v >> 4) for v in field]
            inv = [INFINITY] + inverse[1:]
            inva = [INFINITY] + [gf16(a, v) for v in inverse[1:]]
            rows, seen = [], set()
            for x in range(256):
                i, k = phi[x] >> 4, phi[x] & 15
                j, ak = i ^ k, look(inva, k)
                u, t = look(inv, look(inv, i) ^ ak) ^ j, look(inv, look(inv, j) ^ ak) ^ i
                seen.add((u, t))
                rows.append((0 if u & 0xc0 else 1 << (u & 15)) ^ (0 if t & 0xc0 else 1 << (16 + (t & 15))))
            out = solve(rows, linear) if len(seen) == 256 else None
            if not out:
                continue
            s1, s2 = solve(rows, [phi[v] for v in linear]), solve(rows, [phi[aes(2, v)] for v in linear])
            shift = [5 * i % 16 for i in range(16)]
            found = {"inv": inv, "inva": inva, "in_lo": phi[:16], "in_hi": [phi[x << 4] for x in range(16)],
                     "s1_u": s1[:16], "s1_t": s1[16:], "s2_u": s2[:16], "s2_t": s2[16:], "out_u": out[:16], "out_t": out[16:]}
            for k in range(4):
                found[f"mix{k}"] = [shift[i & 12 | (i + k) & 3] for i in range(16)]
            return found, phi[0x63]
    sys.exit("No field fits")


if __name__ == "__main__":
    found, constant = tables()
    for name, t in found.items():
        half = [", ".join(f"0x{v:02x}" for v in t[at:at + 8]) for at in (0, 8)]
        print(f"static const uint8_t {name}[16] = {{\n        {half[0]},\n        {half[1]},\n}};")
    print(f"#define PHI63 0x{constant:02x}")

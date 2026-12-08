#!/usr/bin/env python3
"""Savestate spike: compare guest memory dumps from eatlead_savestate.cpp.

diff_dumps.py A B [C]
  A, B: dumps from two runs at the same point. C (optional): a second dump from A's run a few seconds
  later, so the pages that change on their own while paused ("live") can be told apart from the pages
  that differ only between runs ("run-specific").
"""
import struct
import sys
from collections import defaultdict

import numpy as np

PAGE = 0x1000


def load(path):
    data = open(path, 'rb').read()
    assert data[:6] == b'EATSS1', path
    pos = 8
    regions, threads = {}, []
    while pos < len(data):
        kind, = struct.unpack_from('<I', data, pos)
        pos += 4
        if kind == 1:
            addr, size, prot, hb, ps = struct.unpack_from('<5I', data, pos)
            pos += 20
            regions[addr] = (size, prot, hb, ps, np.frombuffer(data, np.uint8, size, pos))
            pos += size
        else:
            tid, pcr, lo, hi, tls, kt, n = struct.unpack_from('<7I', data, pos)
            pos += 28
            name = data[pos:pos + n].decode(errors='replace')
            pos += n
            threads.append(dict(id=tid, pcr=pcr, lo=lo, hi=hi, tls=tls, kthread=kt, name=name))
    return regions, threads


def heap_name(hb):
    return {0x00000000: 'v0000 (4K)', 0x40000000: 'v4000 (64K)', 0x80000000: 'xex',
            0x90000000: 'v9000 (4K)', 0xA0000000: 'phys A000 (64K)', 0xC0000000: 'phys C000 (16M)',
            0xE0000000: 'phys E000 (4K)'}.get(hb, hex(hb))


def labeler(threads):
    spans = []
    for t in threads:
        if t['lo'] < t['hi']:
            spans.append((t['lo'], t['hi'], f"stack {t['name']}"))
        if t['pcr']:
            spans.append((t['pcr'], t['pcr'] + PAGE, f"pcr {t['name']}"))
        if t['tls']:
            spans.append((t['tls'], t['tls'] + 0x100, f"tls {t['name']}"))
        if t['kthread']:
            spans.append((t['kthread'], t['kthread'] + 0x200, f"kthread {t['name']}"))

    def label(addr):
        for lo, hi, what in spans:
            if lo <= addr < hi:
                return what
        return None
    return label


def page_diffs(a, b):
    """Byte-diff counts per 4K page of two equal-size arrays."""
    n = len(a)
    pad = (-n) % PAGE
    d = (a != b)
    if pad:
        d = np.concatenate([d, np.zeros(pad, bool)])
    return d.reshape(-1, PAGE).sum(axis=1)


def host_pointer_like(buf):
    """Little-endian 8-byte words that look like x86-64 user-space host pointers."""
    n = len(buf) // 8 * 8
    w = buf[:n].view('<u8')
    return int(((w >> 40) == 0x7f).sum() + (((w >> 44) == 0x5) | ((w >> 44) == 0x6)).sum())


def main():
    ra, ta = load(sys.argv[1])
    rb, tb = load(sys.argv[2])
    rc = load(sys.argv[3])[0] if len(sys.argv) > 3 else None
    label = labeler(ta)

    only_a = sorted(set(ra) - set(rb))
    only_b = sorted(set(rb) - set(ra))
    common = sorted(set(ra) & set(rb))
    size_mismatch = [x for x in common if ra[x][0] != rb[x][0]]
    print(f"regions: A {len(ra)}, B {len(rb)}, common start {len(common)}, "
          f"only A {len(only_a)}, only B {len(only_b)}, size differs {len(size_mismatch)}")
    tot = defaultdict(lambda: [0, 0, 0])
    for x in only_a:
        tot[heap_name(ra[x][2])][1] += ra[x][0]
    for x in only_a[:20]:
        print(f"  only A {x:08x} +{ra[x][0]:x} {heap_name(ra[x][2])}")
    for x in only_b[:20]:
        print(f"  only B {x:08x} +{rb[x][0]:x} {heap_name(rb[x][2])}")
    for x in size_mismatch[:20]:
        print(f"  size {x:08x} A +{ra[x][0]:x} B +{rb[x][0]:x} {heap_name(ra[x][2])}")

    # Per heap: bytes compared, pages differing, bytes differing; with C, how many of those differing
    # pages also changed on their own in run A (live) and how many did not (run-specific).
    heap_stats = defaultdict(lambda: dict(bytes=0, pages=0, dpages=0, dbytes=0, live=0, runspec=0,
                                          runspec_bytes=0))
    runs = []  # contiguous differing page runs: (start, end, bytes_diff, live_pages, heap)
    label_stats = defaultdict(lambda: [0, 0])
    hostptr_pages = 0
    for x in common:
        sa, pa, hb, ps, da = ra[x]
        sb, _, _, _, db = rb[x]
        if sa != sb:
            continue
        hs = heap_stats[heap_name(hb)]
        hs['bytes'] += sa
        pd = page_diffs(da, db)
        hs['pages'] += len(pd)
        live = None
        if rc is not None and x in rc and rc[x][0] == sa:
            live = page_diffs(da, rc[x][4]) > 0
        cur = None
        for i, n in enumerate(pd):
            addr = x + i * PAGE
            if n:
                hs['dpages'] += 1
                hs['dbytes'] += int(n)
                is_live = bool(live[i]) if live is not None else False
                if is_live:
                    hs['live'] += 1
                else:
                    hs['runspec'] += 1
                    hs['runspec_bytes'] += int(n)
                lab = label(addr)
                if lab:
                    label_stats[lab.split(' ')[0]][0] += 1
                    label_stats[lab.split(' ')[0]][1] += int(n)
                pg = da[i * PAGE:(i + 1) * PAGE]
                if host_pointer_like(pg.copy()):
                    hostptr_pages += 1
                if cur and cur[1] == addr:
                    cur[1] = addr + PAGE
                    cur[2] += int(n)
                    cur[3] += int(is_live)
                else:
                    if cur:
                        runs.append(tuple(cur))
                    cur = [addr, addr + PAGE, int(n), int(is_live), heap_name(hb)]
            elif cur:
                runs.append(tuple(cur))
                cur = None
        if cur:
            runs.append(tuple(cur))

    print("\nper heap (common, same-size regions):")
    print(f"  {'heap':18} {'MiB':>7} {'pages':>8} {'diff pg':>8} {'diff B':>11} {'live pg':>8} "
          f"{'runspec pg':>10} {'runspec B':>11}")
    for h, s in sorted(heap_stats.items()):
        print(f"  {h:18} {s['bytes'] / 2**20:7.1f} {s['pages']:8} {s['dpages']:8} {s['dbytes']:11} "
              f"{s['live']:8} {s['runspec']:10} {s['runspec_bytes']:11}")
    print("\ndiffering pages by thread-owned kind (pages, bytes):",
          {k: tuple(v) for k, v in label_stats.items()})
    print(f"differing pages holding host-pointer-like words: {hostptr_pages}")
    print(f"\nthreads A {len(ta)}, B {len(tb)}")
    tbm = {t['id']: t for t in tb}
    for t in ta:
        o = tbm.get(t['id'])
        same = o and all(o[k] == t[k] for k in ('pcr', 'lo', 'hi', 'tls', 'kthread'))
        print(f"  {t['name'][:40]:40} id {t['id']:3} pcr {t['pcr']:08x} stack {t['lo']:08x}-{t['hi']:08x}"
              f" tls {t['tls']:08x} kthread {t['kthread']:08x} {'same in B' if same else 'DIFFERS in B'}")

    runs.sort(key=lambda r: -r[2])
    print(f"\n{len(runs)} differing page runs; the 60 with most differing bytes:")
    for start, end, n, livep, h in runs[:60]:
        pages = (end - start) // PAGE
        print(f"  {start:08x}-{end:08x} {pages:5} pg {n:9} B live {livep:4} {h:16} {label(start) or ''}")


if __name__ == '__main__':
    main()

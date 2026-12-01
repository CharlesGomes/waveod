"""The Lab8 effect library under waveod, in the ARM emulator: every Lab8 effect and GP-200 cabinet plays.

    python tools/check_lab8.py out/wv-lab8-app.bin --elf out/wv-lab8-app.elf [--only NAME] [--stock STOCK.bin]

The firmware is built over a Lab8 image (tools/mkfw.py LAB8.bin ...: the Lab8 effect library, its IR directory
with the 9 GP-200 cabinets and 20 Clone entries). The script finds the effects that the Lab8 library adds to the
original's (ids missing from STOCK.bin, the official V1.2.2), then for each one, and for each GP-200 cabinet,
stores a preset with that block alone at its defaults (after the empty preset of tools/check_blocks.py), loads it
over USB like waveod Studio, plays a tone and checks:

  - describe names the block (it resolved: not AUSENTE, not the menu's first effect);
  - no fault in the firmware;
  - the output is finite and not silent (the dynamics with a gate may close: reported, not failed);
  - instructions per block against the empty preset (the emulator's, not the pedal's cycles).

The Lab8 effects with id 0x..F4/F6/F7.. were ported to the stock app by the Lab8 author; some may depend on
the Lab8 app (Hammy's momentary ramp is the app's, its knobs 4-6 are only read by it).
"""
import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'studio'))
import check_blocks as cb                                   # noqa: E402
import check_editor as ce                                   # noqa: E402
import emu                                                  # noqa: E402
from waveod_studio import wvpreset                          # noqa: E402
from waveod_studio.protocol import Pedal                    # noqa: E402

MENU_CAB = 5
GP200_IDS = [0x0AF70000 + n for n in range(1, 10)]
GATED = ('gate', 'swell')                                   # may stay closed on a steady 0.2 tone: not a failure


def library(path):
    """{id: (menu, name, {knob: default})} of the effect library (section 1) of a FRMW file"""
    d = open(path, 'rb').read()
    off, size = struct.unpack_from('<II', d, 0x38)
    s = d[0x30 + off:0x30 + off + size]
    ncat = struct.unpack_from('<I', s, 0x14)[0]
    out = {}
    for m in range(ncat):
        lo = struct.unpack_from('<I', s, 0x18 + 4 * m)[0]
        for k in range(struct.unpack_from('<I', s, lo)[0]):
            eo = struct.unpack_from('<I', s, lo + 4 + 4 * k)[0]
            _, _, id_, _, np_ = struct.unpack_from('<IIIiB', s, eo)
            name_off = struct.unpack_from('<H', s, eo + 20)[0]
            strs = eo + 24 + np_ * 24
            name = s[strs + name_off:s.index(b'\0', strs + name_off)].decode('latin1')
            knobs = {}
            for j in range(np_):
                q = eo + 24 + j * 24
                dflt, idx = struct.unpack_from('<f', s, q + 16)[0], s[q + 20]
                knobs[idx] = dflt
            out[id_] = (m, name, knobs)
    return out


def ir_names(path):
    """{id: name} of the IR directory (section 2) of a FRMW file"""
    d = open(path, 'rb').read()
    off, size = struct.unpack_from('<II', d, 0x40)
    s = d[0x30 + off:0x30 + off + size]
    out = {}
    for i in range(s[10]):
        e = s[0x10 + 0x48 * i:0x58 + 0x48 * i]
        out[struct.unpack_from('<I', e, 4)[0]] = e[8:24].split(b'\0')[0].split(b'\xff')[0].decode('latin1')
    return out


def with_block(data, menu, id_, knobs):
    """the empty preset `data` with one block in slot 0"""
    pr = wvpreset.Preset.decode(data)
    k = [0.0] * wvpreset.KNOBS
    for i, v in knobs.items():
        if i < wvpreset.KNOBS:
            k[i] = float(v)
    body = struct.pack('<BBbhIB', 0, 1, menu, 0, id_, wvpreset.KNOBS) + struct.pack('<15f', *k)
    pr.chunks = [(t, b) for t, b in pr.chunks if not (t == wvpreset.SLOT and b[0] == 0)]
    pr.chunks.append((wvpreset.SLOT, body))
    main = bytearray(pr.chunk(wvpreset.MAIN))
    main[6] = 1
    main[7] = 0
    pr.set_chunk(wvpreset.MAIN, main)
    pr.name = 'LAB8'
    return pr.encode()


def rms(x):
    return math.sqrt(sum(v * v for v in x) / len(x)) if x else 0.0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('fw')
    ap.add_argument('--elf', default=os.path.join(emu.ROOT, 'build', 'fw', 'waveod.elf'))
    ap.add_argument('--stock', default=os.path.join(emu.ROOT, 'blobs', 'QME-200_FW_USB_V1.2.2.bin'))
    ap.add_argument('--only', help='only the effects whose name contains this text')
    ap.add_argument('--start', type=int, default=0, help='skip the first START cases')
    a = ap.parse_args()

    lab8, stock = library(a.fw), library(a.stock)
    cases = [(m, id_, name, knobs) for id_, (m, name, knobs) in sorted(lab8.items(), key=lambda e: (e[1][0], e[0]))
             if id_ not in stock]
    cab_knobs = lab8[0x0A000000][2] if 0x0A000000 in lab8 else {1: 100.0}
    irs = ir_names(a.fw)
    cases += [(MENU_CAB, id_, irs.get(id_, '?'), cab_knobs) for id_ in GP200_IDS]
    if a.only:
        cases = [c for c in cases if a.only.lower() in c[2].lower()]
    cases = cases[a.start:]
    print('%d cases: %d Lab8 effects, %d GP-200 cabinets' % (len(cases), len(lab8) - len(stock), len(GP200_IDS)))

    w = ce.Waveod(a.fw, a.elf, None)
    p = Pedal(transport=cb.Transport(w), timeout=60)
    play = cb.Player(w)
    _, data = p.get(0)
    base = cb.empty(data)
    p.put(cb.EMPTY, base)
    ref_l, ref_r, ref_cost = play.run(p, cb.EMPTY, count=True)
    cb.check(rms(ref_l) > 0.001, 'reference (no blocks): rms %.4f, %d instructions per block' % (rms(ref_l), ref_cost))

    slot = 21
    for menu, id_, name, knobs in cases:
        p.put(slot, with_block(base, menu, id_, knobs))
        _, blocks = p.describe(slot)
        got = blocks[0].name if blocks else '(none)'
        left, right, cost = play.run(p, slot, count=True)
        finite = all(math.isfinite(v) for v in left + right)
        level = max(rms(left), rms(right))
        silent = level < 1e-4
        gated = any(g in name.lower() for g in GATED)
        ok = got == name and finite and (not silent or gated)
        cb.check(ok, '%-2d %08x %-18s describe "%s", rms %.4f%s, +%d instructions' %
                 (menu, id_, name, got, level, ' (silent: gate)' if silent and gated else '', cost - ref_cost))
    print('%d failures' % cb.failures)
    sys.exit(1 if cb.failures else 0)


if __name__ == '__main__':
    main()

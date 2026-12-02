"""A preset of our Lab8-based firmware read by waveod, end to end in the ARM emulator (fw/lab8_import.c).

    python tools/check_lab8_presets.py FW.bin --elf FW.elf [--stock STOCK.bin]

The record comes from the host tests (tests/test_lab8.c: factory preset 01A with CTRL 5 on stomp A, six scenes with
1, 2, 5 and 6 captured, D and BANK + as a block and CTRL 6 in scene mode, a parallel section), written as the
original firmware writes it: the original's own store code (tools/check_store.py, in Unicorn) formats a blank record
store and writes it as record 2 (place 01A). The firmware then starts on that store; over USB, like waveod Studio,
the preset is read (get, describe), loaded and played:

  - six scenes, two scene parameters, scene 1 active;
  - CTRL 5 on stomp A, scene mode D = a block, BANK + = CTRL 6 (the fork runs CTRL 5 / 6 with the preset's masks);
  - parallel routing;
  - it loads and plays without a fault.
"""
import argparse
import math
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'studio'))
import check_blocks as cb                                   # noqa: E402
import check_editor as ce                                   # noqa: E402
import check_store as cs                                    # noqa: E402
import emu                                                  # noqa: E402
from waveod_studio import wvpreset                          # noqa: E402
from waveod_studio.protocol import Pedal                    # noqa: E402

CK_A, CK_D, CK_BANK_UP = 0, 3, 5
CM_STOMP, CM_SCENE = 2, 4
CA_FN, CA_BLOCK = 1, 2
FSF_CTRL5, FSF_CTRL6 = 0x24, 0x25


def record(fw):
    """the test's record (tests/test_lab8.c), exported by the host tests"""
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, 'lab8.rec')
        tests = os.path.join(emu.ROOT, 'build', 'host', 'waveod-tests')
        subprocess.run([tests, fw], env=dict(os.environ, WAVEOD_LAB8_RECORD=path), capture_output=True)
        if not os.path.exists(path):
            sys.exit('the host tests did not write the record (build/host/waveod-tests)')
        return open(path, 'rb').read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('fw')
    ap.add_argument('--elf', default=os.path.join(emu.ROOT, 'build', 'fw', 'waveod.elf'))
    ap.add_argument('--stock', default=os.path.join(emu.ROOT, 'blobs', 'QME-200_FW_USB_V1.2.2.bin'))
    a = ap.parse_args()

    rec = record(a.fw)
    stock = cs.Stock(a.stock)
    stock.open(b'\xff' * cs.SIZE)
    stock.write(2, rec)
    cb.check(stock.read(2, len(rec)) == rec, 'the original\'s store code wrote the %d-byte record' % len(rec))

    w = ce.Waveod(a.fw, a.elf, {cs.STORE: bytes(stock.store)})
    p = Pedal(transport=cb.Transport(w), timeout=60)
    origin, data = p.get(0)
    pr = wvpreset.Preset.decode(data)
    sc = pr.scenes()
    chain = pr.chain()
    s0, s1 = chain[0].slot, chain[1].slot
    cb.check(len(sc['scenes']) == 6 and len(sc['params']) == 2 and sc['active'] == 0,
             'place 01A: %d scenes, %d scene parameters, scene %d active' %
             (len(sc['scenes']), len(sc['params']), sc['active'] + 1))
    cb.check(not sc['scenes'][1]['on'].get(s0, True) and sc['scenes'][0]['on'].get(s0, False) is not None,
             'scene 2 has block %d off' % s0)
    cb.check(pr.route_mode() == 'paralelo', 'routing: %s' % pr.route_mode())

    table, blocks = p.describe(0)

    def has(key, mode, action, slot=None, arg=None):
        return any(l.key == key and l.modes & mode and l.action == action and (slot is None or l.slot == slot)
                   and (arg is None or l.arg == arg) for l in table.links)
    cb.check(has(CK_A, CM_STOMP, CA_FN, arg=FSF_CTRL5), 'stomp A = CTRL 5 (the fork runs it)')
    cb.check(has(CK_D, CM_SCENE, CA_BLOCK, slot=s1) and has(CK_BANK_UP, CM_SCENE, CA_FN, arg=FSF_CTRL6),
             'scene mode D = block %d, BANK + = CTRL 6' % s1)

    play = cb.Player(w)
    p.put(cb.EMPTY, cb.empty(data))
    left, right, cost = play.run(p, 0, count=True)
    level = max(math.sqrt(sum(v * v for v in x) / len(x)) for x in (left, right))
    cb.check(all(math.isfinite(v) for v in left + right) and level > 1e-3,
             'plays: rms %.4f, %d instructions per block' % (level, cost))
    print('%d failures' % cb.failures)
    sys.exit(1 if cb.failures else 0)


if __name__ == '__main__':
    main()

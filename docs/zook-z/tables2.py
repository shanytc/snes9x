# Every RST 30 jump-table entry in Zook Z (USA) -> bank, paired index-by-index
# with the Taiwanese twin table (same entries, plain bank byte instead of the
# 4-byte chip code). Where the address fields survive the port they are printed
# as a check.
import json

U = open("Zook Z (USA) (Unl).gbc", 'rb').read()
T = open("Luke Yingxiong Z (Taiwan) (Unl).gbc", 'rb').read()


def w16(d, o):
    return d[o] | (d[o + 1] << 8)


# (USA base, USA stride, TW base) -- twins located by the earlier alignment
PAIRS = [(0x0D16, 6, 0x0B73), (0x142A, 6, 0x11B3), (0x272F, 6, 0x2429),
         (0x37ED, 8, 0x3551), (0x3914, 6, 0x3644), (0x39B4, 6, 0x36B1),
         (0x3A29, 6, 0x36F4)]

codes = {}
for ubase, ustride, tbase in PAIRS:
    tstride = 1 + (ustride - 4)
    print('USA %04X (stride %d)  <->  TW %04X (stride %d)' % (ubase, ustride, tbase, tstride))
    for k in range(40):
        uo = ubase + ustride * k
        to = tbase + tstride * k
        code = bytes(U[uo:uo + 4]); bank = T[to]
        ua = [w16(U, uo + 4 + 2 * i) for i in range((ustride - 4) // 2)]
        ta = [w16(T, to + 1 + 2 * i) for i in range((tstride - 1) // 2)]
        if bank >= 0x40: print('   stop at %2d (bank byte %02X)' % (k, bank)); break
        if not all(0x4000 <= a <= 0x7FFF for a in ua): print('   stop at %2d (addr %s)' % (k, ['%04X' % a for a in ua])); break
        mark = 'ok ' if ua == ta else 'addr differs'
        codes.setdefault(code[:3].hex(), set()).add(bank)
        print('   %2d code %s -> bank %02X  usa %s tw %s  %s'
              % (k, code.hex(), bank, ['%04X' % a for a in ua], ['%04X' % a for a in ta], mark))

conf = {k: sorted(v) for k, v in codes.items() if len(v) > 1}
print('distinct codes %d, conflicts %s' % (len(codes), conf))
json.dump({k: sorted(v)[0] for k, v in codes.items() if len(v) == 1}, open('tablecodes.json', 'w'))

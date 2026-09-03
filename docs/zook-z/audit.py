# Which Zook Z bank codes are confirmed, and by what?
#   call   - USA "RST20 <code> CALL/JP nnnn" pairs with twin "LD A,bb / RST20 / CALL/JP nnnn"
#   table  - jump-table entry whose address fields are byte-identical in both builds
#   stride4- stride-4 code table paired index-wise with the twin's stride-1 bank table
# Anything else rests on block alignment alone and is worth a manual look.
import re, json

U = open("Zook Z (USA) (Unl).gbc", 'rb').read()
T = open("Luke Yingxiong Z (Taiwan) (Unl).gbc", 'rb').read()


def where(o):
    return '%02X:%04X' % (o >> 14, (o & 0x3fff) + (0x4000 if o >= 0x4000 else 0))


def w16(d, o):
    return d[o] | (d[o + 1] << 8)


src = open('C:/Users/shany/Projects/snes9x-latest/sgb/gb_mbc.cpp', 'rb').read().decode()
a = src.index('static const VfzBankCode kVfzBankCodes[] = {'); b = src.index('};', a)
cur = {}
for m in re.finditer(r'\{ 0x(..), 0x(..), 0x(..), 0x(..) \}', src[a:b]):
    cur[''.join(m.groups()[:3]).lower()] = int(m.group(4), 16)

conf = {}

# (1) call-target anchoring
tw = {}
for m in re.finditer(rb'\x3e(.)\xe7([\xcd\xc3])(..)', T):
    if m.group(1)[0] >= 0x40: continue
    tw.setdefault((m.group(2)[0], w16(T, m.start() + 4), m.start() >> 14), set()).add(m.group(1)[0])
for m in re.finditer(rb'\xe7(....)([\xcd\xc3])(..)', U):
    o = m.start(); tgt = w16(U, o + 6)
    if not (0x4000 <= tgt <= 0x7FFF): continue
    bk = o >> 14
    got = tw.get((m.group(2)[0], tgt, bk), set()) | (tw.get((m.group(2)[0], tgt, 0), set()) if bk else set())
    if len(got) == 1: conf.setdefault(m.group(1)[:3].hex(), set()).add(('call', next(iter(got))))

# (2) address-verified jump tables
PAIRS = [(0x0D16, 6, 0x0B73), (0x142A, 6, 0x11B3), (0x272F, 6, 0x2429), (0x37ED, 8, 0x3551),
         (0x3914, 6, 0x3644), (0x39B4, 6, 0x36B1), (0x3A29, 6, 0x36F4), (0x0E44, 10, 0x0C51)]
for ub, us, tb in PAIRS:
    ts = 1 + (us - 4)
    for k in range(40):
        uo = ub + us * k; to = tb + ts * k
        bank = T[to]
        if bank >= 0x40: break
        ua = [w16(U, uo + 4 + 2 * i) for i in range((us - 4) // 2)]
        ta = [w16(T, to + 1 + 2 * i) for i in range((ts - 1) // 2)]
        if not all(0x4000 <= x <= 0x7FFF for x in ua): break
        if ua != ta: continue                       # banks 30/31 moved; index pairing only
        conf.setdefault(bytes(U[uo:uo + 3]).hex(), set()).add(('table', bank))

# (3) stride-4 code tables against the twin's stride-1 table
for ub in (0x1676, 0x2148):
    for k in range(15):
        conf.setdefault(bytes(U[ub + 4 * k:ub + 4 * k + 3]).hex(), set()).add(('stride4', T[0x13ED + k]))

bad = {c: v for c, v in conf.items() if len({b for _, b in v}) > 1}
print('codes in table: %d | confirmed: %d | internally inconsistent: %s' % (len(cur), len(conf), bad))
for c, v in conf.items():
    if c in cur and cur[c] not in {b for _, b in v}:
        print('DISAGREE %s table=%02X evidence=%s' % (c, cur[c], [(k, '%02X' % b) for k, b in v]))

# where does each unconfirmed code get used?
sites = {}
for m in re.finditer(rb'\xe7(....)', U):
    sites.setdefault(m.group(1)[:3].hex(), []).append(where(m.start()))
un = [c for c in cur if c not in conf]
print('\nunconfirmed %d:' % len(un))
for c in sorted(un):
    print('   %s -> %02X   inline sites %s' % (c, cur[c], sites.get(c, [])[:4]))

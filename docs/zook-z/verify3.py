# Verify the remaining Zook Z bank codes (inline sites in bank 0) against the
# twin. Bank-0 addresses moved between the two builds, so operands pointing into
# $0000-$3FFF are masked while banked/RAM operands ($4000+) are kept -- those are
# identical in both builds and make the anchor discriminating. The match must be
# unique inside a window around the aligned position.
import re, json, difflib

U = open("Zook Z (USA) (Unl).gbc", 'rb').read()
T = open("Luke Yingxiong Z (Taiwan) (Unl).gbc", 'rb').read()

L = [1] * 256
for op in (0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,
           0x18,0x20,0x28,0x30,0x38,0xE0,0xF0,0xE8,0xF8,0xCB,0x10): L[op] = 2
for op in (0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA): L[op] = 3
LU = L[:]; LU[0xE7] = 5
ABS16 = {0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA}


def where(o):
    return '%02X:%04X' % (o >> 14, (o & 0x3fff) + (0x4000 if o >= 0x4000 else 0))


def tok(d, p, tab, usa):
    op = d[p]; l = tab[op]; b = bytes(d[p:p + l])
    if op in ABS16 and l == 3:
        v = b[1] | (b[2] << 8)
        if v < 0x4000: b = bytes([op, 0, 0])        # bank-0 target: moved between builds
    elif op in (0x18, 0x20, 0x28, 0x30, 0x38):
        b = bytes([op, 0])                          # relative jumps shift too
    return b, l


def anchor(d, o, k, tab, usa):
    out = []; p = o; end = ((o >> 14) + 1) * 0x4000
    for _ in range(k):
        if p + 3 > end: return None
        op = d[p]
        if usa and op == 0xE7: break
        if (not usa) and op == 0x3E and p + 2 < end and d[p + 2] == 0xE7: break
        b, l = tok(d, p, tab, usa); out.append(b); p += l
    return tuple(out) if len(out) >= 3 else None


# rough bank-0 alignment, to bound the search
def norm(b, usa):
    op = b[0]
    if usa and op == 0xE7: return b'\xe7'
    if len(b) == 3 and op != 0xE7: return bytes([op, 0, 0])
    if op in (0x18, 0x20, 0x28, 0x30, 0x38): return bytes([op, 0])
    if op == 0x3E: return b'\x3e'
    return bytes(b)


def sweep(d, usa):
    offs = []; ns = []; p = 0; tab = LU if usa else L
    while p < 0x4000:
        op = d[p]
        merged = (not usa) and op == 0x3E and p + 2 < 0x4000 and d[p + 2] == 0xE7
        l = 3 if merged else tab[op]
        offs.append(p); ns.append(b'\xe7' if merged else norm(d[p:p + l], usa)); p += l
    return offs, ns


uo, un = sweep(U, True); to, tn = sweep(T, False)
OPS = difflib.SequenceMatcher(None, un, tn, autojunk=False).get_opcodes()


def approx(off):
    i = max(k for k, o in enumerate(uo) if o <= off)
    for tag, i1, i2, j1, j2 in OPS:
        if i1 <= i < i2:
            return to[min((j1 + (i - i1)) if tag == 'equal' else j1, len(to) - 1)]
    return None


TWSW = [(m.start(), m.group(1)[0]) for m in re.finditer(rb'\x3e(.)\xe7', T[:0x4000]) if m.group(1)[0] < 0x40]

src = open('C:/Users/shany/Projects/snes9x-latest/sgb/gb_mbc.cpp', 'rb').read().decode()
a = src.index('static const VfzBankCode kVfzBankCodes[] = {'); b = src.index('};', a)
cur = {}
for m in re.finditer(r'\{ 0x(..), 0x(..), 0x(..), 0x(..) \}', src[a:b]):
    cur[''.join(m.groups()[:3]).lower()] = int(m.group(4), 16)

agree = 0; fixes = {}; amb = 0
for m in re.finditer(rb'\xe7(....)', U[:0x4000]):
    o = m.start(); code = m.group(1)[:3].hex()
    if code not in cur: continue
    ap = approx(o)
    if ap is None: continue
    found = None
    for k in (7, 6, 5, 4):
        ua = anchor(U, o + 5, k, LU, True)
        if not ua: continue
        hits = set()
        for so, bank in TWSW:
            if abs(so - ap) > 500: continue
            ta = anchor(T, so + 3, len(ua), L, False)
            if ta == ua: hits.add(bank)
        if len(hits) == 1: found = next(iter(hits)); break
        if len(hits) > 1: amb += 1; break
    if found is None: continue
    if cur[code] != found:
        print('WRONG %s %s: table %02X, twin says %02X' % (where(o), code, cur[code], found))
        fixes[code] = found
    else:
        agree += 1

print('agree %d | wrong %d | ambiguous %d' % (agree, len(fixes), amb))
json.dump(fixes, open('bankfixes3.json', 'w'))

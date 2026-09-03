# Zook Z (USA): the (sequence -> reply) truth table.
#
# Sequence: replay the transaction the way the mapper sees it. Each transaction
# starts at the DI that opens it; a read closes the sequence and the $31 written
# right after a read is the terminator, so a second read in the same DI block
# keys on just the bytes written between the two reads.
# Reply: the site's own `cp`, else the constant the Taiwanese twin loads into
# the same consumer, else a hand-checked override.
import re, json, difflib

U = open("Zook Z (USA) (Unl).gbc", 'rb').read()
T = open("Luke Yingxiong Z (Taiwan) (Unl).gbc", 'rb').read()

L = [1] * 256
for op in (0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,
           0x18,0x20,0x28,0x30,0x38,0xE0,0xF0,0xE8,0xF8,0xCB,0x10): L[op] = 2
for op in (0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA): L[op] = 3
LU = L[:]; LU[0xE7] = 5


def where(o):
    return '%02X:%04X' % (o >> 14, (o & 0x3fff) + (0x4000 if o >= 0x4000 else 0))


def rom(bank, addr):
    return addr if addr < 0x4000 else bank * 0x4000 + (addr - 0x4000)


def dec(d, a, b, tab):
    out = []; p = a
    while p < b:
        if p + tab[d[p]] > b: return None
        out.append((p, d[p:p + tab[d[p]]])); p += tab[d[p]]
    return out if p == b else None


def window(o, n=200):
    best = None
    for s in range(max(o - n, (o >> 14) * 0x4000), o):
        r = dec(U, s, o, LU)
        if r and len(r) >= 4 and (best is None or len(r) > len(best)): best = r
    return best or []


def fwd(d, o, k, tab):
    out = []; p = o
    for _ in range(k):
        if p >= len(d): break
        out.append((p, d[p:p + tab[d[p]]])); p += tab[d[p]]
    return out


# senders copy C bytes HL->DE; register both the body and the "LD DE,$7x80" head
SEND = set()
for m in re.finditer(rb'\x2a\x12\x0d\x20\xfb\xc9', U):
    o = m.start(); bank = o >> 14
    SEND.add(((o & 0x3fff) + (0x4000 if o >= 0x4000 else 0), bank))
    if o >= 3 and U[o - 3] == 0x11 and U[o - 2] == 0x80 and 0x70 <= U[o - 1] <= 0x7f:
        SEND.add((((o - 3) & 0x3fff) + (0x4000 if o - 3 >= 0x4000 else 0), bank))


def replay(o):
    """The bytes the mapper holds when the read at `o` happens."""
    ins = window(o); bank = o >> 14
    for k in range(len(ins) - 1, -1, -1):            # start at the transaction's DI
        if ins[k][1][0] == 0xF3: ins = ins[k:]; break
    buf = []; after = False
    tabp = None; cnt = None; lasta = None; pend = None
    for p, b in ins:
        op = b[0]
        if op == 0x21:
            v = b[1] | (b[2] << 8)
            tabp = None if ((v & 0xFF) == 0x80 and 0x7080 <= v <= 0x7F80) else rom(bank, v)
        elif op == 0x0E:
            cnt = b[1]
        elif op == 0x3E:
            lasta = b[1]
        elif op == 0x2A:                              # LD A,(HL+)
            if tabp is not None: pend = U[tabp]; tabp += 1
        elif op == 0x36:                              # LD (HL),imm
            if after:
                after = False; buf = []
                if b[1] == 0x31: continue
            buf.append(b[1])
        elif op == 0x12:                              # LD (DE),A
            v = pend if pend is not None else lasta
            if v is None: continue
            if after:
                after = False; buf = []
                if v == 0x31:
                    pend = None; lasta = None; continue
            buf.append(v)
            if pend is not None: pend = None
            else: lasta = None
        elif op == 0x20:                              # JR NZ closing a copy loop
            if tabp is not None and cnt and cnt > 1:
                buf += list(U[tabp:tabp + cnt - 1]); tabp += cnt - 1
        elif op == 0xCD and (b[1] | (b[2] << 8), bank) in SEND:
            if after: after = False; buf = []
            if tabp is not None and cnt:
                buf += list(U[tabp:tabp + cnt]); tabp += cnt
        elif op == 0xFA and b[1] == 0x80 and 0xA0 <= b[2] <= 0xAF:
            after = True
    return buf


def norm(b, usa):
    op = b[0]
    if usa and op == 0xE7: return b'\xe7'
    if len(b) == 3 and op != 0xE7: return bytes([op, 0, 0])
    if op in (0x18, 0x20, 0x28, 0x30, 0x38): return bytes([op, 0])
    if op == 0x3E: return b'\x3e'
    return bytes(b)


def sweep(d, bank, usa):
    lo, hi = bank * 0x4000, (bank + 1) * 0x4000
    offs = []; ns = []; raw = []; p = lo; tab = LU if usa else L
    while p < hi:
        op = d[p]
        merged = (not usa) and op == 0x3E and p + 2 < hi and d[p + 2] == 0xE7
        l = 3 if merged else tab[op]; b = d[p:p + l]
        offs.append(p); ns.append(b'\xe7' if merged else norm(b, usa)); raw.append(bytes(b)); p += l
    return offs, ns, raw


AL = {}


def twin(off):
    bank = off >> 14
    if bank not in AL:
        uo, un, ur = sweep(U, bank, True); to, tn, tr = sweep(T, bank, False)
        AL[bank] = (uo, ur, to, tr, difflib.SequenceMatcher(None, un, tn, autojunk=False).get_opcodes())
    uo, ur, to, tr, ops = AL[bank]
    i = max(k for k, o in enumerate(uo) if o <= off)
    for tag, i1, i2, j1, j2 in ops:
        if i1 <= i < i2:
            return to[min((j1 + (i - i1)) if tag == 'equal' else j1, len(to) - 1)], tag
    return None, None


STORE = {0xE0, 0xEA, 0x47, 0x4F, 0x57, 0x5F, 0x67, 0x6F, 0x77}

# Hand-checked. The three computed-jump pairs: the twin does JP $0B44, so the
# pair must build B=$0B, C=$44. Plus three consumers the aligner cannot pair,
# and the two decoy reads whose values the game discards.
# The twin's JP $0B44 is TW's address for the routine USA holds at $0CDF, so
# the pair must build B=$0C, C=$DF.
OVERRIDE = {'30:6884': 0x05, '30:688D': 0xAF, '30:6A09': 0x4C, '30:6A12': 0xDF,
            '30:6A9F': 0x3C, '30:6AA8': 0xAF, '0B:4159': 0x13, '0B:68FB': 0x3B,
            '2C:40B9': 0x19, '00:0DF8': 0x00, '00:0E00': 0x00, '2C:7673': 0x99}

rows = []
for m in re.finditer(rb'\xfa\x80([\xa0-\xaf])', U):
    o = m.start()
    if o == 0x3F39: continue                     # the $3F17 helper has its own table
    seq = replay(o)
    ops_a = []; exp = None; dst = None
    for p, b in fwd(U, o + 3, 10, LU):
        op = b[0]
        if op in (0xFB, 0xF3, 0x00) or (op == 0x36 and b[1] == 0x31) or op == 0x12: continue
        if op == 0xD6: ops_a.append(('sub', b[1])); continue
        if op == 0xC6: ops_a.append(('add', b[1])); continue
        if op == 0x3C: ops_a.append(('add', 1)); continue
        if op == 0x3D: ops_a.append(('sub', 1)); continue
        if op == 0x87: ops_a.append(('adda', 0)); continue
        if op == 0xCB and b[1] == 0x37: ops_a.append(('swap', 0)); continue
        if op == 0xFE: exp = b[1]
        elif op in STORE: dst = (op, b)
        break

    def inv(v):
        for k, a in reversed(ops_a):
            if k == 'sub': v = (v + a) & 0xFF
            elif k == 'add': v = (v - a) & 0xFF
            elif k == 'swap': v = ((v << 4) | (v >> 4)) & 0xFF
            elif k == 'adda':
                if v % 2: return None
                v >>= 1
            else: return None
        return v

    site = where(o); reply = None; src = None
    if site in OVERRIDE:
        reply = OVERRIDE[site]; src = 'manual'
    elif exp is not None:
        reply = inv(exp); src = 'cp%02X' % exp
    elif dst:
        t, tag = twin(o)
        if t is not None:
            win = fwd(T, max(t - 26, (o >> 14) * 0x4000), 44, L)
            for idx, (p, b) in enumerate(win):
                if b[0] == dst[0] and b[1:] == dst[1][1:]:
                    pv = [x for x in win[:idx] if x[1][0] == 0x3E]
                    if pv: reply = inv(pv[-1][1][1]); src = 'tw%02X' % pv[-1][1][1]
                    break
    rows.append((site, U[o + 2], seq, reply, src))

HELP = {0: 0x4B, 1: 0xA7, 2: 0x9C, 3: 0x72, 4: 0x78, 5: 0x05, 6: 0x08, 7: 0x08, 8: 0x0F, 9: 0x05}
for i, r in HELP.items():
    rows.append(('3F17/%d' % i, 0xA0, list(U[0x3F44 + 9 * i:0x3F44 + 9 * i + 8]), r, 'helper'))

tbl = {}; bad = []; coll = 0
for site, rd, seq, reply, src in rows:
    if reply is None or not seq:
        bad.append((site, src, seq)); continue
    k = bytes(seq)
    if k in tbl and tbl[k][0] != reply:
        coll += 1; print('COLLISION', k.hex(), tbl[k], (reply, site, src))
    tbl[k] = (reply, site, src)

print('sites %d  entries %d  unresolved %d  collisions %d'
      % (len(rows), len(tbl), len(bad), coll))
for b in bad: print('  unresolved', b[0], b[1], b[2])
print('max seq len', max(len(k) for k in tbl))
out = []
for k, (rep, site, src) in sorted(tbl.items(), key=lambda kv: (len(kv[0]), kv[0])):
    out.append('\t{ %2d, 0x%02X, { %s } },   // %s %s'
               % (len(k), rep, ', '.join('0x%02X' % b for b in k), site, src))
open('reply_table.c', 'w').write('\n'.join(out) + '\n')
json.dump([(s, r, list(q), p, x) for s, r, q, p, x in rows], open('final.json', 'w'), indent=0)
for line in out: print(line)

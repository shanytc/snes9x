# Verify every Zook Z (USA) bank code against the Taiwanese twin by anchoring on
# the call/jump that follows the switch: USA "RST 20 <code4> CALL nnnn" must
# pair with TW "LD A,bank / RST 20 / CALL nnnn" for the same nnnn. Anchoring on
# the target is reliable where block alignment is not.
import re, json, difflib

U = open("Zook Z (USA) (Unl).gbc", 'rb').read()
T = open("Luke Yingxiong Z (Taiwan) (Unl).gbc", 'rb').read()


def where(o):
    return '%02X:%04X' % (o >> 14, (o & 0x3fff) + (0x4000 if o >= 0x4000 else 0))


# every TW switch: LD A,bb / RST 20 / (CALL|JP) target
tw = {}
for m in re.finditer(rb'\x3e(.)\xe7([\xcd\xc3])(..)', T):
    bank = m.group(1)[0]; op = m.group(2)[0]; tgt = m.group(3)[0] | (m.group(3)[1] << 8)
    if bank >= 0x40: continue
    tw.setdefault((op, tgt, m.start() >> 14), []).append((m.start(), bank))

rows = []
for m in re.finditer(rb'\xe7(....)([\xcd\xc3])(..)', U):
    o = m.start(); code = m.group(1); op = m.group(2)[0]
    tgt = m.group(3)[0] | (m.group(3)[1] << 8)
    if not (0x4000 <= tgt <= 0x7FFF): continue
    bank = o >> 14
    cands = tw.get((op, tgt, bank), []) + (tw.get((op, tgt, 0), []) if bank else [])
    banks = sorted({b for _, b in cands})
    rows.append((where(o), code[:3].hex(), '%02X' % code[3], '%s $%04X' % ('CALL' if op == 0xCD else 'JP', tgt),
                 banks, len(cands)))

src = open('C:/Users/shany/Projects/snes9x-latest/sgb/gb_mbc.cpp', 'rb').read().decode()
a = src.index('static const VfzBankCode kVfzBankCodes[] = {'); b = src.index('};', a)
cur = {}
for mm in re.finditer(r'\{ 0x(..), 0x(..), 0x(..), 0x(..) \}', src[a:b]):
    cur[''.join(mm.groups()[:3]).lower()] = int(mm.group(4), 16)

agree = wrong = unknown = ambig = 0
fixes = {}
for site, code, c4, call, banks, n in rows:
    have = cur.get(code)
    if len(banks) == 1:
        if have is None:
            print('MISSING %s %s %s -> twin says %02X' % (site, code, call, banks[0])); fixes[code] = banks[0]; unknown += 1
        elif have != banks[0]:
            print('WRONG   %s %s %s: table %02X, twin says %02X' % (site, code, call, have, banks[0]))
            fixes[code] = banks[0]; wrong += 1
        else: agree += 1
    elif banks:
        if have in banks: agree += 1
        else:
            ambig += 1
            print('AMBIG   %s %s %s: table %s, twin candidates %s'
                  % (site, code, call, ('%02X' % have) if have is not None else '-', ['%02X' % x for x in banks]))
    else:
        if have is None: print('NOTWIN  %s %s %s (no table entry)' % (site, code, call))

print('sites checked %d | agree %d | wrong %d | missing %d | ambiguous %d' % (len(rows), agree, wrong, unknown, ambig))
json.dump(fixes, open('bankfixes.json', 'w'))

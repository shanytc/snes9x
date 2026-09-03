import sys,difflib
U=open("C:/Users/shany/AppData/Local/Temp/claude/C--Users-shany-Projects-snes9x-latest/e9644a79-d5db-47ae-acd4-91b6a0968b04/scratchpad/zook/Zook Z (USA) (Unl).gbc",'rb').read()
T=open("C:/Users/shany/AppData/Local/Temp/claude/C--Users-shany-Projects-snes9x-latest/e9644a79-d5db-47ae-acd4-91b6a0968b04/scratchpad/zook/Luke Yingxiong Z (Taiwan) (Unl).gbc",'rb').read()
L=[1]*256
for op in (0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,0x18,0x20,0x28,0x30,0x38,0xE0,0xF0,0xE8,0xF8,0xCB,0x10,0xE7): L[op]=2
for op in (0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA): L[op]=3
def sweep(d,lo,hi):
    offs=[];norm=[];raw=[];p=lo
    while p<hi:
        op=d[p]; l=L[op]; b=d[p:p+l]
        n=b
        if l==3: n=bytes([op,0,0])
        elif op in (0x18,0x20,0x28,0x30,0x38): n=bytes([op,0])
        offs.append(p); norm.append(bytes(n)); raw.append(bytes(b)); p+=l
    return offs,norm,raw
def where(o): return '%02X:%04X'%(o>>14,(o&0x3fff)+(0x4000 if o>=0x4000 else 0))
bank=int(sys.argv[1],16); sites=[int(x,16) for x in sys.argv[2:]]
lo,hi=bank*0x4000,(bank+1)*0x4000
uo,un,ur=sweep(U,lo,hi); to,tn,tr=sweep(T,lo,hi)
sm=difflib.SequenceMatcher(None,un,tn,autojunk=False)
ops=sm.get_opcodes()
def show(site):
    # site = absolute offset of the protection read in USA; find the diff block containing it
    idx=max(i for i,o in enumerate(uo) if o<=site)
    for tag,i1,i2,j1,j2 in ops:
        if i1<=idx<i2 or (tag!='equal' and i1<=idx<=i2):
            print('== site',where(site),'block',tag,'USA[%s..%s] TW[%s..%s]'%(where(uo[i1]) if i1<len(uo) else '-',where(uo[i2-1]) if i2>i1 else '-',where(to[j1]) if j1<len(to) else '-',where(to[j2-1]) if j2>j1 else '-'))
            print('   USA:',' '.join(r.hex() for r in ur[i1:i2])[:300])
            print('   TW :',' '.join(r.hex() for r in tr[j1:j2])[:300])
            # also the next equal block start for context
            k=ops.index((tag,i1,i2,j1,j2))
            if k+1<len(ops):
                t2,a1,a2,b1,b2=ops[k+1]; print('   next %s USA %s: %s'%(t2,where(uo[a1]),' '.join(r.hex() for r in ur[a1:a1+4])))
            return
    print('== site',where(site),'not in a block?')
for s in sites: show(s)

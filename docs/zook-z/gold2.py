# Zook Z (USA): exact (read channel, sequence) -> reply truth table.
# Sequence is decided by the instruction right before the read; the reply comes
# from the site's own `cp`, else from the constant the Taiwanese twin loads.
import re,json,difflib
U=open("Zook Z (USA) (Unl).gbc",'rb').read()
T=open("Luke Yingxiong Z (Taiwan) (Unl).gbc",'rb').read()
L=[1]*256
for op in (0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,
           0x18,0x20,0x28,0x30,0x38,0xE0,0xF0,0xE8,0xF8,0xCB,0x10): L[op]=2
for op in (0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA): L[op]=3
LU=L[:]; LU[0xE7]=5
def where(o): return '%02X:%04X'%(o>>14,(o&0x3fff)+(0x4000 if o>=0x4000 else 0))
def dec(d,a,b,tab):
    out=[];p=a
    while p<b:
        if p+tab[d[p]]>b: return None
        out.append((p,d[p:p+tab[d[p]]])); p+=tab[d[p]]
    return out if p==b else None
def back(o,n=120):
    best=None
    for s in range(max(o-n,(o>>14)*0x4000),o):
        r=dec(U,s,o,LU)
        if r and len(r)>=4 and (best is None or len(r)>len(best)): best=r
    return best or []
def fwd(d,o,k,tab):
    out=[];p=o
    for _ in range(k):
        if p>=len(d): break
        out.append((p,d[p:p+tab[d[p]]])); p+=tab[d[p]]
    return out
def norm(b,usa):
    op=b[0]
    if usa and op==0xE7: return b'\xe7'
    if len(b)==3 and op!=0xE7: return bytes([op,0,0])
    if op in (0x18,0x20,0x28,0x30,0x38): return bytes([op,0])
    if op==0x3E: return b'\x3e'
    return bytes(b)
def sweep(d,bank,usa):
    lo,hi=bank*0x4000,(bank+1)*0x4000; offs=[];ns=[];raw=[];p=lo; tab=LU if usa else L
    while p<hi:
        op=d[p]
        merged=(not usa) and op==0x3E and p+2<hi and d[p+2]==0xE7
        l=3 if merged else tab[op]; b=d[p:p+l]
        offs.append(p); ns.append(b'\xe7' if merged else norm(b,usa)); raw.append(bytes(b)); p+=l
    return offs,ns,raw
AL={}
def align(bank):
    if bank not in AL:
        uo,un,ur=sweep(U,bank,True); to,tn,tr=sweep(T,bank,False)
        AL[bank]=(uo,ur,to,tr,difflib.SequenceMatcher(None,un,tn,autojunk=False).get_opcodes())
    return AL[bank]
def twin(off):
    uo,ur,to,tr,ops=align(off>>14)
    i=max(k for k,o in enumerate(uo) if o<=off)
    for tag,i1,i2,j1,j2 in ops:
        if i1<=i<i2: return to[min((j1+(i-i1)) if tag=='equal' else j1,len(to)-1)],tag
    return None,None
STORE={0xE0:'ffN',0xEA:'mem',0x47:'B',0x4F:'C',0x57:'D',0x5F:'E',0x67:'H',0x6F:'L',0x77:'(hl)'}
rows=[]
for m in re.finditer(rb'\xfa\x80([\xa0-\xaf])',U):
    o=m.start(); bank=o>>14; ins=back(o); seq=None; how='?'
    if ins:
        li=ins[-1][1]
        if li[0]==0x36:                                   # inline LD (HL),imm run
            seq=[]; k=len(ins)-1
            while k>=0 and ins[k][1][0]==0x36: seq.insert(0,ins[k][1][1]); k-=1
            how='inline'
        elif li[0]==0x12 and len(ins)>=2 and ins[-2][1][0]==0x3E:  # LD A,imm ; LD (DE),A
            last=ins[-2][1][1]
            cut=len(ins)-2                                # instructions before LD A,last
            cp=None                                       # the copy construct
            for k in range(cut-1,-1,-1):
                b=ins[k][1]
                if b[0]==0xCD: cp=('call',k); break
                if b[0]==0x2A:
                    j=k
                    while j-1>=0 and ins[j-1][1][0]==0x12 and ins[j-2][1][0]==0x2A: j-=2
                    cp=('loop' if any(ins[x][1][0]==0x20 for x in range(k,cut)) else 'pairs',j,(cut-j+1)//2); break
            hl=cnt=None
            lim=cp[1] if cp else cut
            for k in range(lim-1,-1,-1):
                b=ins[k][1]
                if hl is None and b[0]==0x21: hl=b[1]|(b[2]<<8)
                if cnt is None and b[0]==0x0E: cnt=b[1]
            if cp and cp[0]=='pairs': cnt=cp[2]
            if cp and hl is not None and cnt:
                base=hl if hl<0x4000 else bank*0x4000+(hl-0x4000)
                seq=list(U[base:base+cnt])+[last]; how='%s %04X x%d'%(cp[0],hl,cnt)
            else: seq=[last]; how='bare'
    ops_a=[];exp=None;dst=None
    for p,b in fwd(U,o+3,10,LU):
        op=b[0]
        if op in (0xFB,0xF3,0x00) or (op==0x36 and b[1]==0x31) or op==0x12: continue
        if   op==0xD6: ops_a.append(('sub',b[1])); continue
        elif op==0xC6: ops_a.append(('add',b[1])); continue
        elif op==0x3C: ops_a.append(('add',1)); continue
        elif op==0x3D: ops_a.append(('sub',1)); continue
        elif op==0x87: ops_a.append(('adda',0)); continue
        elif op==0x86: ops_a.append(('addhl',0)); continue
        elif op==0xCB and b[1]==0x37: ops_a.append(('swap',0)); continue
        if op==0xFE: exp=b[1]
        elif op in STORE: dst=(op,b)
        break
    def inv(v):
        for k,a in reversed(ops_a):
            if   k=='sub': v=(v+a)&0xFF
            elif k=='add': v=(v-a)&0xFF
            elif k=='swap': v=((v<<4)|(v>>4))&0xFF
            elif k=='adda': 
                if v%2: return None
                v>>=1
            else: return None
        return v
    reply=src=None
    if exp is not None: reply=inv(exp); src='cp%02X'%exp
    elif dst:
        t,tag=twin(o)
        if t is not None:
            win=fwd(T,max(t-26,bank*0x4000),44,L)
            for idx,(p,b) in enumerate(win):
                if b[0]==dst[0] and b[1:]==dst[1][1:]:
                    pv=[x for x in win[:idx] if x[1][0]==0x3E]
                    if pv: reply=inv(pv[-1][1][1]); src='tw%02X/%s'%(pv[-1][1][1],tag)
                    break
    rows.append({'site':where(o),'off':o,'rd':U[o+2],'seq':seq,'how':how,'ops':ops_a,
                 'reply':reply,'src':src,'dst':STORE.get(dst[0]) if dst else None,
                 'ctx':U[o+3:o+19].hex()})
json.dump(rows,open('gold2.json','w'),indent=0)
print('sites %d resolved %d'%(len(rows),sum(1 for r in rows if r['reply'] is not None)))
for r in rows:
    print('%s rd=A%02X %-14s %-18s reply=%s %-12s dst=%-4s seq=%s'%(r['site'],r['rd'],r['how'],str(r['ops']),
      '%02X'%r['reply'] if r['reply'] is not None else '??',r['src'] or '-',r['dst'] or '-',
      ' '.join('%02X'%b for b in r['seq']) if r['seq'] else '?'))

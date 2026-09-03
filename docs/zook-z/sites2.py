# Exact extraction of the Vast Fame challenge sites: decode instructions forward
# into each read so HL/C/DE/A assignments are read off real boundaries.
import re,json
U=open("Zook Z (USA) (Unl).gbc",'rb').read()
L=[1]*256
for op in (0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,
           0x18,0x20,0x28,0x30,0x38,0xE0,0xF0,0xE8,0xF8,0xCB,0x10): L[op]=2
for op in (0x01,0x11,0x21,0x31,0x08,0xC2,0xC3,0xC4,0xCA,0xCC,0xCD,0xD2,0xD4,0xDA,0xDC,0xEA,0xFA): L[op]=3
L[0xE7]=5     # RST 20 in this build: JP $3EEE, four inline bytes follow
def where(o): return '%02X:%04X'%(o>>14,(o&0x3fff)+(0x4000 if o>=0x4000 else 0))
def decode(start,stop):
    out=[];p=start
    while p<stop:
        if p+L[U[p]]>stop: return None
        out.append((p,U[p:p+L[U[p]]])); p+=L[U[p]]
    return out if p==stop else None
def stream(o,back=96):
    best=None
    for s in range(max(o-back,(o>>14)*0x4000),o):
        d=decode(s,o)
        if d and len(d)>=3 and (best is None or len(d)>len(best)): best=d
    return best or []
# senders: "2A 12 0D 20 FB C9" copies C bytes HL->DE; DE preset by the sender or caller
senders={}
for m in re.finditer(rb'\x11\x80([\x70-\x7f])\x2a\x12\x0d\x20\xfb\xc9',U):
    o=m.start(); senders[((o&0x3fff)+(0x4000 if o>=0x4000 else 0),o>>14)]=('%02X80'%m.group(1)[0],o)
for m in re.finditer(rb'\x2a\x12\x0d\x20\xfb\xc9',U):
    o=m.start(); k=((o&0x3fff)+(0x4000 if o>=0x4000 else 0),o>>14)
    if k not in senders: senders[k]=(None,o)
sites=[]
for m in re.finditer(rb'\xfa\x80([\xa0-\xaf])',U):
    o=m.start(); bank=o>>14
    ins=stream(o)
    hl=c=de=lasta=call=None; nwr=0; imms=[]
    for p,b in ins:
        if b[0]==0x21: hl=b[1]|(b[2]<<8)
        elif b[0]==0x0E: c=b[1]
        elif b[0]==0x11: de=b[1]|(b[2]<<8)
        elif b[0]==0x3E: lasta=b[1]
        elif b[0]==0xCD: call=b[1]|(b[2]<<8)
        elif b[0]==0x36: imms.append(b[1]); nwr+=1
    seq=None; how=None; wr=None
    if hl is not None and 0x7080<=hl<=0x7F80 and (hl&0xFF)==0x80 and imms:
        seq=imms; how='inline'; wr='%04X'%hl
    elif lasta is not None and call is not None and (call,bank) in senders and hl is not None and c:
        base=hl if hl<0x4000 else bank*0x4000+(hl-0x4000)
        seq=list(U[base:base+c])+[lasta]; how='sender %04X x%d call %04X'%(hl,c,call)
        wr=senders[(call,bank)][0] or ('%04X'%de if de else None)
    elif lasta is not None and de is not None and (de&0xFF)==0x80 and 0x7080<=de<=0x7F80:
        if hl is not None and c:
            base=hl if hl<0x4000 else bank*0x4000+(hl-0x4000)
            seq=list(U[base:base+c])+[lasta]; how='deloop %04X x%d'%(hl,c)
        else: seq=[lasta]; how='bare'
        wr='%04X'%de
    q=o+3; n=U[q:q+3]
    use=('cp',n[1]) if n[0]==0xFE else ('sub',n[1]) if n[0]==0xD6 else ('add',n[1]) if n[0]==0xC6 \
        else ('inc',1) if n[0]==0x3C else ('dec',1) if n[0]==0x3D else ('add(hl)',0) if n[0]==0x86 \
        else ('adda',0) if n[0]==0x87 else ('swap',0) if (n[0]==0xCB and n[1]==0x37) else ('raw',0)
    sites.append({'site':where(o),'off':o,'rd':'A%02X80'%U[o+2],'wr':wr,'how':how,
                  'seq':seq,'use':use[0],'imm':use[1],'after':U[q:q+16].hex(),
                  'ins':' '.join(b.hex() for _,b in ins[-8:])})
json.dump(sites,open('sites2.json','w'),indent=0)
bad=[s for s in sites if not s['seq']]
print('sites',len(sites),'unresolved',len(bad))
for s in sites:
    print('%s rd=%s wr=%s %-24s use=%s%02X seq=%s'%(s['site'],s['rd'],s['wr'],s['how'],s['use'],s['imm'],
          ' '.join('%02X'%b for b in s['seq']) if s['seq'] else 'UNRESOLVED  ins='+s['ins']))

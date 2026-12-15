import struct,sys
kc=sys.argv[1]; want=sys.argv[2]; out=(sys.argv+[""])[3]
f=open(kc,'rb'); data=f.read()
def hdr(off):
    magic,cpu,sub,ft,ncmds,sz,flags,res=struct.unpack_from('<IiiIIIII',data,off); return ncmds,sz
ncmds,sz=hdr(0); p=32; entries=[]
for i in range(ncmds):
    cmd,cs=struct.unpack_from('<II',data,p)
    if cmd==0x80000035:
        vm,fo,eid=struct.unpack_from('<QQI',data,p+8); name=data[p+eid:data.index(b'\0',p+eid)].decode(); entries.append((name,vm,fo))
    p+=cs
if want=='list':
    [print(e[0]) for e in entries]; sys.exit()
ent=[e for e in entries if e[0]==want][0]; base=ent[2]
ncmds,sz=hdr(base)
lcs=bytearray(data[base:base+32+sz])
# layout
segs=[];p=32
for i in range(ncmds):
    cmd,cs=struct.unpack_from('<II',lcs,p)
    if cmd==0x19:
        name=lcs[p+8:p+24].rstrip(b'\0').decode(); vm,vs,fo,fs=struct.unpack_from('<QQQQ',lcs,p+24); segs.append((p,name,vm,vs,fo,fs))
    p+=cs
outb=bytearray(lcs); cur=(len(outb)+0xfff)&~0xfff; outb+=b'\0'*(cur-len(outb))
symtab=None
for (p,name,vm,vs,fo,fs) in segs:
    if name=='__LINKEDIT': continue
    newfo=cur if fs else 0
    if fs: outb+=data[fo:fo+fs]; pad=((len(outb)+0xfff)&~0xfff)-len(outb); outb+=b'\0'*pad; cur=len(outb)
    if name=='__TEXT' and fo==base: pass
    struct.pack_into('<Q',outb,p+40,newfo)
    nsect=struct.unpack_from('<I',outb,p+64)[0]
    for s in range(nsect):
        sp=p+72+s*80; off=struct.unpack_from('<I',outb,sp+48)[0]
        if off: struct.pack_into('<I',outb,sp+48,off-fo+newfo)
# TEXT segment starting at base includes header: we copied header twice; fix: text segment fileoff should be 0
for (p,name,vm,vs,fo,fs) in segs:
    if name=='__TEXT' and fo==base:
        tstart=struct.unpack_from('<Q',outb,p+40)[0]
        # replace header area: point segment at the copied bytes (which include header) - fine
# linkedit: symtab
p=32
for i in range(ncmds):
    cmd,cs=struct.unpack_from('<II',outb,p)
    if cmd==0x2:
        so,ns,stro,strs=struct.unpack_from('<IIII',outb,p+8)
        nso=len(outb); outb+=data[so:so+ns*16]; nstro=len(outb); outb+=data[stro:stro+strs]
        struct.pack_into('<IIII',outb,p+8,nso,ns,nstro,strs)
    elif cmd==0xb:
        struct.pack_into('<18I',outb,p+8,*([0]*18))
    elif cmd in (0x26,0x29,0x80000033,0x80000034,0x22,0x80000022,0x1d):
        struct.pack_into('<II',outb,p+8,0,0)
    p+=cs
for (p,name,vm,vs,fo,fs) in segs:
    if name=='__LINKEDIT':
        struct.pack_into('<QQ',outb,p+40,cur,len(outb)-cur)
open(out,'wb').write(outb)
print(want,hex(ent[1]),'size',len(outb))

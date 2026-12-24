#!/usr/bin/env python3
"""Эмулятор подмножества AArch64 по тексту дизассемблера llvm-mc. Проверяет файл k*.bin из PRISM_JITA64."""
import struct, re, subprocess, sys, math, os
M64=(1<<64)-1
def s64(v): v&=M64; return v-(1<<64) if v>>63 else v
class Mem:
    def __init__(s): s.r=[]
    def add(s,base,data): s.r.append([base,bytearray(data)])
    def find(s,a,n):
        for base,b in s.r:
            if base<=a and a+n<=base+len(b): return b,a-base
        raise Exception("bad mem access %x+%d"%(a,n))
    def rd(s,a,n): b,o=s.find(a,n); return int.from_bytes(b[o:o+n],'little')
    def wr(s,a,n,v): b,o=s.find(a,n); b[o:o+n]=(v&((1<<(8*n))-1)).to_bytes(n,'little')
def disasm(code):
    hexs='\n'.join('0x%02x 0x%02x 0x%02x 0x%02x'%tuple(code[i:i+4]) for i in range(0,len(code),4))
    out=subprocess.run(['llvm-mc','--disassemble','--triple=aarch64'],input=hexs,capture_output=True,text=True).stdout
    lines=[l.split('//')[0].strip() for l in out.split('\n') if l.strip() and not l.strip().startswith('.text')]
    if len(lines)!=len(code)//4: raise Exception("disasm count %d vs %d"%(len(lines),len(code)//4))
    return lines
def reg(t):
    t=t.strip()
    if t in('sp','wsp'): return 31
    if t in('xzr','wzr'): return 32  # zero reg marker
    return int(t[1:])
COND={'eq':lambda n,z,c,v:z,'ne':lambda n,z,c,v:not z,'hs':lambda n,z,c,v:c,'lo':lambda n,z,c,v:not c,'mi':lambda n,z,c,v:n,'pl':lambda n,z,c,v:not n,
 'vs':lambda n,z,c,v:v,'vc':lambda n,z,c,v:not v,'hi':lambda n,z,c,v:c and not z,'ls':lambda n,z,c,v:(not c) or z,'ge':lambda n,z,c,v:n==v,'lt':lambda n,z,c,v:n!=v,
 'gt':lambda n,z,c,v:(not z) and n==v,'le':lambda n,z,c,v:z or n!=v}
TRACE=0
SENT=1<<40
MATHTAB={}   # адрес функции libm в процессе, записавшем файл → номер (sin cos tan atan exp log2 log10 log atan2)
def _m1(f):
    def g(x,y):
        try: return f(x)
        except ValueError: return -math.inf if x==0 else math.nan
        except OverflowError: return math.inf
    return g
def _exp(x):
    try: return math.exp(x)
    except OverflowError: return math.inf
def _tan(x):
    try: return math.tan(x)
    except ValueError: return math.nan
def _sin(x):
    try: return math.sin(x)
    except ValueError: return math.nan
def _cos(x):
    try: return math.cos(x)
    except ValueError: return math.nan
MATHF=[lambda x,y:_sin(x),lambda x,y:_cos(x),lambda x,y:_tan(x),lambda x,y:math.atan(x),lambda x,y:_exp(x),_m1(math.log2),_m1(math.log10),_m1(math.log),lambda x,y:math.atan2(x,y)]
def run(lines,mem,x0,sp,args=(),fn=False):
    X=[0]*33; X[0]=x0; X[31]=sp; X[30]=SENT
    for i,v in enumerate(args): X[1+i]=v&M64
    D=[0.0]*32; fl=[0,0,0,0]  # n z c v
    def getx(r,sp_ok=True): return 0 if r==32 else X[r]
    def setx(r,v):
        if r!=32: X[r]=v&M64
    def shifted(t):  # 'x1' or 'x1, lsl #3' / 'asr #63' handled by caller
        return t
    pc=0; steps=0
    while True:
        steps+=1
        if steps>(60_000_000 if fn else 5_000_000): raise Exception("too many steps")
        l=lines[pc]; m=re.match(r'(\S+)\s*(.*)',l); op=m.group(1); a=m.group(2)
        if TRACE and steps<TRACE: print(pc,l,[hex(v) for v in X[:4]])
        args=[]; 
        # split operands respecting brackets
        depth=0; cur=''
        for ch in a:
            if ch=='[': depth+=1
            if ch==']': depth-=1
            if ch==',' and depth==0: args.append(cur.strip()); cur=''
            else: cur+=ch
        if cur.strip(): args.append(cur.strip())
        nx=pc+1
        def imm(t): return int(t.lstrip('#'),0)
        def setnzcv_sub(a_,b_,add=False):
            if add: r=(a_+b_); c=r>M64; r&=M64; v=((a_>>63)==(b_>>63)) and ((r>>63)!=(a_>>63))
            else:
                r=(a_-b_)&M64; c=a_>=b_; v=((a_>>63)!=(b_>>63)) and ((r>>63)!=(a_>>63))
            fl[0]=r>>63; fl[1]=int(r==0); fl[2]=int(c); fl[3]=int(v); return r
        def ea(t):
            mm=re.match(r'\[(\w+)(?:,\s*(.*))?\]',t); base=getx(reg(mm.group(1))); off=mm.group(2)
            if base is None: pass
            if not off: return base
            off=off.strip()
            if off.startswith('#'): return (base+imm(off))&M64
            mo=re.match(r'(\w+)(?:,\s*lsl #(\d+))?',off); return (base+(getx(reg(mo.group(1)))<<(int(mo.group(2)) if mo.group(2) else 0)))&M64
        if op=='ret':
            if X[30]==SENT: return X[0] if fn else X[0]&0xFFFFFFFF
            nx=X[30]
            pc=nx; continue
        elif op in('add','sub','adds','subs'):
            d=reg(args[0]); n=getx(reg(args[1])) if reg(args[1])!=31 or op in('add','sub') and False else X[31]
            if reg(args[1])==31: n=X[31]
            if args[2].startswith('#'):
                b_=imm(args[2])
                if len(args)>3 and args[3].startswith('lsl'): b_=(b_<<int(args[3].split('#')[1]))&M64
            else:
                b_=getx(reg(args[2]))
                if len(args)>3:
                    mm=re.match(r'(lsl|asr) #(\d+)',args[3])
                    if mm.group(1)=='lsl': b_=(b_<<int(mm.group(2)))&M64
                    else: b_=(s64(b_)>>int(mm.group(2)))&M64
            if op=='add': r=(n+b_)&M64
            elif op=='sub': r=(n-b_)&M64
            elif op=='adds': r=setnzcv_sub(n,b_,True)
            else: r=setnzcv_sub(n,b_)
            if d==31 and op in('add','sub'): X[31]=r
            else: setx(d,r)
        elif op=='cmp':
            n=X[31] if reg(args[0])==31 else getx(reg(args[0]))
            if args[1].startswith('#'): b_=imm(args[1])&M64
            else:
                b_=getx(reg(args[1]))
                if len(args)>2:
                    mm=re.match(r'(lsl|asr) #(\d+)',args[2]); b_=(s64(b_)>>int(mm.group(2)))&M64 if mm.group(1)=='asr' else (b_<<int(mm.group(2)))&M64
            setnzcv_sub(n,b_)
        elif op=='negs':
            d=reg(args[0]); r=setnzcv_sub(0,getx(reg(args[1]))); setx(d,r)
        elif op=='mov':
            d=reg(args[0])
            if args[1].startswith('#'): v=imm(args[1])&M64
            else: v=X[31] if reg(args[1])==31 else getx(reg(args[1]))
            if d==31: X[31]=v
            else: setx(d,v)
        elif op=='movk':
            d=reg(args[0]); v=imm(args[1]); sh=int(re.search(r'lsl #(\d+)',args[2]).group(1)) if len(args)>2 else 0
            X[d]=(X[d]&~(0xFFFF<<sh)&M64)|(v<<sh)
        elif op=='mul': setx(reg(args[0]),(s64(getx(reg(args[1])))*s64(getx(reg(args[2]))))&M64)
        elif op=='smulh': setx(reg(args[0]),((s64(getx(reg(args[1])))*s64(getx(reg(args[2]))))>>64)&M64)
        elif op=='sdiv':
            n=s64(getx(reg(args[1]))); d_=s64(getx(reg(args[2])))
            q=0 if d_==0 else int(n/d_) if abs(n)<2**52 else (abs(n)//abs(d_))*(1 if (n<0)==(d_<0) else -1)
            setx(reg(args[0]),q&M64)
        elif op=='msub': setx(reg(args[0]),(getx(reg(args[3]))-getx(reg(args[1]))*getx(reg(args[2])))&M64)
        elif op=='cset':
            c=args[1]; setx(reg(args[0]),int(bool(COND[c](*fl))))
        elif op=='eor':
            if args[2].startswith('x'):
                v=getx(reg(args[2]))
                if len(args)>3:
                    mm=re.match(r'(lsl|lsr) #(\d+)',args[3]); v=((v<<int(mm.group(2)))&M64) if mm.group(1)=='lsl' else (v>>int(mm.group(2)))
                setx(reg(args[0]),getx(reg(args[1]))^v)
            else: setx(reg(args[0]),getx(reg(args[1]))^imm(args[2]))
        elif op=='lsr': setx(reg(args[0]),getx(reg(args[1]))>>imm(args[2]))
        elif op in('ldr','ldrb','str','strb'):
            rt=args[0]; addr=ea(args[1]); 
            isd=rt[0]=='d'; isw=rt[0]=='w'; n=8 if (rt[0] in 'xd') else 4
            if op in('ldrb','strb'): n=1
            r=reg(rt)
            if op.startswith('ldr'):
                v=mem.rd(addr,n)
                if isd: D[r]=struct.unpack('<d',struct.pack('<Q',v))[0]
                else: setx(r,v)
            else:
                if isd: v=struct.unpack('<Q',struct.pack('<d',D[r]))[0]
                else: v=getx(r)
                mem.wr(addr,n,v)
        elif op in('stp','ldp'):
            r1=reg(args[0]); r2=reg(args[1]); addr=ea(args[2])
            if op=='stp': mem.wr(addr,8,X[r1]); mem.wr(addr+8,8,X[r2])
            else: X[r1]=mem.rd(addr,8); X[r2]=mem.rd(addr+8,8)
        elif op=='b': nx=pc+imm(args[0])//4
        elif op=='blr':
            D[0]=MATHF[MATHTAB[X[reg(args[0])]]](D[0],D[1])
        elif op=='bl': X[30]=pc+1; nx=pc+imm(args[0])//4
        elif op.startswith('b.'):
            if COND[op[2:]](*fl): nx=pc+imm(args[0])//4
        elif op=='cbz':
            if getx(reg(args[0]))==0: nx=pc+imm(args[1])//4
        elif op=='cbnz':
            if getx(reg(args[0]))!=0: nx=pc+imm(args[1])//4
        elif op in('fadd','fsub','fmul','fdiv'):
            x_=D[reg(args[1])]; y_=D[reg(args[2])]
            D[reg(args[0])]={'fadd':lambda:x_+y_,'fsub':lambda:x_-y_,'fmul':lambda:x_*y_,'fdiv':lambda:x_/y_ if y_!=0 else (math.nan if x_==0 or x_!=x_ else math.copysign(math.inf,x_)*math.copysign(1,y_))}[op]()
        elif op=='fneg': D[reg(args[0])]=-D[reg(args[1])]
        elif op=='fmov':
            if args[0][0]=='d' and args[1][0]=='x': D[reg(args[0])]=struct.unpack('<d',struct.pack('<Q',getx(reg(args[1]))))[0]
            elif args[0][0]=='d' and args[1][0]=='d': D[reg(args[0])]=D[reg(args[1])]
            else: setx(reg(args[0]),struct.unpack('<Q',struct.pack('<d',D[reg(args[1])]))[0])
        elif op=='fcmp':
            x_=D[reg(args[0])]; y_=0.0 if args[1].startswith('#') else D[reg(args[1])]
            if x_!=x_ or y_!=y_: fl[:]=[0,0,1,1]
            elif x_==y_: fl[:]=[0,1,1,0]
            elif x_<y_: fl[:]=[1,0,0,0]
            else: fl[:]=[0,0,1,0]
        elif op=='fcvtzs':
            v=D[reg(args[1])]
            if v!=v: r=0
            else:
                r=int(v) if abs(v)!=math.inf else (2**63-1 if v>0 else -2**63)
                r=max(-2**63,min(2**63-1,r))
            setx(reg(args[0]),r&M64)
        elif op=='fsqrt': D[reg(args[0])]=math.sqrt(D[reg(args[1])]) if D[reg(args[1])]>=0 else math.nan
        elif op=='scvtf': D[reg(args[0])]=float(s64(getx(reg(args[1]))))
        else: raise Exception("unsupported: "+l)
        pc=nx
def loadtab(d):
    MATHTAB.clear()
    if len(d)>80 and struct.unpack('<q',d[-80:-72])[0]==0x4D415448:
        for i,a in enumerate(struct.unpack('<9q',d[-72:])): MATHTAB[a]=i
    return d
def check_fn(path):
    d=loadtab(open(path,'rb').read()); h=struct.unpack('<8i',d[:32]); n=h[1]; nfv=h[2]; offc,offsv,offe,offl=h[3:7]; np_=h[7]
    code=d[32:32+4*n]; p=32+4*n
    args=struct.unpack('<5q',d[p:p+40]); p+=40
    fvs=[]
    for i in range(nfv): fvs.append(struct.unpack('<3q',d[p:p+24])); p+=24   # ty, addr, значение
    exp_err,exp_res=struct.unpack('<2q',d[p:p+16])
    lines=disasm(code)
    mem=Mem(); CTX=0x10000000; ctx=bytearray(offl+64)
    for i,f in enumerate(fvs): mem.add(f[1],bytearray(struct.pack('<q',f[2]))); struct.pack_into('<Q',ctx,offc+8*i,f[1])
    SZ=1<<20; STK=0x20000000; mem.add(STK,bytearray(SZ))
    struct.pack_into('<q',ctx,offl,STK+SZ-(256<<10)); mem.add(CTX,ctx)
    rc=run(lines,mem,CTX,STK+SZ,args[:np_],True)
    err=mem.rd(CTX+offe,8); errs=[]
    if (err!=0)!=(exp_err!=0): errs.append("err %d != %d"%(err,exp_err))
    elif not err and s64(rc)!=exp_res: errs.append("result %d != %d"%(s64(rc),exp_res))
    STAT[exp_err]=STAT.get(exp_err,0)+1
    return errs
def check(path):
    if open(path,'rb').read(4)==struct.pack('<i',0x41363432): return check_fn(path)
    d=loadtab(open(path,'rb').read()); h=struct.unpack('<8i',d[:32]); n=h[1]; nfv=h[2]; offc,offa,offn,offs,offd=h[3:8]
    code=d[32:32+4*n]; p=32+4*n
    start,end,step=struct.unpack('<3q',d[p:p+24]); p+=24
    fvs=[]
    for i in range(nfv): fvs.append(struct.unpack('<8q',d[p:p+64])); p+=64
    nreg=struct.unpack('<q',d[p:p+8])[0]; p+=8; regs=[]
    for i in range(nreg): regs.append(struct.unpack('<2q',d[p:p+16])); p+=16
    # initial snapshot
    def snap(p):
        cells=[];arrs=[]
        for f in fvs:
            if not f[0]: cells.append(d[p:p+8]); p+=8
            else: cells.append(None)
        for f in fvs:
            if f[0]:
                if f[2]==0: arrs.append(b'')
                else: sz=1 if f[2] in (1,5) else 16 if f[2]==9 else 8; m=f[6] if f[7] else f[4]; arrs.append(d[p:p+sz*m]); p+=sz*m
            else: arrs.append(None)
        ans=[]
        for f in sorted([f for f in fvs if f[0] and f[7]],key=lambda f:f[3]): ans.append(struct.unpack('<q',d[p:p+8])[0]); p+=8
        rd=[]
        for (ra,rs) in regs: rd.append(d[p:p+rs]); p+=rs
        return cells,arrs,p,rd,ans
    c0,a0,p,r0,n0=snap(p); st,di,why=struct.unpack('<3q',d[p:p+24]); p+=24; c1,a1,p,r1,n1=snap(p)
    lines=disasm(code)
    mem=Mem(); CTX=0x10000000; ctx=bytearray(max(offd+16,offs+216)); offcap=offn+8*16
    LOG=0x30000000; mem.add(LOG,bytearray(131072*32)); struct.pack_into('<QQ',ctx,offs+200,LOG,LOG+131072*32)   # журнал отката: JCtx.logbase/logend
    struct.pack_into('<q',ctx,offs,start); struct.pack_into('<q',ctx,offs+8,end); struct.pack_into('<q',ctx,offs+16,step)
    for i,f in enumerate(fvs):
        if not f[0]: mem.add(f[5],c0[i]); struct.pack_into('<Q',ctx,offc+8*i,f[5])
        else:
            if f[2]!=0: mem.add(f[5],a0[i] if len(a0[i]) else b'\0'*8)
            struct.pack_into('<Q',ctx,offa+8*f[3],f[5]); struct.pack_into('<q',ctx,offn+8*f[3],f[4]); struct.pack_into('<q',ctx,offcap+8*f[3],f[6])
    for (ra,rs),rb in zip(regs,r0): mem.add(ra,bytearray(rb))
    mem.add(CTX,ctx); STK=0x20000000; mem.add(STK,bytearray(1<<17))
    rc=run(lines,mem,CTX,STK+(1<<17))
    errs=[]
    if rc!=st: errs.append("status %d != %d"%(rc,st))
    if st==2:
        got=mem.rd(CTX+offd,8)
        if got!=di: errs.append("deopt_i %d != %d"%(s64(got),di))
        if mem.rd(CTX+offd+8,8)!=why: errs.append("why %d != %d"%(s64(mem.rd(CTX+offd+8,8)),why))
    for q,f in enumerate(sorted([f for f in fvs if f[0] and f[7]],key=lambda f:f[3])):
        if s64(mem.rd(CTX+offn+8*f[3],8))!=n1[q]: errs.append("length of array %d: %d != %d"%(f[3],s64(mem.rd(CTX+offn+8*f[3],8)),n1[q]))
    for (ra,rs),rb in zip(regs,r1):
        b,o=mem.find(ra,max(1,rs))
        if bytes(b[o:o+rs])!=rb: errs.append('region %x differs'%ra)
    for i,f in enumerate(fvs):
        if f[0] and f[2]==0: continue
        b,o=mem.find(f[5],8 if not f[0] else max(1,len(a1[i])))
        if not f[0]:
            if bytes(b[o:o+8])!=c1[i]: errs.append("cell %d: %s != %s"%(i,bytes(b[o:o+8]).hex(),c1[i].hex()))
        else:
            sz=1 if f[2] in (1,5) else 16 if f[2]==9 else 8
            if len(a1[i]) and bytes(b[o:o+len(a1[i])])!=a1[i]: errs.append("array %d differs"%i)
    STAT[st]=STAT.get(st,0)+1
    return errs
STAT={}
if __name__=='__main__':
    import os; TRACE=int(os.environ.get('EMU_TRACE','0'))
    bad=0
    for pth in sys.argv[1:]:
        try: e=check(pth)
        except Exception as ex: e=["EXC "+str(ex)]
        if e: bad+=1; print(pth,e)
    print("checked %d kernels, bad=%d status=%s"%(len(sys.argv)-1,bad,STAT))

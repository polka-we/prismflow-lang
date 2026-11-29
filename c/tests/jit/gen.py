import random, sys
seed=int(sys.argv[1]); R=random.Random(seed)
ints=['a','b','c']; flts=['x','y']; bools=['p','q']
arrs=[('ab','[false]'),('ai','[0]'),('af','[0.0]')]
def ie(d=0):
    r=R.random()
    if d<=2 and r>0.95: return 'int(%s)'%fe(d+1)
    if d<=2 and r>0.92: return 'mi[%s][%s]'%(R.choice(['i % 4','(i * 3) % 4','i % 5','-1','2']),R.choice(['i % 8','(i * 3) % 8','i % 9']))
    if d<=2 and r>0.9: return R.choice(['h1(%s, %s)','h2(%s, %s)','h3(%s, %s)','h4(%s, %s)','h6(%s, %s)']) % (ie(d+1),ie(d+1)) if R.random()<0.8 else 'h5(%s)'%ie(d+1)
    if d>2 or r<0.25: return R.choice(ints+['i']+[str(R.choice([0,1,2,3,5,7,-1,-3,10,100,3037000500,9223372036854775807]))])
    if r<0.55: return '(%s %s %s)'%(ie(d+1),R.choice(['+','-','*']),ie(d+1))
    if r<0.65: return '(%s %% %s)'%(ie(d+1),R.choice(['3','7','(i + 1)','5','(a % 4)']))
    if r<0.72: return '(-%s)'%ie(d+1)
    if r<0.85: return 'ai[%s]'%R.choice(['i % 8','(i * 3) % 8','i % 10','-1','0',ie(d+1)])
    return R.choice(ints)
def fe(d=0):
    r=R.random()
    if d<=2 and r>0.95: return 'float(%s)'%ie(d+1)
    if d<=2 and r>0.84: return 'mf[%s][%s]'%(R.choice(['i % 4','(i * 3) % 4','i % 5','2']),R.choice(['i % 8','(i * 3) % 8']))
    if d<=2 and r>0.9: return '%s(%s)'%(R.choice(['k1','k2','k3']),fe(d+1))
    if d<=2 and r>0.86: return 'random()'
    if d<=2 and r>0.8 and r<=0.83: return R.choice(['%s(%s)'%(R.choice(['sin','cos','tan','atan','exp','log2','log10','log']),R.choice([fe(d+1),ie(d+1)])),'atan2(%s, %s)'%(fe(d+1),R.choice([fe(d+1),ie(d+1)])),'log(%s, %s)'%(fe(d+1),R.choice(['2','10','1.5']))])
    if d>2 or r<0.25: return R.choice(flts+[str(R.choice([0.5,1.5,2.0,0.1,-3.25,1.0e10]))])
    if r<0.55: return '(%s %s %s)'%(fe(d+1),R.choice(['+','-','*']),R.choice([fe(d+1),ie(d+1)]))
    if r<0.7: return '(%s / %s)'%(R.choice([fe(d+1),ie(d+1)]),R.choice([fe(d+1),ie(d+1),'2']))
    if r<0.8: return '(-%s)'%fe(d+1)
    if r<0.9: return 'af[%s]'%R.choice(['i % 8','(i * 3) % 8'])
    return R.choice(flts)
def be(d=0):
    r=R.random()
    if d<=2 and r>0.92: return '%s(%s)'%(R.choice(['bq1','bq2']),ie(d+1))
    if d>2 or r<0.2: return R.choice(bools+['true','false'])
    if r<0.5: return '(%s %s %s)'%(ie(d+1),R.choice(['==','!=','<','>','<=','>=']),ie(d+1))
    if r<0.62: return '(%s %s %s)'%(fe(d+1),R.choice(['==','!=','<','>','<=','>=']),R.choice([fe(d+1),ie(d+1)]))
    if r<0.8: return '(%s %s %s)'%(be(d+1),R.choice(['and','or']),be(d+1))
    if r<0.88: return '(not %s)'%be(d+1)
    if r<0.94: return 'ab[%s]'%R.choice(['i % 8','(i * 5) % 8'])
    return R.choice(bools)
def stmt(ind,d=0):
    r=R.random(); s=' '*ind
    if r<0.2: return s+'%s := %s\n'%(R.choice(ints),ie())
    if r<0.3: return s+'%s %s %s\n'%(R.choice(ints),R.choice(['+=','-=','*=']),ie())
    if r<0.4: return s+'%s := %s\n'%(R.choice(flts),fe())
    if r<0.46: return s+'%s %s %s\n'%(R.choice(flts),R.choice(['+=','-=','*=']),R.choice([fe(),ie()]))
    if r<0.52: return s+'%s := %s\n'%(R.choice(bools),be())
    if r<0.6: return s+'ai[%s] %s %s\n'%(R.choice(['i % 8','(i * 3) % 8','i % 9','-1',ie()]),R.choice([':=','+=']),ie())
    if r<0.64: return s+'af[i %% 8] %s %s\n'%(R.choice([':=','+=']),fe())
    if r<0.68: return s+'mi[%s][%s] %s %s\n'%(R.choice(['i % 4','(i * 3) % 4','i % 5']),R.choice(['i % 8','(i * 3) % 8','i % 9']),R.choice([':=','+=']),ie())
    if r<0.72: return s+'mf[%s][%s] %s %s\n'%(R.choice(['i % 4','2']),R.choice(['i % 8','(i * 3) % 8']),R.choice([':=','+=']),fe())
    if r<0.68: return s+'ab[%s] := %s\n'%(R.choice(['i % 8','i % 9']),be())
    if r<0.73: return s+'t%d = %s\n'%(ind,ie())+s+'%s := t%d\n'%(R.choice(ints),ind)
    if r<0.78: return s+'%s -> next\n'%('is '+be()) if R.random()<0.7 else s+'is %s -> stop\n'%be()
    if d<2:
        out=s+'is %s ->\n'%be()
        for _ in range(R.randint(1,2)): out+=stmt(ind+4,d+1)
        return out
    return s+'%s := %s\n'%(R.choice(ints),ie())
n=R.choice([40,64,100])
K1,K2,K3=R.randint(-9,40),R.randint(1,20),R.randint(0,9)
fdefs=("GK = %d\nh1 u v = u * v + %d\nh2 u v = is u < v -> u\n           else -> v - %d\nh3 u v =\n    w = u + v\n    is w > %d -> return w - 1\n    w * 2\n"
 "h4 u v = abs(u - v) + min(u, v) - max(u, %d)\nh5 u = h1(u, u) + GK\nh6 u v = ai[u %% 8] + v\n"
 "k1 u = u * 0.5 + 1.0\nk2 u = abs(u) + min(u, 2.0) + max(u, -1.5)\nk3 u = is u > 1.0 -> u\n           else -> 1.0 / u\n"
 "bq1 u = u %% 3 == 0\nbq2 u = u > 5 and u < 50\n")%(K3,K1,K2,K1,K3)
prog=fdefs+"ai := [0] * 8\nmi := [[0] * 8] * 4\nmf := [[0.0] * 8] * 4\n"+"a := %d\nb := %d\nc := %d\nx := %s\ny := %s\np := %s\nq := %s\nab := [false] * 8\naf := [0.0] * 8\n"%(R.randint(-5,5),R.randint(0,9),R.randint(1,9),R.choice([0.5,1.5]),R.choice([2.0,0.25]),R.choice(['true','false']),R.choice(['true','false']))
prog+="range(%d):: i\n"%n
for _ in range(R.randint(2,6)): prog+=stmt(4)
prog+="print(a, b, c, x, y, p, q)\nprint(ab, ai, af)\n"
sys.stdout.write(prog)

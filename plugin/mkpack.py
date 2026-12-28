"""UPnP texts of net.c -> packed.h (AirPlay build only): repeated pieces are kept once. Bytes from 0x80 on = entry of the list DIC, entries may use other entries"""
import re
t=open('net.c').read(); N=('ACT0','VAR0','ACT1','VAR1','ACT2','VAR2','SINK'); X=re.findall(r'#define ([XY][A-Z]) (".*")\n',t); S=[]
for n in N: S.append(''.join(re.findall(r'"([^"]*)"',re.search(r'static const char %s\[\]=(.*?);\n'%n,t,re.S).group(1))))
S+=[re.sub(r'\\(.)',r'\1',s[1:-1]) for _,s in X]; N+=tuple(n for n,_ in X); assert all(ord(c)<128 for x in S for c in x); L=S[:]; D=[]
while len(D)<127:
    J='\n'.join(L+D); c={x[i:i+l] for x in L+D for l in range(3,45) for i in range(len(x)-l+1)}
    g,w=max((J.count(w)*(len(w)-1)-len(w)-1,w) for w in c)
    if g<2: break
    ch=chr(0x80+len(D)); L=[x.replace(w,ch) for x in L]; D=[d.replace(w,ch) for d in D]+[w]
def ex(x,k=0): assert k<8,k; global deep; deep=max(deep,k); return ''.join(ex(D[ord(c)-128],k+1) if ord(c)>127 else c for c in x)
deep=0; assert [ex(x) for x in L]==S
def q(x): return '"'+''.join('\\%03o'%ord(c) if ord(c)>126 or c in'"\\' else c for c in x)+'"'
open('packed.h','w').write('/* made by mkpack.py out of the texts in net.c */\n'+''.join('static const char %s[]=%s;\n'%(n,q(x)) for n,x in zip(N,L))+'static const char DIC[]=%s;\n'%('"\\000"'.join(q(d) for d in D)))
print(sum(map(len,S)),'->',sum(map(len,L))+sum(len(d)+1 for d in D),'bytes, depth',deep)

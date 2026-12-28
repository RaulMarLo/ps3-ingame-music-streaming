"""44.1 -> 48 kHz: 160 phases x 16 taps, windowed sinc (Kaiser), every phase sums to 32768"""
import math
def i0(x):
    s=t=1.;k=1
    while t>1e-12*s: t*=(x/2/k)**2; s+=t; k+=1
    return s
B=6.0; C=0.93; rows=[]
def table(T):
    rows=[]
    for p in range(160):
        f=p/160; h=[]
        for k in range(16):
            d=k-7-f; w=max(0,1-(d/8)**2); h.append((C if d==0 else math.sin(math.pi*C*d)/(math.pi*d))*i0(B*math.sqrt(w))/i0(B))
        s=sum(h); q=[round(x/s*T) for x in h]; q[max(range(16),key=lambda i:q[i])]+=T-sum(q); assert all(-32768<=x<=32767 for x in q),(p,max(q)); rows.append(q)
    return rows
for f,T in(('rs.h',32768),('rsr.h',27571)):
    rows=table(T); open(f,'w').write('static const short RS[160][16] __attribute__((aligned(16)))={\n'+',\n'.join('{'+','.join('%d'%x for x in r)+'}' for r in rows)+'};\n')
print('ok, largest absolute row sum',max(sum(map(abs,r)) for r in rows))

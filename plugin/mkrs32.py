"""rsr32.h: 160 phases x 32 taps (stored: 0..80; phase p > 80 = phase 160 - p backwards), Kaiser 9.0, edge 1.00, every phase sums to 27571 (-1.5 dB)"""
import math
def i0(x):
    s=t=1.;k=1
    while t>1e-12*s: t*=(x/2/k)**2; s+=t; k+=1
    return s
def table(N=32,B=9.0,C=1.0,T=27571):
    R=[]; H=N//2
    for p in range(160):
        f=p/160; h=[]
        for k in range(N): d=k-(H-1)-f; w=max(0,1-(d/H)**2); h.append((C if d==0 else math.sin(math.pi*C*d)/(math.pi*d))*i0(B*math.sqrt(w))/i0(B))
        s=sum(h); q=[round(x/s*T) for x in h]; q[max(range(N),key=lambda i:q[i])]+=T-sum(q); R.append(q)
    assert max(sum(map(abs,r)) for r in R)*32768+0x4000<1<<31      # the sum can never overflow
    assert all(R[p]==R[160-p][::-1] for p in range(81,160))
    return R
if __name__=='__main__': open('rsr32.h','w').write('static const short RS[81][32] __attribute__((aligned(16)))={\n'+',\n'.join('{'+','.join(map(str,r))+'}' for r in table()[:81])+'};\n')

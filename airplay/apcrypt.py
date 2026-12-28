"""RSA with the AirPort key and AES-128-CBC, standard library only. Model for the PS3 version."""
import base64,hashlib,re
def load(f):
    d=base64.b64decode(re.sub(r'-----[^-]+-----|\s','',open(f).read())); p=0; v=[]
    def head(p):
        n=d[p+1]; p+=2
        if n&128: k=n&127; n=int.from_bytes(d[p:p+k],'big'); p+=k
        return p,n
    p,_=head(0)
    while p<len(d): p,n=head(p); v.append(int.from_bytes(d[p:p+n],'big')); p+=n
    return dict(zip('v n e d p q dp dq qi'.split(),v))
def private(k,m):                                          # Chinese remainder theorem
    a=pow(m%k['p'],k['dp'],k['p']); b=pow(m%k['q'],k['dq'],k['q']); return b+(a-b)*k['qi']%k['p']*k['q']
def answer(k,challenge,ip,mac):
    b=base64.b64decode(challenge+'='*(-len(challenge)%4))
    if not 0<len(b)<=16: raise ValueError('challenge')
    b+=bytes(int(x) for x in ip.split('.'))+mac; b+=bytes(32-len(b)); L=(k['n'].bit_length()+7)//8
    return base64.b64encode(private(k,int.from_bytes(b'\0\1'+b'\xff'*(L-3-len(b))+b'\0'+b,'big')).to_bytes(L,'big')).decode().rstrip('=')
def mgf(s,n): return b''.join(hashlib.sha1(s+i.to_bytes(4,'big')).digest() for i in range(n//20+1))[:n]
def aeskey(k,t):
    L=(k['n'].bit_length()+7)//8; m=private(k,int.from_bytes(base64.b64decode(t+'='*(-len(t)%4)),'big')).to_bytes(L,'big'); x=lambda a,b:bytes(p^q for p,q in zip(a,b))
    s=x(m[1:21],mgf(m[21:],20)); d=x(m[21:],mgf(s,L-21)); r=d[20:].lstrip(b'\0')
    if m[0] or d[:20]!=hashlib.sha1(b'').digest() or r[:1]!=b'\1' or len(r)!=17: raise ValueError('key does not open')
    return r[1:]
def _tab():
    S=[0]*256; p=q=1
    while 1:
        p=p^(p<<1&255)^(0x1b if p&128 else 0); q^=q<<1&255; q^=q<<2&255; q^=q<<4&255; q^=9 if q&128 else 0
        x=q^(q<<1|q>>7)^(q<<2|q>>6)^(q<<3|q>>5)^(q<<4|q>>4); S[p]=(x^0x63)&255
        if p==1: break
    S[0]=0x63; I=[0]*256
    for i,v in enumerate(S): I[v]=i
    def g(a,b):
        r=0
        while b: r^=a if b&1 else 0; a=a<<1^(0x11b if a&128 else 0); b>>=1
        return r
    return S,I,[[g(i,m) for i in range(256)] for m in(14,11,13,9)]
SB,IB,M=_tab()
class Aes:
    def __init__(s,key):
        w=[key[i:i+4] for i in range(0,16,4)]; r=1
        for i in range(4,44):
            t=w[-1]
            if i%4==0: t=bytes(SB[x] for x in t[1:]+t[:1]); t=bytes([t[0]^r])+t[1:]; r=r<<1^(0x11b if r&128 else 0)
            w.append(bytes(a^b for a,b in zip(w[i-4],t)))
        s.k=[b''.join(w[i:i+4]) for i in range(0,44,4)]
    def block(s,c):
        a=[x^y for x,y in zip(c,s.k[10])]
        for r in range(9,-1,-1):
            a=[IB[a[(i-4*(i&3))&15]]^s.k[r][i] for i in range(16)]
            if r:
                b=[]
                for i in range(0,16,4):
                    for j in range(4): b.append(M[0][a[i+j]]^M[1][a[i+(j+1&3)]]^M[2][a[i+(j+2&3)]]^M[3][a[i+(j+3&3)]])
                a=b
        return bytes(a)
    def cbc(s,iv,d):                                       # each packet starts with the same iv; the last odd bytes are not encrypted
        o=[]; n=len(d)&~15
        for i in range(0,n,16): c=d[i:i+16]; o.append(bytes(x^y for x,y in zip(s.block(c),iv))); iv=c
        return b''.join(o)+d[n:]

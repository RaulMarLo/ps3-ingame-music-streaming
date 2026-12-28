"""airkey.h (AirPort key as numbers; private, never publish) and airtab.h (AES tables)"""
import sys; sys.path.insert(0,'../airplay'); import apcrypt as C
k=C.load('../airplay/airport_key.pem'); R=1<<1024; W=lambda v:'{'+','.join('0x%xu'%(v>>32*i&0xffffffff) for i in range(32))+'}'; assert k['p']>>1023 and k['q']>>1023
o='/* p, q, dp, dq, q^-1 mod p, R^2 mod p, R^2 mod q; lowest word first */\n'
for n,v in(('KP',k['p']),('KQ',k['q']),('KDP',k['dp']),('KDQ',k['dq']),('KQI',k['qi']),('KRP',R*R%k['p']),('KRQ',R*R%k['q'])): o+='static const u32 %s[32]=%s;\n'%(n,W(v))
inv=lambda m:-pow(m,-1,1<<32)%(1<<32); o+='#define KPI 0x%xu\n#define KQI0 0x%xu\n'%(inv(k['p']),inv(k['q'])); open('airkey.h','w').write(o)
T=[C.M[0][x]<<24|C.M[2][x]*0|C.M[3][x]<<16|C.M[2][x]<<8|C.M[1][x] for x in C.IB]      # column 14 9 13 11
open('airtab.h','w').write('static const u8 SF[256]={%s};\nAT const u8 IB[256]={%s};\nAT const u32 TD[256]={%s};\n'%(','.join(map(str,C.SB)),','.join(map(str,C.IB)),','.join('0x%xu'%x for x in T)))

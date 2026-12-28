"""sign a VSH plugin with the settings of a plugin that runs on the user's console (DS45Pad), pad it for Cobra, decrypt again and compare"""
import subprocess,sys,struct,os
H=os.path.dirname(os.path.abspath(__file__)); W=H+'/../teepatcher'; T=H+'/../ds45pad/upstream/ps3_ready/plugins/ds45pad/ds45pad_vsh.sprx'
def sce(*a): r=subprocess.run(['tool/scetool',*a],cwd=W,capture_output=True,text=True); return r.stdout+r.stderr
def info(f): return sce('-r','-v','-i',f)
def sign(src,dst):
    o=sce('-v','--template='+T,'--sce-type=SELF','--compress-data=TRUE','--skip-sections=TRUE','--self-add-shdrs=FALSE','-e',src,dst); assert os.path.exists(dst),o
    d=open(dst,'rb').read(); hl,dl=struct.unpack('>QQ',d[16:32]); n=len(d); d+=b'\0'*max(0,hl+dl-n); open(dst,'wb').write(d)
    b=dst+'.dec'; o=sce('-d',dst,b); x=open(b,'rb').read(); os.unlink(b); s=open(src,'rb').read()
    assert x==s or x[:len(s)]==s and not any(x[len(s):]),('decrypted file differs',len(x),len(s),next((i for i in range(min(len(x),len(s))) if x[i]!=s[i]),None))
    print('signed %s: %d bytes + %d padding = %d, header+data %d, decrypts to the same module'%(os.path.basename(dst),n,len(d)-n,len(d),hl+dl)); return d
if __name__=='__main__': sign(os.path.abspath(sys.argv[1]),os.path.abspath(sys.argv[2]))

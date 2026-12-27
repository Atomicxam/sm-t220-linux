#!/usr/bin/python3 -I
"""foto-crtc.py SALIDA.raw [n]: copia lo que la pantalla (t220-simpledrm) tiene puesto. Solo lectura, root."""
import fcntl,glob,mmap,os,struct,sys,time,hashlib
W=lambda n,s:(3<<30)|(s<<16)|(0x64<<8)|n
def io(fd,n,b): b=bytearray(b); fcntl.ioctl(fd,W(n,len(b)),b,True); return bytes(b)
def nombre(fd):
    import ctypes
    s=ctypes.create_string_buffer(64); b=struct.pack('iiiiQQQQQQ',0,0,0,0,64,ctypes.addressof(s),0,0,0,0)
    fcntl.ioctl(fd,W(0,len(b)),bytearray(b),True); return s.value.decode()
import ctypes
for c in sorted(glob.glob('/dev/dri/card*')):
    fd=os.open(c,os.O_RDWR|os.O_CLOEXEC)
    if nombre(fd)=='t220-simpledrm': break
    os.close(fd)
else: sys.exit('sin pantalla')
r=(ctypes.c_uint32*8)()
res=struct.unpack('QQQQIIIIIIII',io(fd,0xA0,struct.pack('QQQQIIIIIIII',0,ctypes.addressof(r),0,0,0,0,0,0,0,0,0,0)))
if res[5]:
    res=io(fd,0xA0,struct.pack('QQQQIIIIIIII',0,ctypes.addressof(r),0,0,0,res[5],0,0,0,0,0,0))
def fb():
    b=struct.pack('QIIIIIII',0,0,r[0],0,0,0,0,0)+bytes(68)
    return struct.unpack_from('QIIII',io(fd,0xA1,b))[3]
N=int(sys.argv[2]) if len(sys.argv)>2 else 1
ids=[]
t=time.time()
while time.time()-t<float(os.environ.get("SEG","3")): ids.append(fb()); time.sleep(.004)
print('fb distintos en 3 s:',sorted(set(ids)),'cambios:',sum(a!=b for a,b in zip(ids,ids[1:])))
i=fb(); _,w,h,p,bpp,d,hd=struct.unpack('7I',io(fd,0xAD,struct.pack('7I',i,0,0,0,0,0,0)))
off=struct.unpack('IIQ',io(fd,0xB3,struct.pack('IIQ',hd,0,0)))[2]
m=mmap.mmap(fd,p*h,mmap.MAP_SHARED,mmap.PROT_READ,offset=off); data=m[:p*h]
open(sys.argv[1],'wb').write(data); print('fb',i,w,h,p,bpp,'no cero %.1f%%'%(100*(1-data.count(0)/len(data))))

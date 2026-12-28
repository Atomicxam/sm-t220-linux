# mide.py ETIQ N : N pares de gestos de vista general en GNOME; por gesto: cuadros del panel, intervalos, CPU del hilo principal, frecuencias y núcleo
import subprocess as sp,time,sys,json,glob,os
E,N=sys.argv[1],int(sys.argv[2]); H=os.sysconf('SC_CLK_TCK')
rd=lambda p:open(p).read().strip()
cu=lambda:int(rd('/sys/module/t220_simpledrm/parameters/cuadros'))
hwr=lambda:int(rd('/proc/pvr/status').split('HWR Event Count:')[1].split()[0])
gs=sp.check_output(['pgrep','-u','user','-x','gnome-shell'],text=True).split()[0]
G=['swipe 400 1338 400 900 450','swipe 400 200 400 1090 450']
def tcpu():
 s=open(f'/proc/{gs}/task/{gs}/stat').read(); f=s[s.rindex(')')+2:].split(); return (int(f[11])+int(f[12]))*1000/H, int(f[36])
def pcpu():
 t=0
 for x in glob.glob(f'/proc/{gs}/task/*/stat'):
  try: s=open(x).read()
  except OSError: continue
  f=s[s.rindex(')')+2:].split(); t+=(int(f[11])+int(f[12]))*1000/H
 return t
fq=lambda i:int(rd(f'/sys/devices/system/cpu/cpufreq/policy{i}/scaling_cur_freq'))//1000
H0=hwr()
for k in range(2*N):
 c0,_=tcpu(); p0=pcpu(); u=cu(); t0=time.monotonic(); g=sp.Popen(['python3','-I','/root/dedo2.py',G[k%2]],stdout=sp.DEVNULL)
 ts=[]; F0=[];F4=[];core=[]
 while time.monotonic()-t0<1.9:
  v=cu()
  if v!=u: ts.append((time.monotonic(),v-u)); u=v
  if len(F0)<(time.monotonic()-t0)/0.02: F0.append(fq(0)); F4.append(fq(4)); core.append(tcpu()[1])
  time.sleep(.002)
 g.wait(); c1,_=tcpu(); p1=pcpu()
 n=sum(d for _,d in ts); act=(ts[-1][0]-ts[0][0]) if len(ts)>1 else 0
 iv=[round((b[0]-a[0])*1000,1) for a,b in zip(ts,ts[1:])]
 print(json.dumps(dict(e=E,k=k,dir=k%2,n=n,act=round(act,3),iv=iv,main=round(c1-c0,1),proc=round(p1-p0,1),f0=F0,f4=F4,core=core)),flush=True)
 time.sleep(0.6)
print(json.dumps(dict(e=E,fin=1,hwr=[H0,hwr()],temp=int(rd('/sys/class/thermal/thermal_zone1/temp')),bat=rd('/sys/class/power_supply/battery/capacity'))),flush=True)

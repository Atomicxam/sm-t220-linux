import json,sys,statistics as st,collections
R=collections.defaultdict(list)
for f in sys.argv[1:]:
 for l in open(f):
  if not l.startswith("{"): continue
  d=json.loads(l)
  if 'fin' in d: print(f,d); continue
  if d['n']<3: continue
  R[d['e']].append(d)
for e,L in R.items():
 n=sum(d['n'] for d in L); act=sum(d['act'] for d in L); iv=sorted(x for d in L for x in d['iv'])
 q=lambda p:iv[min(len(iv)-1,int(p*len(iv)))]
 f0=[x for d in L for x in d['f0']]; f4=[x for d in L for x in d['f4']]; co=collections.Counter(x for d in L for x in d['core'])
 per=[d['n']/d['act'] for d in L if d['act']>0]
 print(f"{e:10s} gestos {len(L):3d} cuadros {n:5d} fps_activo {n/act:5.1f} (mediana por gesto {st.median(per):4.1f}) p50 {q(.5):5.1f} p95 {q(.95):5.1f} p99 {q(.99):5.1f} ms  >50ms {sum(x>50 for x in iv)/len(iv)*100:4.1f}%  main {sum(d['main'] for d in L)/n:4.1f} ms/c  proc {sum(d['proc'] for d in L)/n:4.1f} ms/c  f0 med {st.median(f0)} f4 med {st.median(f4)}  core0-3 {sum(v for k,v in co.items() if k<4)/sum(co.values())*100:3.0f}%")

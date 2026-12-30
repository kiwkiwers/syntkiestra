import pickle,numpy as np,json,re,sys; sys.path[:0]=['/tmp/rec']; from newins import NM
A=pickle.load(open('/tmp/red/A.pickle','rb')); P=pickle.load(open('/tmp/red/P.pickle','rb')); ids=sorted(A)
FC=np.array([63*2**(i/3) for i in range(24)])
s=open('../../ui/index.html').read()
R=json.loads('['+re.search(r'const REACH=\[([^\]]*)\]',s).group(1)+']')
rows=[]
KIND={}
import re as _r
for m in _r.finditer(r"\['((?:[^'\\\\]|\\\\')*)','[^']*','[^']*','(\w+)','(\w*)','",s): KIND[m.group(1).replace("\\'","'")]=m.group(2)
for i in ids:
    kd=KIND.get(NM[i].replace('Sean-nos','Sean-nós'),'?'); part='early' if kd=='pluck' else 'mid'
    d=A[i]; f=d['m']; ks=sorted(f); br=[];na=[];nz=[]
    for k in ks:
        x=10**(f[k][part]/10); f0=440*2**((k-69)/12)
        c=np.exp((x*np.log(FC)).sum()/x.sum()); hi=10*np.log10(x[FC>2200].sum()/x.sum()+1e-6); br.append((k,hi,np.log2(c/f0)))
        na.append((k,10*np.log10(x[(FC>780)&(FC<2100)].sum()/x[(FC<650)].sum().clip(1e-9)+1e-6))); nz.append((k,np.max(f[k]['noise']+np.array([0,0,1,2]))))
    att=np.median([d['p'][k]['att'] for k in d['p']]); lf=np.median([d['f'][k]['lev'] for k in d['f']]); lp=np.median([d['p'][k]['lev'] for k in d['p']])
    rows.append(dict(kd=kd,i=i,n=NM[i],ks=ks,br=br,na=na,nz=nz,att=att,lf=lf,lp=lp))
# against what is usual at that height
def rel(key,j=1):
    X=[];Y=[]
    for r in rows:
        for t in r[key]: X.append(t[0]);Y.append(t[j])
    X=np.array(X);Y=np.array(Y); c=np.polyfit(X,Y,2); return {r['i']:float(np.mean([t[j]-np.polyval(c,t[0]) for t in r[key]])) for r in rows}
br,na,nz=rel('br'),rel('na'),rel('nz'); lf={r['i']:r['lf'] for r in rows}
G={r['i']:r['kd'] for r in rows}
def pc(d,i,p,same=False):
    v=[d[k] for k in d if not same or (G[k]=='pluck')==(G[i]=='pluck')]; return np.percentile(v,p)
tags={}
for r in rows:
    i=r['i'];t=[];kd=r['kd']
    if br[i]<pc(br,i,30,1):t.append('dark')
    if br[i]>pc(br,i,70,1):t.append('bright')
    nk={k:nz[k] for k in nz if G[k]==kd}
    if kd in('flute','reed','voice') and nz[i]>np.percentile([nz[k] for k in nz if G[k] in('flute','reed','voice')],72):t.append('breathy')
    if kd=='bow' and nz[i]>np.percentile(list(nk.values()),62):t.append('rough')
    if na[i]>pc(na,i,74,1):t.append('nasal')
    if lf[i]<pc(lf,i,24,1):t.append('soft')
    if lf[i]>pc(lf,i,78,1):t.append('loud')
    tags[i]=t
if __name__=='__main__':
    for t in ('dark','bright','breathy','rough','nasal','soft','loud'): print(t.upper(),', '.join(NM[i] for i in ids if t in tags[i])); print()
    print('none:',', '.join(NM[i] for i in ids if not tags[i]))

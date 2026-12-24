import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; import sol,collections,numpy as np,pickle; from scipy.signal import get_window; from multiprocessing import Pool
sol.init(); BC=100*2**(np.arange(0,22)/3.)
def one(f):
    I=sol.info(f); y,sr=sol.rd(f); y=np.asarray(y,float); f0=440*2**((I['note']-69)/12); e=np.sqrt(np.convolve(y*y,np.ones(960)/960,'same')); on=np.argmax(e>.2*np.percentile(e,90)); W=int(.4*sr); w=get_window('blackman',W); g=(w**2).sum()
    seg=[y[i:i+W] for i in range(on+int(.25*sr),min(len(y)-W,on+int(2.4*sr)),W//2)]
    if len(seg)<2: return None
    P=np.mean([np.abs(np.fft.rfft(s*w))**2 for s in seg],0)/g/sr*2; fr=sr/W      # power density
    b0=int(f0/fr); r=np.arange(int(.97*f0/fr),int(1.03*f0/fr)+2); 
    # pitch: best sum over harmonics
    best=(0,f0)
    for c in np.linspace(-40,40,33):
        ff=f0*2**(c/1200); s=sum(np.log(P[int(round(k*ff/fr))]+1e-20) for k in range(1,min(12,int(9000/ff)))) if ff<4000 else 0
        if best[0]==0 or s>best[0]: best=(s,ff)
    f1=best[1]; K=int(min(12000,.45*sr)/f1); L=np.zeros(K);H=np.zeros(K);Q=np.zeros(K)
    for k in range(1,K+1):
        c=k*f1/fr; hw=5; a=int(round(c)); H[k-1]=np.median(P[int((k+.5)*f1/fr)-3:int((k+.5)*f1/fr)+4]) ; q=np.r_[P[int(c-.18*f1/fr)-2:int(c-.18*f1/fr)+3],P[int(c+.18*f1/fr)-2:int(c+.18*f1/fr)+3]]; Q[k-1]=np.mean(q); L[k-1]=max(0,(P[a-hw:a+hw+1]-Q[k-1]).sum())*fr
    nb=np.array([10*np.log10(P[int(c/1.12/fr):max(int(c/1.12/fr)+1,int(c*1.12/fr))].mean()+1e-20) for c in BC])   # all, density
    nh=np.array([10*np.log10(np.mean([H[k] for k in range(K) if c/1.2<=(k+1.5)*f1<c*1.2] or [np.nan])+1e-20) for c in BC])   # halfway density
    nq=np.array([10*np.log10(np.mean([Q[k] for k in range(K) if c/1.2<=(k+1)*f1<c*1.2] or [np.nan])+1e-20) for c in BC])
    tot=10*np.log10(P.sum()*fr); tone=10*np.log10(L.sum()+1e-20)
    return dict(ins=I['ins'],tech=I['tech'],note=I['note'],dyn=I['dyn'],string=I['string'],f=f1,L=10*np.log10(L+1e-20),tot=tot,tone=tone,nh=nh,nq=nq,all=nb)
if __name__=='__main__':
    F=[]
    for i in sol.Z.infolist():
        q=i.filename.split('/')
        if i.filename.endswith('.wav') and q[-3] in('Violin','Viola','Violoncello','Contrabass') and q[-2] in('col_legno_tratto','artificial_harmonic','artificial_harmonic_tremolo','ordinario') and sol.info(i.filename)['note'] and (q[-2]!='ordinario' or sol.info(i.filename)['dyn']=='mf'): F.append(i.filename)
    with Pool(2,initializer=sol.init) as p: R=[r for r in p.map(one,F,chunksize=8) if r]
    pickle.dump(R,open(REC+'/tratto.pkl','wb')); print(len(F),len(R),collections.Counter((r['ins'],r['tech'],r['dyn']) for r in R))
    for ins in('Violin','Viola','Violoncello','Contrabass'):
        for t in('ordinario','col_legno_tratto','artificial_harmonic','artificial_harmonic_tremolo'):
            q=[r for r in R if r['ins']==ins and r['tech']==t]
            if not q: continue
            print(ins,t,len(q),'tone share: tone-total %.1f'%np.median([r['tone']-r['tot'] for r in q]),'level %.1f'%np.median([r['tot'] for r in q]),'noise halfway density re total by band 200 400 800 1600 3200 6400 10k:',np.round(np.nanmedian([r['nh']-r['tot'] for r in q],0)[[3,6,9,12,15,18,20]]),'near harm:',np.round(np.nanmedian([r['nq']-r['nh'] for r in q],0)[[3,6,9,12,15,18]]),'tone h1-10',np.round(np.median([np.pad(r['L'][:10]-r['tone'],(0,10-min(10,len(r['L']))),constant_values=-60) for r in q],0)))

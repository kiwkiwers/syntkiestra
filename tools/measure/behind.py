import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; import sol,collections,numpy as np,pickle; from scipy.signal import welch,find_peaks,get_window
sol.init(); F=collections.defaultdict(list)
for i in sol.Z.infolist():
    q=i.filename.split('/')
    if i.filename.endswith('.wav') and q[-3] in('Violin','Viola','Violoncello','Contrabass'): F[q[-3],q[-2]].append(i.filename)
print({k:len(v) for k,v in F.items() if 'behind' in k[1] or 'tratto' in k[1] or 'harmonic' in k[1] or 'trem' in k[1]})
for k,v in F.items():
    if 'behind' not in k[1]: continue
    for f in v:
        y,sr=sol.rd(f); y=np.asarray(y,float); e=np.sqrt(np.convolve(y*y,np.ones(960)/960,'same')); on=np.argmax(e>.1*np.percentile(e,95)); z=y[on+int(.2*sr):on+int(2.*sr)]
        W=len(z); Z=20*np.log10(np.abs(np.fft.rfft(z*get_window('blackmanharris',W)))/W/.36*2+1e-9); fr=np.fft.rfftfreq(W,1/sr); 
        from scipy.ndimage import median_filter
        sm=median_filter(Z,size=int(120/fr[1])|1); p,_=find_peaks(Z,height=Z.max()-26,distance=int(40/fr[1])); p=p[Z[p]>sm[p]+12]; p=p[np.argsort(-Z[p])][:7]
        P=10**(Z/10); c=(P*fr).sum()/P.sum(); ton=sum(P[max(0,q-int(12/fr[1])):q+int(12/fr[1])].sum() for q in p)/P.sum(); es=e[on:on+int(2*sr)][::480]; 
        print(f.split('/')[-1][:-4],'len %.1f'%(len(y)/sr),'centre %d'%c,'tonal %.0f%%'%(100*ton),'level %.0f'%(10*np.log10((z*z).mean())),'wobble %.1f dB'%(20*np.log10(es[20:]+1e-9)).std(),' '.join('%d:%d'%(fr[q],Z[q]-Z.max()) for q in sorted(p)))

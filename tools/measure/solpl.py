import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# plucked and struck notes of OrchideaSOL: the tone just after the stroke, how each part dies away
import sys; from sol import *; import sol
def one(name):
    try:
        I=info(name)
        if I['note'] is None: return None
        x,sr=rd(name); x=x-x.mean(); f=440*2**((I['note']-69)/12); e=np.sqrt(np.convolve(x*x,np.ones(88)/88,'same')); pk=np.argmax(e[:int(1.5*sr)]); on=pk
        while on>0 and e[on]>.1*e[pk]: on-=1
        y=x[max(0,on-int(.03*sr)):on+int(3.2*sr)]; hop=int(sr*.004); f0,c=an.track(y,sr,f,hop,per=6); st=int(.05*sr/hop); md=np.median(f0[st:st+int(.15*sr/hop)])
        if abs(1200*np.log2(md/f))>80: return dict(I,fail=True)
        r=an.harm(y,sr,np.full(len(f0),md),hop,P=max(4,int(round(md*.02))))
        if r is None: return dict(I,fail=True)
        A,N,t=r; t=t-.03; L=20*np.log10(A+1e-7); w=(t>.012)&(t<.05); M=10*np.log10((10**(L[w]/10)).mean(0)); T=10*np.log10((10**(M/10)).sum()); Nn=10*np.log10((N[w]**2).mean(0)+1e-14); t60=[]
        for k in range(min(24,L.shape[1])):
            l=L[:,k]; fl=np.median(l[-30:]) if len(l)>60 else -140; a=np.where((t>.02)&(l>max(fl+8,l[(t>.0)&(t<.06)].max()-28)))[0]
            if len(a)<8: t60.append(np.nan); continue
            br=np.where(np.diff(a)>4)[0]; a=a[:br[0]+1] if len(br) else a
            if len(a)<8 or t[a[-1]]-t[a[0]]<.025: t60.append(np.nan); continue
            s=np.polyfit(t[a],l[a],1)[0]; t60.append(-60/s if s<-5 else np.nan)
        # the knock: energy in the first 12 ms against what follows, by band
        return dict(I,f0=md,cents=1200*np.log2(md/f),M=M-T,N=Nn-T,level=T,t60=np.array(t60),rise=float((pk-on)/sr*1000))
    except Exception as ex: return dict(name=name,err=repr(ex))
if __name__=='__main__':
    sol.init(); L=[i.filename for i in sol.Z.infolist() if i.filename.endswith('.wav') and '/Strings/' in i.filename and i.filename.split('/')[-2] in('pizzicato_l_vib','col_legno_battuto','pizzicato_secco','pizzicato_bartok')]; print(len(L))
    with Pool(2,init) as P: R=P.map(one,L,chunksize=16)
    ok=[r for r in R if r and 'M' in r]; print(len(ok),[r for r in R if r and 'err' in r][:2]); pickle.dump(ok,open(REC+'/solpl.pkl','wb'))
    for ins in('Violin','Viola','Violoncello','Contrabass'):
        for t in('pizzicato_l_vib','pizzicato_secco','col_legno_battuto'):
            q=[r for r in ok if r['ins']==ins and r['tech']==t]; print(ins,t,len(q),{d:round(float(np.median([r['level'] for r in q if r['dyn']==d]))) for d in sorted({r['dyn'] for r in q})})
            for a,b in((0,40),(40,48),(48,55),(55,62),(62,69),(69,76),(76,84),(84,110)):
                z=[r for r in q if a<=r['note']<b]
                if len(z)>=3: G=np.array([[np.nanmedian(r['t60'][i:j]) if np.isfinite(r['t60'][i:j]).any() else np.nan for i,j in((0,1),(1,3),(3,7),(7,20))] for r in z]); print('   %d-%d n=%d T60 %s | %s'%(a,b,len(z),' '.join('%.2f'%x for x in np.nanmedian(G,0)),' '.join('%.0f'%x for x in np.median([r['M'][:10] for r in z if len(r['M'])>=10] or [[0]],0))))

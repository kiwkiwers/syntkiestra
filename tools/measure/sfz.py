import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; import sol,an,collections,numpy as np,pickle; from multiprocessing import Pool
TS=np.array([0,10,20,40,60,90,130,180,250,350,500,700,1000,1400])/1000.
def one(f):
    I=sol.info(f); y,sr=sol.rd(f); y=np.asarray(y,float); y=y-y.mean(); f0=440*2**((I['note']-69)/12); hop=int(sr*.004)
    try:
        t0,c=an.track(y,sr,f0,hop); m=np.median(t0[c>.5]) if (c>.5).sum()>20 else f0
        if abs(1200*np.log2(m/f0))>60: m=f0
        r=an.harm(y,sr,np.full(len(t0),m),hop)
    except Exception: return None
    if r is None: return None
    A,N,t=r; p=(A**2).sum(1); L=10*np.log10(p+1e-14); pk=L.max(); on=np.argmax(L>pk-20); 
    end=len(L)-1-np.argmax(L[::-1]>pk-30); s=(t>t[on]+.9)&(t<min(t[on]+2.,t[end]-.2))
    if s.sum()<30: s=(t>t[on]+.6)&(t<t[end]-.15)
    if s.sum()<20: return None
    st=np.median(L[s]); M=10*np.log10((A[s]**2).mean(0)+1e-14); k=np.arange(1,min(13,A.shape[1]+1)); ok=M[:len(k)]>M.max()-40
    env=np.interp(t[on]+TS,t,L)-st; br=[]
    for T in TS:
        i=(t>t[on]+T-.012)&(t<t[on]+T+.012); d=10*np.log10((A[i][:,:len(k)]**2).mean(0)+1e-14)-M[:len(k)]; br.append(np.polyfit(np.log2(k[ok]),d[ok],1)[0] if ok.sum()>3 else np.nan)
    return dict(ins=I['ins'],tech=I['tech'],dyn=I['dyn'],note=I['note'],env=env,br=np.array(br),peak=(L[on:on+int(.3/.004)]).max()-st,tp=t[on+np.argmax(L[on:on+int(.3/.004)])]-t[on],lev=st,pklev=L.max(),M=M)
if __name__=='__main__':
    sol.init(); F=[]
    for i in sol.Z.infolist():
        q=i.filename.split('/')
        if i.filename.endswith('.wav') and q[-2] in('sforzato','ordinario') and sol.info(i.filename)['note'] and q[-3] in('Violin','Viola','Violoncello','Contrabass','Flute','Oboe','Clarinet_Bb','Bassoon','Horn','Trumpet_C','Trombone','Bass_Tuba','Alto_Sax','Accordion'): F.append(i.filename)
    sf=[f for f in F if '/sforzato/' in f]; keys={(sol.info(f)['ins'],sol.info(f)['note']) for f in sf}; od=[f for f in F if '/ordinario/' in f and sol.info(f)['dyn']=='mf' and (sol.info(f)['ins'],sol.info(f)['note']) in keys and sol.info(f)['string'] in('N','1c','2c','3c','4c')]
    with Pool(2,initializer=sol.init) as p: R=[r for r in p.map(one,sf+od,chunksize=8) if r]
    pickle.dump(R,open(REC+'/sfz.pkl','wb')); print('times ms',(TS*1000).astype(int))
    for ins in sorted({r['ins'] for r in R}):
        for t in('sforzato','ordinario'):
            q=[r for r in R if r['ins']==ins and r['tech']==t]
            if len(q)>2: print('%-11s %-9s n=%3d peak %+.1f at %3.0f ms | env'%(ins,t,len(q),np.median([r['peak'] for r in q]),1000*np.median([r['tp'] for r in q])),np.round(np.median([r['env'] for r in q],0),1),'| brighter dB/oct',np.round(np.nanmedian([r['br'] for r in q],0),1),'| lev %.0f'%np.median([r['lev'] for r in q]),collections.Counter(r['dyn'] for r in q))

import sys; from solfit import *
SZ={'Violin':1,'Viola':.8,'Violoncello':.52,'Contrabass':.36}
def prs(ins,tech,base,btech,only=None,same=True):   # against another technique of the same player
    P=[]
    for r in ALL[ins,tech]:
        if only and r['dyn'] not in only: continue
        c=[q for q in IX.get((base,btech,r['note'],r['dyn']),[]) if not same or q['string']==r['string'] or q['string']=='N']
        if not c: continue
        K=min([len(r['M'])]+[len(q['M']) for q in c]); M=lev(r['M'][:K]); m=lev(10*np.log10(np.mean([10**(q['M'][:K]/10) for q in c],0))); nn=10*np.log10(np.mean([10**(q['N'][:K]/10) for q in c],0))
        ok=(np.maximum(M,m)>-58)&(np.maximum(M-r['N'][:K],m-nn)>4)&(r['f0']*np.arange(1,K+1)<13000)
        P.append(dict(f0=float(r['f0']),note=r['note'],M=M,m=m,w=ok.astype(float),lv=r['level']-np.mean([q['level'] for q in c]),N=r['N'][:K],n=nn,dyn=r['dyn'],string=r['string'],am=r['am']))
    return P
def pool(G,ls,lb,name):
    """G: {ins: pairs}; one curve for all of them (frequencies over size) against one each"""
    D=[(p['f0']/SZ[i],p['M']-p['m'],p['w']) for i,P in G.items() for p in P]; s,b=fit(D,ls,lb)
    print(name)
    for i,P in G.items():
        s1,b1=fit(data(P),ls,lb); print('   %-12s n=%3d nothing %.1f (%.1f) | together %.1f (%.1f) | alone %.1f (%.1f) | level %+.1f'%(i,len(P),*rms(P),*rms(P,s,b,size=SZ[i]),*rms(P,s1,b1),np.median([p['lv'] for p in P])))
    return s,b
if __name__=='__main__':
    St=('Violin','Viola','Violoncello','Contrabass')
    pool({i:pairs(i+'+sordina','ordinario',i)+prs(i+'+sordina','tremolo',i,'tremolo') for i in St},.5,.3,'sordina (with tremolo pairs)')
    pool({i:pairs(i,'sul_ponticello') for i in St},.5,.3,'ponticello')
    pool({i:prs(i,'sul_ponticello_tremolo',i,'tremolo') for i in St},.5,.3,'ponticello in tremolo')
    pool({i:prs(i,'sul_tasto_tremolo',i,'tremolo') for i in St[1:]},.5,.3,'tasto in tremolo')
    pool({i:pairs(i,'tremolo') for i in St},.5,.3,'tremolo')

import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# What each technique changes, from OrchideaSOL: pairs of the same note, string and loudness
import sys,re,pickle,collections,numpy as np
import techfit; from techfit import fit,ev,KN,FC
R=pickle.load(open(REC+'/sol.pkl','rb')); IX=collections.defaultdict(list)
for r in R:
    if abs(r['cents'])<45 and not re.search(r'R\d',r['fix']): IX[r['ins'],r['tech'],r['note'],r['dyn']].append(r)
ALL=collections.defaultdict(list)
for k,v in IX.items(): ALL[k[0],k[1]]+=v
def lev(M): return M-10*np.log10((10**(M/10)).sum())
def norm(ins,r,same_string=True,dyn=None):
    """the same note played ordinarily: exact, or its neighbours a semitone away"""
    O=[]
    for dn in (0,1,-1):
        c=IX.get((ins,'ordinario',r['note']+dn,dyn or r['dyn']),[])+IX.get((ins,'ordinario_high_register',r['note']+dn,dyn or r['dyn']),[])
        if same_string and r['string']!='N': c=[q for q in c if q['string']==r['string']] or []
        O+=c
        if O and dn==0: return O
    return O
def pairs(ins,tech,base=None,dyn=None,same=True,only=None):
    P=[]
    for r in ALL[ins,tech]:
        if only and r['dyn'] not in only: continue
        c=norm(base or ins,r,same,dyn)
        if not c: continue
        K=min([len(r['M'])]+[len(q['M']) for q in c]); M=lev(r['M'][:K]); m=lev(10*np.log10(np.mean([10**(q['M'][:K]/10) for q in c],0))); nn=10*np.log10(np.mean([10**(q['N'][:K]/10) for q in c],0))
        # a harmonic counts where it stands out of the noise in either
        ok=(np.maximum(M,m)>-58)&(np.maximum(M-r['N'][:K],m-nn)>4)&(r['f0']*np.arange(1,K+1)<13000)
        P.append(dict(f0=float(r['f0']),note=r['note'],M=M,m=m,w=ok.astype(float),lv=r['level']-np.mean([q['level'] for q in c]),N=r['N'][:K],n=nn,dyn=r['dyn'],string=r['string'],am=r['am']))
    return P
def data(P): return [(p['f0'],p['M']-p['m'],p['w']) for p in P]
def rms(P,s=None,b=None,amt=1,size=1):
    e=[]
    for p in P:
        d=p['M']-p['m']
        if s is not None: 
            d=d-amt*ev(s,b,p['f0']/size,len(d)); 
        g=p['w']>0
        if g.any(): d=d-0; e.append(np.abs(d[g]))
    e=np.concatenate(e); return float(np.sqrt((e**2).mean())),float(np.median(e))
def nz(P): return float(np.median([10*np.log10((10**(p['N'][:20]/10)).sum())-10*np.log10((10**(p['n'][:20]/10)).sum()) for p in P]))
def show(n,P,ls=.5,lb=.3,old=None,size=1,q=True):
    if len(P)<5: print(n,'too few',len(P)); return None
    s,b=fit(data(P),ls,lb); a=rms(P); z=rms(P,s,b); o=rms(P,*old,size=size) if old else (0,0)
    print('%-34s n=%3d  does nothing %.1f (%.1f)  now %.1f (%.1f)  fitted %.1f (%.1f) dB | level %+.1f  noise %+.1f'%(n,len(P),*a,*o,*z,np.median([p['lv'] for p in P]),nz(P)))
    if q: print('      s',' '.join('%+.0f'%x for x in s)); print('      b',' '.join('%d:%+.0f'%(f,x) for f,x in list(zip(FC,b))[2::2]))
    return s,b
def old(name):
    t=open('../../Source/engine/TechData.h').read(); nm=re.search(r'enum Curve \{ (.*?), kCurves',t).group(1).split(', '); g=re.findall(r'\{ ([-\d, ]+) \}',t); i=nm.index(name) if name in nm else -1; return None if i<0 else np.array([int(x) for x in g[i].split(',')])/10.,np.array([int(x) for x in g[len(nm)+i].split(',')])/10.
if __name__=='__main__':
    Q=len(sys.argv)<2
    for i,z in(('Violin',1),('Viola',.8),('Violoncello',.52),('Contrabass',.36)):
        show(i+' sordina',pairs(i+'+sordina','ordinario',i),old=old('SORDINO'),size=z,q=Q)
        if i!='Contrabass': show(i+' piombo',pairs(i+'+sordina_piombo','ordinario',i),old=old('SORDINO'),size=z,q=Q)
        show(i+' pont',pairs(i,'sul_ponticello'),old=old('PONTICELLO'),size=z,q=Q)
        show(i+' tremolo',pairs(i,'tremolo'),old=old('TREMOLO'),size=z,q=Q)
        if i!='Violin': show(i+' tasto trem',pairs(i,'sul_tasto_tremolo'),old=old('TASTO'),size=z,q=Q)
        show(i+' pont trem',pairs(i,'sul_ponticello_tremolo'),old=old('PONTICELLO'),size=z,q=Q)
        show(i+' legno tratto',pairs(i,'col_legno_tratto'),old=old('LEGNO'),size=z,q=Q)
    for i in('Flute','Oboe','Clarinet_Bb','Bassoon'):
        show(i+' flutter',pairs(i,'flatterzunge'),old=old('FLUTTER_FLUTE' if i=='Flute' else 'FLUTTER_REED'),q=Q)
    show('Flute aeolian+ord',pairs('Flute','aeolian_and_ordinario'),q=Q); show('Clarinet aeolian+ord',pairs('Clarinet_Bb','aeolian_and_ordinario'),q=Q)
    for i in('Flute','Oboe'): show(i+' discoloured',pairs(i,'discolored_fingering'),q=Q)
    for i in('Bassoon','Oboe'): show(i+' mute',pairs(i+'+sordina','ordinario',i),q=Q)
    show('Tuba bisb',pairs('Bass_Tuba','bisbigliando'),q=Q)
    for i in('Horn','Trumpet_C','Trombone','Bass_Tuba'):
        show(i+' flutter',pairs(i,'flatterzunge'),q=Q); show(i+' brassy against ff',pairs(i,'brassy'),q=Q)
    show('Horn stopped',pairs('Horn','stopped'),q=Q); show('Horn mute',pairs('Horn+sordina','ordinario','Horn'),old=old('MUTE_HORN'),q=Q); 
    P=pairs('Bass_Tuba+sordina','ordinario','Bass_Tuba',dyn='mf'); show('Tuba mute',P,old=old('MUTE_TUBA'),q=Q)
    for i in('Trumpet_C','Trombone'):
        for m,t in(('cup','ordinario'),('harmon','ordinario'),('straight','ordinario'),('wah','ordinario_closed'),('wah','ordinario_open')): show(f'{i} {m} {t}',pairs(f'{i}+sordina_{m}',t,i),q=Q)

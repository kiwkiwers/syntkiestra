import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# Writes Source/engine/TechData.h: Philharmonia Orchestra (techgen.py) and OrchideaSOL together
import sys,os; from solfit2 import *
import techgen as G   # the Philharmonia's pairs
PL=pickle.load(open(REC+'/solpl.pkl','rb'))
def struck(ins,tech):
    P=[]
    for r in PL:
        if r['ins']!=ins or r['tech']!=tech or abs(r['cents'])>45: continue
        c=norm(ins,r)
        if not c: continue
        K=min([len(r['M'])]+[len(q['M']) for q in c]); M=lev(r['M'][:K]); m=lev(10*np.log10(np.mean([10**(q['M'][:K]/10) for q in c],0)))
        ok=(np.maximum(M,m)>-62)&(r['f0']*np.arange(1,K+1)<12000)&((M-r['N'][:K]>2)|(m>-40))
        P.append(dict(f0=float(r['f0']),note=r['note'],M=M,m=m,w=ok.astype(float),lv=r['level']-np.mean([q['level'] for q in c]),N=r['N'][:K],n=r['N'][:K]))
    return P
C={}; order=[]; PI0={'Violin':'violin','Viola':'viola','Violoncello':'cello','Contrabass':'double-bass'}
def put(n,P,ls=.45,lb=.28,extra=None,w=1,help=''):
    D=data(P)+[(f,d,np.asarray(x)*w) for f,d,x in (extra or [])]; s,b=fit(D,ls,lb); a=rms(P); z=rms(P,s,b); C[n]=(s,b); order.append((n,help)); print('%-22s n=%3d+%3d  nothing %.1f (%.1f)  fitted %.1f (%.1f) | level %+.1f noise %+.1f'%(n,len(P),len(extra or []),*a,*z,np.median([p['lv'] for p in P]),nz(P)))
S4=(('VN','Violin','violin'),('VA','Viola','viola'),('VC','Violoncello','cello'),('CB','Contrabass','bass'))
for a,i,h in S4: put('SORDINO_'+a,pairs(i+'+sordina','ordinario',i)+prs(i+'+sordina','tremolo',i,'tremolo'),extra=G.SORD if a=='VN' else None,w=1.6,help='sordino, '+h)
for a,i,h in S4[:3]: put('LEAD_'+a,pairs(i+'+sordina_piombo','ordinario',i)+prs(i+'+sordina_piombo','tremolo',i,'tremolo'),help='practice mute, '+h)
for a,i,h in S4: put('PONT_'+a,pairs(i,'sul_ponticello')+prs(i,'sul_ponticello_tremolo',i,'tremolo'),extra=G.PONT if a=='VN' else None,w=.9,help='towards the bridge, '+h)
C['PONT_FAR']=G.C['PONTICELLO']; order.append(('PONT_FAR','at the bridge, violin'))
for a,i,h in S4:
    if a=='VN': C['TASTO_VN']=G.C['TASTO']; order.append(('TASTO_VN','over the fingerboard, violin'))
    else: put('TASTO_'+a,prs(i,'sul_tasto_tremolo',i,'tremolo'),help='over the fingerboard, '+h)
for a,i,h in S4: put('TREMOLO_'+a,pairs(i,'tremolo'),help='tremolo, '+h)
# plucked and struck: not a change but a tone of their own; how the string was bowed doesn't matter any more
phl=G.PL
def own(n,i,tech,philtech,help,K0=30):
    D=[]; nn=[0,0]
    for r in PL:
        if r['ins']!=i or r['tech'] not in tech or abs(r['cents'])>45: continue
        K=min(K0,len(r['M'])); M=r['M'][:K]; D.append((float(r['f0']),M,((M>-62)&(M-r['N'][:K]>2)&(r['f0']*np.arange(1,K+1)<12000))*1.)); nn[0]+=1
    for o in phl.get(philtech,[]) if philtech else []:
        K=min(K0,len(o['M'])); M=o['M'][:K]; D.append((float(o['f0']),M,((M>-58)&(o['f0']*np.arange(1,K+1)<12000))*1.5)); nn[1]+=1
    k0=-9.6*np.log2(KN); D2=[(f,m-np.interp(np.log2(np.arange(1,len(m)+1)),np.log2(KN),k0),w) for f,m,w in D]; s,b=fit(D2,.4,.3); e=np.concatenate([np.abs(d-ev(s,b,f,len(d)))[w>0] for f,d,w in D2])
    print('%-12s %s left %.1f (%.1f)'%(n,nn,np.sqrt((e**2).mean()),np.median(e))); C[n]=(s+k0,b); order.append((n,help))
for a,i,h in S4: own('LEGNO_'+a,i,('col_legno_battuto',),(PI0[i],'arco-col-legno-battuto'),'struck with the wood, '+h)
for a,i,h in S4: own('PIZZ_'+a,i,('pizzicato_l_vib','pizzicato_secco'),(PI0[i],'pizz-normal'),'plucked, '+h)
for a,i,h,e in(('FL','Flute','flute',G.FLFL),('OB','Oboe','oboe',None),('CL','Clarinet_Bb','clarinet',G.FLRD),('BN','Bassoon','bassoon',G.FLRD)): put('FLUTTER_'+a,pairs(i,'flatterzunge'),extra=e,help='flutter tongue, '+h)
put('COLOUR_FL',pairs('Flute','discolored_fingering',dyn=None),help='another fingering, flute'); put('COLOUR_OB',pairs('Oboe','discolored_fingering'),help='another fingering, oboe')
for a,i,h in(('HN','Horn','horn'),('TP','Trumpet_C','trumpet'),('TB','Trombone','trombone')): put('BRASSY_'+a,pairs(i,'brassy'),help='forced until it blares, '+h)
put('STRAIGHT_HN',pairs('Horn+sordina','ordinario','Horn'),extra=G.MHORN,help='straight mute, horn'); put('STOPPED_HN',pairs('Horn','stopped'),help='stopped with the hand, horn')
for a,i,h in(('TP','Trumpet_C','trumpet'),('TB','Trombone','trombone')):
    for m,t,n in(('straight','ordinario','STRAIGHT'),('cup','ordinario','CUP'),('harmon','ordinario','HARMON')): put(n+'_'+a,pairs(f'{i}+sordina_{m}',t,i),help=m+' mute, '+h)
put('STRAIGHT_BT',pairs('Bass_Tuba+sordina','ordinario','Bass_Tuba',dyn='mf'),extra=G.MTUBA,w=2,help='mute, tuba')
for a,i,h in S4: put('DRAG_'+a,pairs(i,'col_legno_tratto'),help='the wood of the bow drawn along the string, '+h)
# harmonics: the tone itself, by its own partials and by frequency
H={}
phil=pickle.load(open(REC+'/tech.pkl','rb')); PI={'Violin':'violin','Viola':'viola','Violoncello':'cello','Contrabass':'double-bass'}
for a,i,h in S4:
    D=[];n=[0,0]
    for r in ALL[i,'artificial_harmonic']:
        K=min(24,len(r['M'])); M=r['M'][:K]; w=((M>-58)&(M-r['N'][:K]>3)&(r['f0']*np.arange(1,K+1)<13000)); 
        if M[0]>-14: D.append((float(r['f0']),M,w*1.)); n[0]+=1
    for r in phil:
        if r['ins']==PI[i] and r['tech'] in('natural-harmonic','artificial-harmonic','arco-harmonic') and abs(r['cents'])<70:
            M,N,_,_=techfit.prep(r); K=min(24,len(M)); M=M[:K]; w=((M>-58)&(M-N[:K]>3)&(r['f0' ] if False else (440*2**((r['note']-69)/12)*np.arange(1,K+1)<13000)))
            if M[0]>-14: D.append((440*2**((r['note']-69)/12),M,w*1.)); n[1]+=1
    # fundamental at zero, no pull towards nothing by harmonic number
    k0=[-0.,-14,-22,-28,-32,-36,-39,-42,-46,-50,-55,-59,-63,-67,-71,-75]; D2=[(f,m-m[0]-np.interp(np.log2(np.arange(1,len(m)+1)),np.log2(KN),k0),w) for f,m,w in D]; s,b=fit(D2,.4,.35); b0=np.array([ev(s,b,f,1)[0] for f,_,_ in D])
    e=np.concatenate([np.abs(d-ev(s,b,f,len(d)))[w>0] for f,d,w in D2]); med=np.array([np.nanmedian([m[k]-m[0] if k<len(m) and w[k] else np.nan for _,m,w in D]) for k in range(12)])
    print('harmonics',i,n,'left %.1f dB'%np.median(e),'tone',' '.join('%.0f'%x for x in med)); C['HARMONIC_'+a]=(s+np.array(k0),b); order.append(('HARMONIC_'+a,'the tone of a harmonic, '+h))
pickle.dump((C,order),open(REC+'/solc.pkl','wb'))
# above 5 kHz the quiet recordings are mostly noise: a mute or a blare doesn't rise any further there
for n in C:
    if n.split('_')[0] in('LEAD','SORDINO','BRASSY','STRAIGHT','STOPPED','CUP','HARMON'):
        s,b=C[n]; i=np.searchsorted(FC,5200); top=max(b[i-1],0)*1.0+(7 if n.startswith('LEAD') else 3 if n.startswith('SORDINO') else 2); C[n]=(s,np.r_[b[:i],[min(x,top-1.5*k) for k,x in enumerate(b[i:])]])
def row(v): return '{ '+', '.join('%d'%round(10*x) for x in v)+' }'
g={}
names=[n for n,_ in order]
out='''// Generated by tools/measure/solgen.py: do not edit by hand.
//
// What playing techniques do to the tone, as numbers: single notes played with each technique against the same player's
// ordinary note, just as high and as loud and on the same string. From OrchideaSOL (Ircam) and from the Philharmonia Orchestra.
// A change belongs partly to the number of the harmonic (where the bow touches the string) and partly to its frequency
// (what a mute does to the bridge). Plucked, struck and touched strings (LEGNO, PIZZ, HARMONIC) are
// not changes but tones of their own, relative to the whole.
#pragma once
#include <cstdint>

namespace sk::technique::data
{
enum Curve { %s, kCurves };
constexpr int kKnots = 16, kBands = %d;   // harmonics as in PlayersData.h; thirds of an octave from 50 Hz
// tenths of a decibel: by harmonic, by frequency
constexpr int16_t kBy[kCurves][kKnots] = {
%s
};
constexpr int16_t kHz[kCurves][kBands] = {
%s
};
}
'''%(', '.join(names),len(FC),'\n'.join('  '+row(C[n][0])+',   // '+h for n,h in order),'\n'.join('  '+row(C[n][1])+',' for n,_ in order))
open(os.environ.get('OUT','TechData.h'),'w').write(out); print(len(names),'curves')

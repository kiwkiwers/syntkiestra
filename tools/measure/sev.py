import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# our techniques against OrchideaSOL: the tone itself, and what the technique changes
import sys; from solfit import *
import evl; from evl import render,analyse
PLS=pickle.load(open(REC+'/solpl.pkl','rb')); PX=collections.defaultdict(list)
for r in PLS:
    if abs(r['cents'])<45: PX[r['ins'],r['tech'],r['note'],r['dyn']].append(r)
INM={'Violin':'violin','Viola':'viola','Violoncello':'cello','Contrabass':'double-bass','Flute':'flute','Oboe':'oboe','Clarinet_Bb':'clarinet','Bassoon':'bassoon','Horn':'french-horn','Trumpet_C':'trumpet','Trombone':'trombone','Bass_Tuba':'tuba'}
def ours(R,ins,notes,d,extra,mode='solo',win=(.7,1.6),L=1.7):
    x,sr,P=render(R,ins,mode,d,notes,L=L,extra=extra,tag='s'); O={}
    for i,m in enumerate(notes):
        y=x[int((.1+P*i)*sr):int((.1+P*(i+1))*sr)]; f=440*2**((m-69)/12); r=analyse(y,sr,f,mode=='sect')
        if r is None: continue
        (A,N,t),_=r; on=np.argmax((A**2).sum(1)>.05*(A**2).sum(1).max()); t0=t[on]; st=(t>win[0])&(t<win[1]) if win[0]>.2 else (t>t0+win[0])&(t<t0+win[1]); M=10*np.log10((A[st]**2).mean(0)+1e-14); O[m]=(lev(M),10*np.log10((A[st]**2).sum(1).mean()+1e-14))
    return O
T=[('Violin','Violin+sordina','ordinario','tm_so=1','solo'),('Violin','Violin+sordina_piombo','ordinario','tm_so=2','solo'),('Violin','Violin','sul_ponticello','tp_so=.7','solo'),('Violin','Violin','tremolo','t_so=3','solo'),('Violin','Violin','artificial_harmonic','t_so=4','solo'),('Violin','Violin','col_legno_battuto','t_so=2','solo'),('Violin','Violin','pizzicato_l_vib','t_so=5','solo'),
('Viola','Viola+sordina','ordinario','tm_so=1','solo'),('Viola','Viola','sul_ponticello','tp_so=.7','solo'),('Viola','Viola','artificial_harmonic','t_so=4','solo'),('Viola','Viola','pizzicato_l_vib','t_so=5','solo'),
('Violoncello','Violoncello+sordina','ordinario','tm_so=1','solo'),('Violoncello','Violoncello+sordina_piombo','ordinario','tm_so=2','solo'),('Violoncello','Violoncello','sul_ponticello','tp_so=.7','solo'),('Violoncello','Violoncello','artificial_harmonic','t_so=4','solo'),('Violoncello','Violoncello','col_legno_battuto','t_so=2','solo'),('Violoncello','Violoncello','pizzicato_l_vib','t_so=5','solo'),
('Contrabass','Contrabass+sordina','ordinario','tm_so=1','solo'),('Contrabass','Contrabass','sul_ponticello','tp_so=.7','solo'),('Contrabass','Contrabass','artificial_harmonic','t_so=4','solo'),('Contrabass','Contrabass','pizzicato_l_vib','t_so=5','solo'),
('Flute','Flute','flatterzunge','t_so=3','solo'),('Oboe','Oboe','flatterzunge','t_so=3','solo'),('Clarinet_Bb','Clarinet_Bb','flatterzunge','t_so=3','solo'),('Bassoon','Bassoon','flatterzunge','t_so=3','solo'),
('Horn','Horn','brassy','t_br=4','sect'),('Trumpet_C','Trumpet_C','brassy','t_tp=4','sect'),('Trombone','Trombone','brassy','t_lb=4','sect'),
('Horn','Horn+sordina','ordinario','tm_br=1','sect'),('Horn','Horn','stopped','tm_br=3','sect'),('Trumpet_C','Trumpet_C+sordina_straight','ordinario','tm_tp=1','sect'),('Trumpet_C','Trumpet_C+sordina_cup','ordinario','tm_tp=2','sect'),('Trumpet_C','Trumpet_C+sordina_harmon','ordinario','tm_tp=3','sect'),('Trombone','Trombone+sordina_straight','ordinario','tm_lb=1','sect'),('Trombone','Trombone+sordina_cup','ordinario','tm_lb=2','sect'),('Trombone','Trombone+sordina_harmon','ordinario','tm_lb=3','sect')]
if __name__=='__main__':
    eng=sys.argv[1].split(','); only=sys.argv[2] if len(sys.argv)>2 else ''
    for base,ins,tech,ex,mode in T:
        if only and only not in ins+tech: continue
        src=PX if tech in('pizzicato_l_vib','col_legno_battuto') else IX; dy='ff' if tech=='brassy' else 'mf'; D=.93 if dy=='ff' else .6
        notes=sorted({k[2] for k in src if k[0]==ins and k[1]==tech and k[3]==dy and IX.get((base,'ordinario',k[2],dy))}); lo,hi=evl.RG[INM[base]]; notes=[n for n in notes if lo<=n<=hi]; notes=notes[::max(1,len(notes)//11)][:12]
        if len(notes)<3: print(ins,tech,'no notes'); continue
        win=(.012,.05) if src is PX else (.7,1.6); L=''
        for e in eng:
            a=ours(e,INM[base],notes,D,'',mode); b=ours(e,INM[base],notes,D,','+ex,mode,win); ab=[];ch=[];lv=[]
            for m in notes:
                if m not in a or m not in b: continue
                q=src[ins,tech,m,dy]; c=IX[base,'ordinario',m,dy]; K=min([len(z['M']) for z in q+c]+[len(a[m][0]),len(b[m][0]),30]); S=lev(10*np.log10(np.mean([10**(z['M'][:K]/10) for z in q],0))); s=lev(10*np.log10(np.mean([10**(z['M'][:K]/10) for z in c],0)))
                w=(S>-50)&(440*2**((m-69)/12)*np.arange(1,K+1)<11000); B=lev(b[m][0][:K]); A=lev(a[m][0][:K]); ab+=list(np.abs(B-S)[w]); w2=w&(s>-55); ch+=list(np.abs((B-A)-(S-s))[w2]); lv.append(b[m][1]-a[m][1])
            L+=' | tone off by %4.1f, change off by %4.1f, level %+5.1f'%(np.median(ab),np.median(ch),np.median(lv))
        print('%-26s %-20s%s'%(ins,tech,L),flush=True)

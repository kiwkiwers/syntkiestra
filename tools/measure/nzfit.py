import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# colours of the noise: what Air.h needs so that ours measures like the recordings
import sys; from nz import *; from scipy.optimize import least_squares
RES=pickle.load(open(REC+'/nz.pkl','rb')); f=np.array(FB,float); W=.46*f
def mag(p):   # power spectral density of the filter, as Air.h's Tone
    hp,lp,b1,d1,q1,b2,d2,q2=p
    def sec(fc,q,kind,db=0):
        x=F_/fc; x2=x*x; re=1-x2
        if kind==0: im=x/q; return x2*x2/(re*re+im*im)
        if kind==1: im=x/q; return 1/(re*re+im*im)
        A=10**(db/40); n=x*A/q; d=x/(A*q); return (re*re+n*n)/(re*re+d*d)
    lo=sec(lp,.6,1); return sec(hp,.7,0)*lo*lo*sec(b1,q1,2,d1)*sec(b2,q2,2,d2)
F_=np.exp(np.linspace(np.log(50),np.log(16000),160))
def bands(p,total):
    h=mag(p); h=h/np.trapezoid(h,F_)*10**(total/10); return np.array([10*np.log10(np.interp(c,F_,h)*c*.46+1e-12) for c in FB])
OLD={'Violin':(-33.5,(799,5757,441,-4.3,.90,1546,-13.8,1.08),.45),'Viola':(-34.2,(463,6052,1120,-3.3,1.08,1119,-3.3,1.08),.45),'Violoncello':(-34.5,(80,6915,5308,-4.5,1,2935,3.1,1.67),.45),'Contrabass':(-33.3,(90,4318,519,-6.5,1.99,3831,-14,.93),.4),'Flute':(-36,(345,8622,1831,12.6,1.27,5906,-2,1.14),.62)}
# how much of the way from what we had to these recordings: the body of the noise all of it, the hiss a part of it
def target(i,dy,old=None):
    r=RES[i,dy][1:].copy()
    r=np.where(np.isnan(r),np.nan,r); return r
out={}
for i,hiss in (('Violin',.45),('Viola',.5),('Violoncello',.6),('Contrabass',.6),('Flute',.6),('Oboe',.7),('Clarinet_Bb',.7),('Bassoon',.7),('Horn',.7),('Trumpet_C',.6),('Trombone',.7),('Bass_Tuba',.6)):
    T=np.nanmean([target(i,d) for d in('pp','mf','mf','ff')],0)
    if i in OLD:
        o=bands(OLD[i][1],OLD[i][0]); x=np.interp(np.log2(f),[np.log2(1000),np.log2(3000)],[1,hiss]); T=x*T+(1-x)*o
    ok=~np.isnan(T); best=None
    for hp0 in(100,300):
        for b1,b2 in((400,2500),(250,1200),(800,4000)):
            g=lambda p:np.r_[(bands((np.exp(p[0]),np.exp(p[1]),np.exp(p[2]),p[3],np.exp(p[4]),np.exp(p[5]),p[6],np.exp(p[7])),p[8])-T)[ok],.03*p[3],.03*p[6],.3*p[4],.3*p[7]]
            z=least_squares(g,[np.log(hp0),np.log(6000),np.log(b1),0,0,np.log(b2),0,0,-32],bounds=([np.log(60),np.log(2000),np.log(120),-14,-.9,np.log(500),-14,-.9,-60],[np.log(1200),np.log(11000),np.log(2500),14,.9,np.log(7000),14,.9,-15]))
            if best is None or z.cost<best.cost: best=z
    p=best.x; P=(np.exp(p[0]),np.exp(p[1]),np.exp(p[2]),p[3],np.exp(p[4]),np.exp(p[5]),p[6],np.exp(p[7])); lv={d:RES[i,d][0] for d in('pp','mf','ff')}; m=np.mean(list(lv.values()))
    out[i]=(P,p[8],lv); print('%-12s total %.1f  pp %.0f mf %.0f ff %.0f | %s | want %s got %s'%(i,p[8],*lv.values(),', '.join('%.0f'%v if v>40 else '%.2f'%v for v in P),' '.join('%4.0f'%v for v in T),' '.join('%4.0f'%v for v in bands(P,p[8]))))
pickle.dump(out,open(REC+'/nzc.pkl','wb'))
T=np.nanmean([[RES[i,d][1:] for d in('pp','mf','mf','ff')] for i in('Flute','Oboe','Clarinet_Bb','Bassoon')],(0,1)); ok=~np.isnan(T); best=None
for b1,b2 in((400,2500),(250,1800),(800,4000)):
    g=lambda p:np.r_[(bands((np.exp(p[0]),np.exp(p[1]),np.exp(p[2]),p[3],np.exp(p[4]),np.exp(p[5]),p[6],np.exp(p[7])),p[8])-T)[ok],.03*p[3],.03*p[6],.3*p[4],.3*p[7]]
    z=least_squares(g,[np.log(200),np.log(6000),np.log(b1),0,0,np.log(b2),0,0,-38],bounds=([np.log(60),np.log(2000),np.log(120),-14,-.9,np.log(500),-14,-.9,-60],[np.log(1200),np.log(11000),np.log(2500),14,.9,np.log(7000),14,.9,-15]))
    if best is None or z.cost<best.cost: best=z
p=best.x; print('WOODS',p[8],', '.join('%.0f'%v if v>40 else '%.2f'%v for v in (np.exp(p[0]),np.exp(p[1]),np.exp(p[2]),p[3],np.exp(p[4]),np.exp(p[5]),p[6],np.exp(p[7]))),T.round())

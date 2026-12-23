import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from an import *; import glob,subprocess
_rd=rd
def rd(p):
    if open(p,'rb').read(4)==b'RIFF': return _rd(p)
    r=subprocess.run(['ffmpeg','-v','error','-i',p,'-ac','1','-ar','44100','-f','f32le','-'],capture_output=True); x=np.frombuffer(r.stdout,np.float32).astype(float); assert len(x)>1000,'cannot read'; return x,44100

V=REC+'/vsco/'; S=REC+'/sso/Sonatina Symphonic Orchestra/Samples/'
SETS={'v_violin':(V+'Strings/Solo Violin/Arco Vib',0),'v_viola':(V+'Strings/Viola Section/susvib',1),'v_violins':(V+'Strings/Violin Section/susVib',1),'v_celli':(V+'Strings/Cello Section/susvib',1),'v_bass':(V+'Strings/Solo Contrabass/SusNV',0),
'v_flute':(V+'Woodwinds/Flute/susNV',0),'v_oboe':(V+'Woodwinds/Oboe/Sus',0),'v_clarinet':(V+'Woodwinds/Clarinet/susLong',0),'v_bassoon':(V+'Woodwinds/Bassoon/sus',0),'v_horn':(V+'Brass/F Horn/sus',0),'v_trumpet':(V+'Brass/Trumpet/sus',0),'v_trombone':(V+'Brass/Tenor Trombone/sus',0),'v_tuba':(V+'Brass/Tuba/sus',0),
's_violins1':(S+'1st Violins/*sus*',1),'s_violins2':(S+'2nd Violins/*sus*',1),'s_violas':(S+'Violas/*sus*',1),'s_celli':(S+'Celli/*sus*',1),'s_basses':(S+'Basses/*sus*',1),'s_flutes':(S+'Flutes/*sus*',1),'s_oboes':(S+'Oboes/*sus*',1),'s_clarinets':(S+'Clarinets/*sus*',1),'s_bassoons':(S+'Bassoons/*sus*',1),
's_hornsmp':(S+'Horns/*sus-mp*',1),'s_hornsff':(S+'Horns/*sus-ff*',1),'s_trumpets':(S+'Trumpets/*sus*',1),'s_trombones':(S+'Trombones/*sus*',1),'s_tuba':(S+'Tuba/*sus*',0)}
def pitch(x,sr):
    s=x[int(.4*sr):int(.4*sr)+16384]; s=s*np.hanning(len(s)); a=np.fft.irfft(np.abs(np.fft.rfft(s,65536))**2); lo,hi=int(sr/2200),int(sr/26); q=a[lo:hi]*(1-np.arange(lo,hi)/16384*.3)
    pk=np.where((q[1:-1]>q[:-2])&(q[1:-1]>=q[2:]))[0]+1; good=pk[q[pk]>.86*q[pk].max()]; return sr/(lo+good[0])
def one2(a):
    p,sec=a; b=p
    try:
        x,sr=rd(p)
        if len(x)<1.2*sr: return None
        x=x[:int(4*sr)]; x=x-x.mean(); b=os.path.basename(p)[:-4]
        f=pitch(x,sr); m=re.search(r'([a-gA-G])(#?)(\d)',b.replace('2nd','').replace('1st','')); 
        note=69+12*np.log2(f/440); hop=int(sr*.004)
        if m:
            lab=dict(c=0,d=2,e=4,f=5,g=7,a=9,b=11)[m.group(1).lower()]+(1 if m.group(2) else 0); d=(lab-note+6)%12-6
            if abs(d)<1: note=note+d
        f=440*2**((round(note)-69)/12); f0,c=track(x,sr,f,hop); 
        if sec: f0=np.full(len(f0),np.median(f0[(c>.3)]) if (c>.3).sum()>5 else f)
        else:
            e=np.sqrt(np.convolve(x*x,np.ones(200)/200,'same'))[::hop][:len(f0)]; g=(c>.5)&(e>.1*e.max()); i=np.where(g)[0]; f0=np.interp(np.arange(len(f0)),i,f0[i])
        r=harm(x,sr,f0,hop,P=4 if sec else None)
        A,N,tt=r; md=np.median(f0)
        return dict(name=b,note=int(round(note)),A=20*np.log10(A+1e-7),N=20*np.log10(N+1e-7),t=tt,f0=f0,cents=1200*np.log2(md/f),x=None)
    except Exception as ex: return (b,repr(ex))
if __name__=='__main__':
    O={}
    for n,(p,sec) in SETS.items():
        F=sorted(glob.glob(p if '*' in p else glob.escape(p)+'/*.wav'))
        with Pool(2) as P: R=P.map(one2,[(f,sec) for f in F],chunksize=4)
        bad=[r for r in R if not isinstance(r,dict)]; O[n]=[r for r in R if isinstance(r,dict)]
        print(n,len(O[n]),sorted(r['note'] for r in O[n])[::3],'bad',len(bad),bad[:1],'cents',int(np.median([abs(r['cents']) for r in O[n]])))
    pickle.dump(O,open(REC+'/other.pkl','wb'))

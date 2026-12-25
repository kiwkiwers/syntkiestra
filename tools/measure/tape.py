# the tapes and glasses: pitch and how it wanders (wow, flutter), noise, and loudness over time
import os,sys,glob,numpy as np
REC=os.environ.get('REC','/tmp/rec'); np.set_printoptions(linewidth=200,suppress=True)
def f0of(y,sr):
    N=16384; k=int(1.5*sr); z=y[k:k+N]*np.hanning(N); R=np.fft.irfft(np.abs(np.fft.rfft(z,2*N))**2); R/=R[0]; a,b=int(sr/1500),int(sr/55); c=[i for i in range(a+1,b) if R[i]>R[i-1] and R[i]>=R[i+1]]; m=max(R[i] for i in c); i=next(i for i in c if R[i]>.9*m); return sr/i,m
def track(y,sr,f0,h):   # pitch of one harmonic, 100 times a second
    t=np.arange(len(y))/sr; z=y*np.exp(-2j*np.pi*f0*h*t); W=int(sr*.05); w=np.hanning(W); w/=w.sum(); z=np.convolve(z,w,'same')[::sr//100]; p=np.unwrap(np.angle(z)); return 1200/np.log(2)*np.diff(p)*100/(2*np.pi*f0*h),20*np.log10(np.abs(z)+1e-9)
def spec(c):
    X=np.abs(np.fft.rfft((c-c.mean())*np.hanning(len(c))))/len(c)*4; f=np.fft.rfftfreq(len(c),.01); return f,X
if __name__=='__main__':
    for k in sys.argv[1:]:
        S=[]; print('==',k)
        for f in sorted(glob.glob(f'{REC}/par/raw/{k}/*.f32')):
            y=np.fromfile(f,np.float32).astype(float); sr=48000; f0,m=f0of(y,sr); h=1 if f0>200 else 3
            c,a=track(y,sr,f0,h); c=c[60:-60]; a=a[60:-60]; c=c-np.median(c); g=np.abs(c)<80; c=np.where(g,c,0); fr,X=spec(c[:500] if len(c)>=500 else c); fa,Xa=spec(a[:500] if len(a)>=500 else a)
            band=lambda F,Y,lo,hi:np.sqrt((Y[(F>=lo)&(F<hi)]**2).sum()/2)
            S.append([69+12*np.log2(f0/440),m,band(fr,X,.2,2),band(fr,X,2,4.5),band(fr,X,4.5,8),band(fr,X,8,20),band(fa,Xa,.2,2),band(fa,Xa,2,8),band(fa,Xa,8,20)])
        S=np.array(S); 
        for r in S[::max(1,len(S)//8)]: print('note %.1f clear %.2f | cents rms slow %.1f 2-4.5Hz %.1f vib %.1f fast %.1f | dB slow %.1f mid %.1f fast %.1f'%tuple(r))
        print('median',np.round(np.median(S,0),2))

# upright pianos and wine glasses of the Versilian Community Sample Library (CC0, github.com/sgossner/VCSL):
# strength of every partial just after the hammer, stretch, two-stage fading, and the noise of the stroke
import os,sys,glob,re,pickle,subprocess,numpy as np
REC=os.environ.get('REC','/tmp/rec'); VC=os.environ.get('VCSL',REC+'/par/VCSL')
from harpm import meas
NAMES={'C':0,'C#':1,'D':2,'D#':3,'E':4,'F':5,'F#':6,'G':7,'G#':8,'A':9,'A#':10,'B':11}
def rd(f):
    r=subprocess.run(['ffmpeg','-v','error','-i',f,'-ac','1','-ar','48000','-f','f32le','-'],capture_output=True).stdout; return np.frombuffer(r,np.float32).astype(float),48000
def job(a):
    who,f,note,vl=a; y,sr=rd(f); r=meas(y,sr,440*2**((note-69)/12),K=64); on=np.argmax(np.abs(y)>.08*np.abs(y).max()); z=y[max(0,on-240):on+int(.35*sr)]
    r.update(note=note,vl=vl,who=who,db=20*np.log10(np.sqrt((z**2).mean())+1e-9)); return r
if __name__=='__main__':
    from multiprocessing import Pool
    J=[]
    for f in sorted(glob.glob(VC+'/Chordophones/Zithers/Upright Piano, Yamaha/Sustains/*_rr1.wav')):
        m=re.search(r'Sus_([A-G]#?)(-?\d)_vl(\d)',f); J.append(('yamaha',f,NAMES[m[1]]+12*(int(m[2])+2),int(m[3])))
    for f in sorted(glob.glob(VC+'/Chordophones/Zithers/Upright Piano, Knight/Sustains/*.wav')):
        m=re.search(r'vl(\d)_rr1_([A-G]#?)(-?\d)',f); J.append(('knight',f,NAMES[m[2]]+12*(int(m[3])+2),int(m[1])))
    with Pool(2) as p: R=p.map(job,J)
    pickle.dump(R,open(REC+'/piano.pkl','wb')); np.set_printoptions(linewidth=220,suppress=True)
    for r in sorted(R,key=lambda r:(r['who'],r['vl'],r['note'])):
        if r['who']=='yamaha' or r['note']%5==0: print(r['who'],r['vl'],r['note'],'%.0f dB'%r['db'],'B %.1e'%r['B'],'cents %+d'%round(1200*np.log2(r['f']/440)-100*(r['note']-69)),'start',np.round(r['start'][:12]-r['start'].max()).astype(int),'fast',np.round(r['fast'][:6],1),'slow',np.round(r['slow'][:6],1))

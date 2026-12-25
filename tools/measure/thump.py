# the knock of the hammer and the key: what sounds below the note on the high keys of the two uprights
import os,re,glob,numpy as np; from pianom import rd,NAMES,VC
np.set_printoptions(linewidth=200,suppress=True); O=[]
for f in sorted(glob.glob(VC+'/Chordophones/Zithers/Upright Piano, Yamaha/Sustains/*_rr1.wav'))+sorted(glob.glob(VC+'/Chordophones/Zithers/Upright Piano, Knight/Sustains/*.wav')):
    m=re.search(r'Sus_([A-G]#?)(-?\d)_vl(\d)',f) or re.search(r'vl(?P<v>\d)_rr1_(?P<n>[A-G]#?)(?P<o>-?\d)',f); g=m.groupdict()
    n,o,v=(g['n'],g['o'],g['v']) if g else m.groups(); note=NAMES[n]+12*(int(o)+2)
    if note<72 or note>99: continue
    y,sr=rd(f); f0=440*2**((note-69)/12); on=np.argmax(np.abs(y)>.08*np.abs(y).max()); on=max(0,on-int(.004*sr)); bands=[(40,90),(90,180),(180,350),(350,.8*f0)]
    def e(a,b,t0,t1):
        z=y[on+int(t0*sr):on+int(t1*sr)]; X=np.abs(np.fft.rfft(z*np.hanning(len(z)),65536))**2; F=np.fft.rfftfreq(65536,1/sr); return 10*np.log10(X[(F>=a)&(F<b)].sum()/len(z)+1e-20)
    tone=e(.9*f0,16000,0,.12); r=[e(a,b,0,.12)-tone for a,b in bands]+[e(40,.8*f0,.12,.24)-e(40,.8*f0,0,.12),e(40,.8*f0,.24,.36)-e(40,.8*f0,0,.12)]; O.append((note,v,r)); print(note,'vl',v,'below the tone:',np.round(r[:4],1),'fades',np.round(r[4:],1))

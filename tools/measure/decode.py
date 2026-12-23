import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import os,glob,subprocess
from multiprocessing import Pool
def one(a):
    s,d=a
    if not os.path.exists(d): subprocess.run(['ffmpeg','-v','error','-y','-i',s,'-ac','1','-ar','44100','-c:a','pcm_s16le',d])
os.makedirs(REC+'/wav',exist_ok=True); J=[]
for p in glob.glob(REC+'/philharmonia/data/*/*/*.mp3'):
    b=os.path.basename(p)[:-4]; q=b.split('_')
    if len(q)<5: continue
    if q[2] in ('025',) : continue
    t=q[4]
    if t in ('normal','arco-normal','legato','arco-legato','tongued-slur','glissando','arco-glissando','non-vibrato','arco-detache','nonlegato','molto-vibrato','staccato','arco-staccato','tenuto','arco-tenuto'): J.append((p,REC+'/wav/'+b+'.wav'))
print(len(J))
with Pool(2) as P: P.map(one,J,chunksize=20)

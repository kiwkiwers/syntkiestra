import sys,json,re; sys.path[:0]=['.','/tmp/rec']; import numpy as np
from browsetags import A,P,NM,ids,tags,br,R; from icons import I,MAP
MAP['waves']='Ondes Martenot,Theremin'; MAP['keys']+=',String machine'; MAP['tape']='Tape violins,Tape celli,Tape flutes,Tape choir'
for k in('fiddle','cello','flute','voice'): MAP[k]=','.join(x for x in MAP[k].split(',') if not x.startswith('Tape'))
ICN=list(I); ico={n:ICN.index(k) for k,v in MAP.items() for n in v.split(',')}
s=open('../../ui/index.html').read()
KIND={}
for m in re.finditer(r"\['((?:[^'\\]|\\')*)','[^']*','([^']*)','(\w+)','(\w*)','",s): KIND[m.group(1).replace("\\'","'").replace('ó','o')]=(m.group(3),m.group(2))
PLAY=['bowed','plucked','blown','sung','keys','electric']; GRP=['Fiddles and bowed','Plucked strings','Flutes','Reeds','Horns and brass','Pipes and free reeds','Voices','Keys and electric']
CH=['dark','bright','breathy','rough','nasal','soft','loud']
KEYS={'Harmonium','Portative organ','Upright piano','Felt piano','String machine','Tape violins','Tape celli','Tape flutes','Tape choir','Ondes Martenot'}
EL={'Ondes Martenot','Theremin','String machine','Tape violins','Tape celli','Tape flutes','Tape choir'}
SOFT='Xiao,Guqin,Viola da gamba,Kemenche,Esraj,Bansuri,Duduk,Ney,Low whistle,Danso,Recorder,Lute,Harp,Kantele,Yatga,Gayageum,Oud,Ruan,Felt piano,Glass harmonica,Portative organ,Vielle,Willow flute,Goat horn,Morin khuur,Trebles,Tape flutes,Musical saw,Ever buree,Zhonghu,Bray harp,Theremin,Tanpura'.split(',')
LOUD='Suona,Zurna,Taepyeongso,Shawm,Bagpipe,Gajdy,Shehnai,Piri,Lur,Balkan voices,Solo trumpet,Solo trombone,Tenor banjo,Pansori voice,Button accordion,Guan,Long song,Village fiddle,Throat singers,Solo horn'.split(',')
grp={}
def g(n):
    i=ICN[ico[n]]
    return {'fiddle':0,'cello':0,'spike':0,'hurdy':0,'saw':0,'lute':1,'zither':0 if n=='Ajaeng' else 1,'harp':1,'flute':2,'pipe':2,'reed':3,'horn':4,'trumpet':4,'bagpipe':5,'squeeze':5,'sheng':5,'organ':5,'voice':6,'keys':7,'waves':7,'tape':7,'glass':7}[i]
play={}
for n,(kd,gp) in KIND.items():
    if n not in ico: continue
    p=[]
    if kd=='bow' or n=='Musical saw': p.append(0)
    if kd=='pluck': p.append(1)
    if kd in('flute','reed') and n not in('Harmonium','Concertina','Button accordion'): p.append(2)
    if kd=='voice': p.append(3)
    if n in KEYS or n in('Concertina','Button accordion'): p.append(4)
    if n in EL: p.append(5)
    play[n]=p
D={}
for d,a,b,_ in P: D[a,b]=D[b,a]=float(d)
big=60.
rows={}
for i in range(2,len(NM)):
    n=NM[i]
    if n not in ico: continue
    lo,hi=R[2*(i-1)],R[2*(i-1)+1]; mid=(lo+hi)/2
    h=[]
    if lo<=45: h.append(0)
    if mid>=55 and mid<=76 or not h and hi<88: h.append(1)
    if hi>=89: h.append(2)
    t=[CH.index(x) for x in tags[i] if x not in('soft','loud')] if i in tags else []
    if KIND[n][1]=='Choir' and n!='Balkan voices': t=[x for x in t if x!=4]
    if n in('Tin whistle','Danso','Erhu','Wooden flute','Zhonghu','Ruan'): t=[x for x in t if x!=0]
    if n in('Zhonghu','Ruan','Dizi','Sarod','Tin whistle','Psaltery','Kamancheh'): t=[x for x in t if x!=4]
    if n in('Solo trumpet',): t=[x for x in t if x!=2]+[1]
    if n in('Erhu','Gaohu','Kemenche','Rebec','Shawm','Crumhorn','Piri') and 4 not in t: t.append(4)
    if n in SOFT: t.append(5)
    if n in LOUD: t.append(6)
    sim=sorted((D[i,j],j) for j in ids if (i,j) in D)[:5]
    rows[i]=dict(n=n,ic=ico[n],g=g(n),p=play[n],h=h,t=sorted(set(t)),s=[j-1 for d,j in sim if d<9.5][:4],d=[round(d,1) for d,j in sim])
# neighbours next to each other inside every group
order={}
for q in range(8):
    L=[i for i in rows if rows[i]['g']==q]; 
    dist=lambda a,b: D.get((a,b),big if a in tags and b in tags else 15.)
    best=None
    for st in L:
        path=[st]; rest=set(L)-{st}
        while rest: k=min(rest,key=lambda x:dist(path[-1],x)); path.append(k); rest.discard(k)
        ok=True
        while ok:
            ok=False
            for a in range(len(path)-1):
                for b in range(a+1,len(path)):
                    new=path[:a]+path[a:b+1][::-1]+path[b+1:]; c=lambda p:sum(dist(x,y) for x,y in zip(p,p[1:]))
                    if c(new)<c(path)-1e-6: path=new; ok=True
        c=sum(dist(x,y) for x,y in zip(path,path[1:]))
        if best is None or c<best[0]: best=(c,path)
    order[q]=best[1]
if __name__=='__main__':
    for q in order: print(GRP[q].upper(),'|',', '.join(NM[i] for i in order[q])); print()
    for i in list(rows)[::9]: r=rows[i]; print(r['n'],[PLAY[x] for x in r['p']],[['low','middle','high'][x] for x in r['h']],[CH[x] for x in r['t']],'~',[NM[j+1] for j in r['s']],r['d'])
    miss=[NM[i] for i in range(2,len(NM)) if i not in rows and not NM[i].startswith('Own')]; print('without:',miss)
    pos={i:k for q in order for k,i in enumerate(order[q])}
    # one string per instrument: icon, group, place in it, played, height, character, similar ones
    b36=lambda x:'0123456789abcdefghijklmnopqrstuvwxyz'[x]
    enc=lambda r,i: b36(r['ic'])+str(r['g'])+b36(pos[i])+format(sum(1<<x for x in r['p']),'02x')+str(sum(1<<x for x in r['h']))+format(sum(1<<x for x in r['t']),'02x')+('.'+'.'.join(str(x) for x in r['s']) if r['s'] else '')
    tab=[enc(rows[i],i) if i in rows else '' for i in range(1,len(NM)-1)]
    ic='['+','.join("'%s'"%''.join({' ':'0','+':'1','#':'2'}[c] for l in I[k] for c in l) for k in ICN)+']'
    # 169 cells in base 3, five to a character
    def pack(k):   # three dots to a letter
        t=''.join({' ':'0','+':'1','#':'2'}[c] for l in I[k] for c in l)+'00'; return ''.join('abcdefghijklmnopqrstuvwxyzA'[int(t[a:a+3],3)] for a in range(0,len(t)-len(t)%3,3))
    P_=[pack(k) for k in ICN]
    open('data.js','w').write("/* what the instrument browser knows: one string per instrument (icon, group, place among its neighbours by sound, how it is played, height, character; then the ones that sound closest), measured by tools/measure/browse.py */\nconst IBT='"+','.join(tab)+"'.split(',');\nconst ICONN="+json.dumps(ICN,separators=(',',':'))+",ICONB="+json.dumps(P_,ensure_ascii=False,separators=(',',':'))+";\n"); print(len(open('data.js').read()))

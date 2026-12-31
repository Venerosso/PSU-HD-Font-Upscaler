import subprocess,random,numpy as np,re
from PIL import Image,ImageDraw,ImageFont
from multiprocessing import Pool
HOLD=re.compile('Lato|VL-|Takao|IBMPlex|Roboto',re.I)
def fonts():
    o=subprocess.run(['fc-list',':','file','index','family','style'],capture_output=True,text=True).stdout
    F={}
    for l in o.splitlines():
        if not re.search('sans|gothic|roboto|lato|inter|mplus|m\\+|motoya|ubuntu|liberation',l,re.I) or re.search('italic|oblique|symbol|emoji|serif|mono|math|thin|extralight|hairline|mincho|black|fontawesome|braille',l,re.I):continue
        p=l.split(':')[0];
        if not p.lower().endswith(('ttf','otf','ttc')):continue
        ja=bool(re.search('CJK|gothic|mplus|motoya|VL|ipa',p,re.I))
        if 'NotoSans' in p and not re.search(r'NotoSans(-|CJK|Display)',p):continue
        F[p]=ja
    return sorted(F.items())
LAT=''.join(map(chr,range(0x21,0x7f)))+''.join(map(chr,range(0xa1,0x100)))
KANA=''.join(map(chr,range(0x3041,0x3097)))+''.join(map(chr,range(0x30a1,0x30fb)))
def gen(a):
    seed,n,fl=a;r=random.Random(seed);X=[];Y=[]
    KAN=[chr(c) for c in range(0x4e00,0x9fa0)]
    while len(X)<n:
        p,ja=r.choice(fl)
        try:f=ImageFont.truetype(p,int(r.uniform(12,17.5)*8))
        except Exception:continue
        base=int(r.uniform(12,14)*8)
        for _ in range(24):
            k=r.random();ch=r.choice(LAT) if not ja or k<.45 else r.choice(KANA) if k<.65 else r.choice(KAN)
            im=Image.new('L',(200,200));d=ImageDraw.Draw(im);d.text((32,32+base),ch,font=f,fill=255,anchor='ls',stroke_width=r.choice([0,0,0,1]))
            bb=im.getbbox()
            if not bb:continue
            ox=r.choice([0,0,r.randint(0,8)]);oy=r.choice([0,r.randint(-4,4)])
            c=im.crop((bb[0]-ox,32+oy,bb[0]-ox+128,160+oy));t=np.asarray(c,np.float32)/255
            lo=t.reshape(16,8,16,8).mean((1,3))
            if r.random()<.3:lo=lo**r.uniform(.75,1.3)
            X.append(np.round(lo*3).astype(np.uint8));Y.append(np.round(t.reshape(64,2,64,2).mean((1,3))*255).astype(np.uint8))
    return np.array(X[:n]),np.array(Y[:n])
if __name__=='__main__':
    fl=fonts();tr=[f for f in fl if not HOLD.search(f[0])];te=[f for f in fl if HOLD.search(f[0])];print(len(tr),len(te),sum(j for _,j in tr))
    # give japanese-capable fonts equal weight
    jt=[f for f in tr if f[1]];tr=tr+jt*max(1,len(tr)//max(1,len(jt))-1)
    with Pool(2) as P:
        R=P.map(gen,[(i,4000,tr) for i in range(40)]);S=P.map(gen,[(900+i,1500,te) for i in range(2)])
    np.savez('d.npz',X=np.concatenate([a for a,_ in R]),Y=np.concatenate([b for _,b in R]),x=np.concatenate([a for a,_ in S]),y=np.concatenate([b for _,b in S]))

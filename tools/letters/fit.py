import numpy as np,glob,os,re,subprocess,cv2,sys,pickle
from PIL import Image,ImageDraw,ImageFont
T="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?&@#%()[]+-=/*.,:;'\""
a=np.asarray(Image.open('psufont_sheet.bmp').convert('L')).astype(float);G={}
for i,c in enumerate(T):
    y,x=i//8*68+2,i%8*68+2;G[c]=(np.round(a[y:y+64,x:x+64].reshape(16,4,16,4).mean((1,3))/85).clip(0,3)/3).astype(np.float32)
def box(g):   # subpixel ink box: the edge row's peak relative to the next
    y,x=np.where(g>0);t,b,l,r=y.min(),y.max(),x.min(),x.max();e=lambda v:min(1,v.max())
    return l+1-e(g[:,l]),t+1-e(g[t]),r+e(g[:,r]),b+e(g[b])
Q=8
def hi(font,c):
    m=Image.new('L',(700,700),0);ImageDraw.Draw(m).text((200,150),c,font=font,fill=255);bb=m.getbbox()
    return None if not bb else (np.asarray(m.crop(bb)).astype(np.float32)/255)
def place(h,b):
    H,W=h.shape;l,t,r,bb=b;sx=(r-l)*Q/W;sy=(bb-t)*Q/H
    # prefilter for minification
    h2=cv2.GaussianBlur(h,(0,0),max(.01,.35/sx),sigmaY=max(.01,.35/sy)) if sx<1 or sy<1 else h
    M=np.float32([[sx,0,l*Q+sx*.5-.5],[0,sy,t*Q+sy*.5-.5]]);return cv2.warpAffine(h2,M,(16*Q,16*Q),flags=cv2.INTER_LINEAR)
dn=lambda x:x.reshape(16,Q,16,Q).mean((1,3))
S="ABCDEFGHJKLMNOPQRSTUVWXYZabcdefghjkmnopqrstuvwxyz023456789&?@"
if __name__=='__main__':
    B={c:box(G[c]) for c in T};L=[]
    from fontTools.ttLib import TTFont
    os.makedirs('ttf',exist_ok=True)
    for p in glob.glob('npm/node_modules/@fontsource/*/files/*-latin-[3-7]00-normal.woff2'):
        o='ttf/'+os.path.basename(p)[:-6]+'.ttf'
        if not os.path.exists(o):f=TTFont(p);f.flavor=None;f.save(o)
        L.append(o)
    L+=[l.strip() for l in subprocess.run(['fc-list','--format','%{file}\n'],capture_output=True,text=True).stdout.split('\n') if re.search(r'\.(ttf|otf|ttc)$',l.strip()) and not re.search('Ital|Obli|Mono|Serif|Emoji',l)]
    R=[]
    for p in sorted(set(L)):
        try:
            f=ImageFont.truetype(p,256);e=[]
            for c in S:
                h=hi(f,c)
                if h is None or h.shape[1]<8:raise ValueError
                e.append(((dn(place(h,B[c]))-G[c])**2).sum()/(G[c]**2).sum())
            # natural proportions: spread of the horizontal/vertical scales
            R.append((np.mean(e),np.median(e),p))
        except Exception as x:pass
    R.sort()
    for r in R[:32]:print('%.4f %.4f %s'%r)
    print(len(R))

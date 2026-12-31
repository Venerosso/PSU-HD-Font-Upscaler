from fit import *
from fontTools.ttLib import TTFont
from fontTools.pens.boundsPen import BoundsPen
P='ttf/sawarabi-gothic-latin-400-normal.ttf';f=TTFont(P);cm=f.getBestCmap();gs=f.getGlyphSet()
R=64;SY=.0170;PX=int(SY*R*1000);FT=ImageFont.truetype(P,PX);u=PX/1000/R   # u = px per unit actually rendered
STEM=1.66
EXTRA="$<>\\^_`{|}~"
SQUASH="gyjJ,()[]/%";PIECE="pqQ;"
def bnds(c):b=BoundsPen(gs);gs[cm[ord(c)]].draw(b);return b.bounds
def glyph(c):
    x0,y0,x1,y1=bnds(c);B=box(G[c]) if c in G else None
    im=Image.new('L',(1700,1700),0);ImageDraw.Draw(im).text((300,1100),c,font=FT,fill=255,anchor='ls');m=np.asarray(im).astype(np.float32)/255   # baseline row 1100
    ys,xs=np.where(m>.5);l,r=xs.min(),xs.max()+1;t,b=ys.min(),ys.max()+1
    top=14-(1100-t)/R;bot=14+(b-1100)/R          # natural vertical place
    w=(r-l)/R
    # ---- horizontal
    narrow=w<2.3 and c not in '\'"'
    if B is None:sx=1;tw=w;cx=None
    elif narrow or c in '.:;,!':sx=1;tw=None;cx=(B[0]+B[2])/2
    else:tw=B[2]-B[0];cx=(B[0]+B[2])/2;sx=tw/w
    st=92*u;d=0.
    if c in 'Iil|':d=STEM-w if c=='I' or c=='l' else STEM-st;tw=w+d
    elif narrow or c in '.:;,!':d=0;tw=w
    else:
        s2=(tw-STEM)/max(w-st,.3);sx=s2;d=STEM-st*s2       # width and stem both exact
        if c in '@%#&*+-="\'()[]/<>^~_{}\\$':sx=tw/w if B else 1;d=0
    a=m[t:b,l:r]
    W=max(2,round((r-l)*sx));a=cv2.resize(a,(W,b-t),interpolation=cv2.INTER_AREA if sx<1 else cv2.INTER_LINEAR)
    # ---- vertical
    if B is not None:
        if c in SQUASH or c in "+-=*'\"":nt,nb=B[1],B[3]
        elif c in '@':nt,nb=B[1]+.3,B[3]
        else:nt,nb=top,bot
        if c in '-=+':
            q=(top+bot)/2;h=(bot-top);k=(B[1]+B[3])/2;nt,nb=k-h/2*(tw/w if c!='-' else 1),k+h/2*(tw/w if c!='-' else 1)
    else:nt,nb=top,bot
    if c in PIECE:
        cut=1100-t+(6 if c in 'pq' else 20 if c=='Q' else 0);cut=max(1,min(b-t-1,cut));lo=max(2,round((B[3]-(14+(t+cut-1100)/R))*R))
        a=np.vstack([a[:cut],cv2.resize(a[cut:],(W,lo),interpolation=cv2.INTER_AREA)]);nb=nt+a.shape[0]/R
    else:a=cv2.resize(a,(W,max(2,round((nb-nt)*R))),interpolation=cv2.INTER_AREA)
    if nb>16:nb=16
    a=(a>.5).astype(np.uint8)
    n=int(round(abs(d)*R));a=np.pad(a,((0,0),(n+2,n+2)))
    if n:a=(cv2.dilate if d>0 else cv2.erode)(a,np.ones((1,n+1),np.uint8))
    x=np.where(a.any(0))[0];a=a[:,x.min():x.max()+1]
    C=np.zeros((16*R,16*R),np.float32);X=int(round((cx if cx else 1+a.shape[1]/2/R)*R-a.shape[1]/2));X=max(0,X);Y=max(0,int(round(nt*R)))
    h=min(a.shape[0],16*R-Y);v=min(a.shape[1],16*R-X);C[Y:Y+h,X:X+v]=a[:h,:v];return C
if __name__=='__main__':
    D={};err=[]
    for c in T+EXTRA:
        C=glyph(c);D[c]=C.reshape(128,8,128,8).mean((1,3))
        if c in G:
            z=D[c].reshape(16,8,16,8).mean((1,3));err.append((((z-G[c])**2).sum()/(G[c]**2).sum(),c))
    pickle.dump(D,open('D.pkl','wb'));err.sort(reverse=True);print('mean',np.mean([e for e,_ in err]),[(c,round(float(e),2)) for e,c in err[:22]])
    s=T+EXTRA;cols=16;im=Image.new('L',(cols*100,((len(s)+15)//16)*200),0)
    for i,c in enumerate(s):
        x,y=i%16*100,i//16*200
        if c in G:im.paste(Image.fromarray((np.kron(G[c],np.ones((6,6)))*255).astype('uint8')),(x,y))
        im.paste(Image.fromarray((D[c]*255).astype('uint8')).resize((96,96),1),(x,y+97))
    im.save('bk.png')

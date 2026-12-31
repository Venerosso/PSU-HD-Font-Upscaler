import bake,numpy as np,pickle
D=pickle.load(open('D.pkl','rb'));K=8;n=128*K;yy,xx=(np.mgrid[:n,:n]+.5)/(8*K);cx,cy=4.33,4.67;m=np.zeros((n,n),bool)
for a in(0,60,120):
    c,s=np.cos(np.deg2rad(a)),np.sin(np.deg2rad(a));u=(xx-cx)*c+(yy-cy)*s;v=-(xx-cx)*s+(yy-cy)*c;m|=(abs(u)<=3.55)&(abs(v)<=.62)
D['*']=m.reshape(128,K,128,K).mean((1,3));pickle.dump(D,open('D.pkl','wb'))
o=['// Letter shapes: Sawarabi Gothic outlines (SIL Open Font License 1.1, see OFL.txt),','// refitted to the size and position of each letter in segafon.bin. 128x128 coverage, run-length coded.','static const unsigned short CLEAN_CH[] = {%s};'%','.join(str(ord(c)) for c in sorted(D))];at=[];b=[]
for c in sorted(D):
    at.append(len(b));q=(D[c]*255+.5).astype(int).ravel();i=0
    while i<len(q):
        j=i
        while j<len(q) and q[j]==q[i] and j-i<255:j+=1
        b+=[j-i,int(q[i])];i=j
o+=['static const unsigned CLEAN_AT[] = {%s};'%','.join(map(str,at)),'static const unsigned char CLEAN_RLE[] = {',*[','.join(map(str,b[i:i+40]))+',' for i in range(0,len(b),40)],'};']
open('../../src/clean.h','w').write('\n'.join(o)+'\n');print(len(b),len(at))

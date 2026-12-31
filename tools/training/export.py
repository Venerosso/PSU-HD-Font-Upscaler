import torch,numpy as np
d=torch.load('net.pt');L=[];S=[];B=[]
for i in range(7):
    w=d[f'c.{i}.weight'].permute(2,3,1,0).contiguous().numpy().ravel();b=d[f'c.{i}.bias'].numpy().ravel()
    for v in(w,b):
        v=v.astype(np.float64);m=abs(v).max()/32767;q=np.round(v/m).astype(int);L.append(len(q));S.append(m);B+=q.tolist()
with open('../../src/net.h','w') as f:
    f.write('// Generated: weights of the glyph upscaler.\n#pragma once\nstatic const int NET_LEN[14]={%s};\nstatic const float NET_SCALE[14]={%s};\nstatic const short NET_W[]={\n'%(','.join(map(str,L)),','.join('%.9ef'%s for s in S)))
    for i in range(0,len(B),24):f.write(','.join(map(str,B[i:i+24]))+',\n')
    f.write('};\n')

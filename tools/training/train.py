import torch,numpy as np,time,torch.nn as nn,torch.nn.functional as F,sys
torch.manual_seed(1);torch.set_num_threads(2)
d=np.load('d.npz');X,Y,x,y=[torch.from_numpy(d[k]) for k in 'XYxy']
C=40
class Net(nn.Module):
    def __init__(s):
        super().__init__();s.c=nn.ModuleList([nn.Conv2d(1 if i==0 else C,C if i<6 else 16,3,padding=1) for i in range(7)])
    def forward(s,a):
        h=F.relu(s.c[0](a))
        for i in(1,3): h=h+s.c[i+1](F.relu(s.c[i](F.relu(h))))
        h=h+F.relu(s.c[5](F.relu(h)))
        return F.pixel_shuffle(s.c[6](h),4)
net=Net()
T=float(sys.argv[1]);opt=torch.optim.Adam(net.parameters(),2e-3);t0=time.time();it=0
def prep(a,b):return a[:,None].float()/3,b[:,None].float()/255
def ev():
    with torch.no_grad():
        o=torch.cat([net(prep(x[i:i+250],y[i:i+250])[0]).sigmoid() for i in range(0,len(x),250)]);t=y[:,None].float()/255
        return ((o-t).abs().sum()/t.sum()).item()
while (e:=(time.time()-t0)/T)<1:
    for g in opt.param_groups:g['lr']=2e-3*min(1,it/200+.05)*(0.5*(1+np.cos(np.pi*e)))+1e-5
    i=torch.randint(len(X),(64,));a,b=prep(X[i],Y[i]);o=net(a)
    p=o.sigmoid();loss=F.binary_cross_entropy_with_logits(o,b)+(p-b).abs().mean()
    opt.zero_grad();loss.backward();opt.step();it+=1
    if it%1000==0:print(it,round(time.time()-t0),loss.item(),'heldout',ev(),flush=True)
print('final',it,ev(),sum(p.numel() for p in net.parameters()));torch.save(net.state_dict(),'net.pt')

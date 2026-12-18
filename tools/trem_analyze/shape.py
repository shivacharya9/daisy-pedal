import sys; import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from analyze import *
def cyc(x,f,bands):
    B=levels(x); R=lockin(B,f); C=np.array([r[0] for r in R]); LV=np.array([r[1] for r in R])
    ok=(LV>LV.max(0,keepdims=True)-25)&(LV>LV.max()-50)
    th=np.linspace(0,1,200,endpoint=False); out={}
    for b in bands:
        o=ok[:,b]; c=C[o,b]; u=c[:,0]/np.abs(c[:,0])
        a1=np.median(np.abs(c[:,0])); a2=np.median(c[:,1]*np.conj(u)**2); a3=np.median(c[:,2]*np.conj(u)**3)
        y=np.real(a1*np.exp(2j*np.pi*th)+a2*np.exp(4j*np.pi*th)+a3*np.exp(6j*np.pi*th))
        mid=(y.max()+y.min())/2; below=(y<mid).mean()
        # rise fraction: from min to max
        i0=np.argmin(y); i1=np.argmax(y); rise=((i1-i0)%200)/200
        out[CEN[b]]=(y.max()-y.min(), below, rise)
    return out
if __name__=='__main__':
    for f,r in [('monumental/m04.wav',3.28),('other/14_Keeley_Zoma-509155.wav',3.89),('other/JamPedals-HarmoniusMonk-Audio06.wav',3.58),('ours/tele-3.28-modern.wav',3.28),('ours/tele-3.28-warm.wav',3.28),('ours/tele-3.28-vintage.wav',3.28),('ours/guitar-3.89-warm.wav',3.89)]:
        o=cyc(rd(f),r,[3,13,16])
        print(f'{f.split("/")[-1][:28]:28s}', '  '.join(f'{int(k)}Hz p-p {v[0]:4.1f} dB, time in lower half {v[1]:.2f}, rise {v[2]:.2f}' for k,v in o.items()))

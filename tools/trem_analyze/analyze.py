# Intrinsic harmonic-tremolo analyzer: needs no time-aligned dry signal.
# Per 1/3-octave band: level in dB every 10 ms, slow part removed, then a
# lock-in fit at the LFO rate (and 2x, 3x) in 2 s windows.
import sys, wave, numpy as np
from scipy.signal import stft, butter, sosfiltfilt, resample_poly
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import iso
def rd(f, ch='mid'):
    w=wave.open(f); sw=w.getsampwidth(); n=w.getnchannels(); b=w.readframes(w.getnframes())
    if sw==3:
        a=np.frombuffer(b,np.uint8).reshape(-1,3); v=(a[:,0].astype(np.int32)|(a[:,1].astype(np.int32)<<8)|(a[:,2].astype(np.int32)<<16)); x=np.where(v>=1<<23,v-(1<<24),v)/2.**23
    else: x=np.frombuffer(b,'<i2')/32768.
    x=x.reshape(-1,n); sr=w.getframerate()
    x = x.mean(1) if ch=='mid' else x[:, {'L':0,'R':1}[ch] if n>1 else 0]
    if sr!=48000: x=resample_poly(x,160,147) if sr==44100 else x
    return x
CEN=np.array([80*2**(i/3) for i in range(20)])  # 80 Hz .. 6.3 kHz
HOP=480
def levels(x):
    f,t,Z=stft(x,48000,nperseg=2048,noverlap=2048-HOP); P=np.abs(Z)**2
    B=np.array([P[(f>=c/2**(1/6))&(f<c*2**(1/6))].sum(0)+1e-20 for c in CEN])
    return B
def hp(L, fc, fs=100.0):
    sos=butter(2, fc/(fs/2), 'high', output='sos'); return sosfiltfilt(sos, L, axis=-1)
def rate(B, lo=1.5, hi=12):
    L=10*np.log10(B); X=hp(L,0.8); act=L.max(1)>L.max()-45
    F=np.fft.rfftfreq(X.shape[1]*4, 0.01); S=np.abs(np.fft.rfft(X[act]*np.hanning(X.shape[1]), X.shape[1]*4, axis=1)).sum(0)
    m=(F>lo)&(F<hi); return F[m][np.argmax(S[m])]
def lockin(B, f, win=2.0):
    L=10*np.log10(B); X=hp(L, 0.4*f); n=int(win*100); t=np.arange(n)*0.01
    E=np.array([np.exp(-2j*np.pi*k*f*t) for k in (1,2,3)])
    res=[]
    for s in range(0, X.shape[1]-n, n//2):
        seg=X[:, s:s+n]; lv=L[:, s:s+n].mean(1)
        c=2*(seg*np.hanning(n)) @ E.T / (np.hanning(n).sum())   # bands x 3 complex
        res.append((c, lv))
    return res
def analyze(x, f=None, ref_band=3):
    B=levels(x); f=f or rate(B); R=lockin(B,f)
    C=np.array([r[0] for r in R]); LV=np.array([r[1] for r in R])
    ok=(LV>LV.max(0,keepdims=True)-25)&(LV>LV.max()-50)  # windows x bands
    out={'rate':f}
    A=np.abs(C); depth=[];h2=[];h3=[];ph=[]
    for b in range(len(CEN)):
        o=ok[:,b]&ok[:,ref_band]
        if o.sum()<2: depth.append(np.nan);h2.append(np.nan);h3.append(np.nan);ph.append(np.nan);continue
        depth.append(np.median(2*A[o,b,0])); h2.append(np.median(A[o,b,1]/A[o,b,0])); h3.append(np.median(A[o,b,2]/A[o,b,0]))
        d=C[o,b,0]*np.conj(C[o,ref_band,0]); ph.append(np.degrees(np.abs(np.angle(np.sum(d/np.abs(d))))))
    out.update(depth=np.array(depth),h2=np.array(h2),h3=np.array(h3),phase=np.array(ph))
    # loudness: ISO 70-phon weighted, power^0.3 sum, in phon (10 log2)
    w=np.array([10**(iso.w_db(c)/10) for c in CEN])
    N=((B*w[:,None])**0.3).sum(0); ph_=10*np.log2(N)
    Bt=B.sum(0); db=10*np.log10(Bt)
    for name,s in (('loud',ph_),('power',db)):
        X=hp(s,0.4*f); n=200; t=np.arange(n)*0.01; a1=[];a2=[]
        act=s>s.max()-30
        for st in range(0,len(X)-n,100):
            if act[st:st+n].mean()<0.8: continue
            seg=X[st:st+n]*np.hanning(n); nrm=np.hanning(n).sum()
            a1.append(2*abs(seg@np.exp(-2j*np.pi*f*t))/nrm*2); a2.append(2*abs(seg@np.exp(-4j*np.pi*f*t))/nrm*2)
        out[name]=(np.median(a1),np.median(a2))  # peak-to-peak at 1x and 2x LFO
    # crossover: where relative phase crosses 90 deg
    p=out['phase']; xo=np.nan
    for i in range(len(p)-1):
        if p[i]<90<=p[i+1]: xo=CEN[i]*(CEN[i+1]/CEN[i])**((90-p[i])/(p[i+1]-p[i])); break
    out['xover']=xo
    # shape of low and high band (fundamental-aligned average of 1x..3x)
    return out
def shape_stats(C1,C2,C3):
    # reconstruct one cycle with fundamental peak at phase 0
    th=np.linspace(0,2*np.pi,400,endpoint=False); a=np.angle(C1)
    y=np.real(C1*np.exp(1j*(th-a))+C2*np.exp(2j*(th-a)-1j*0)+0)
    return y
def report(name, o):
    idx=[0,3,6,9,12,15,18]
    print(f"{name:34s} rate {o['rate']:.2f} Hz  xover~{o['xover']:.0f} Hz  loud p-p {o['loud'][0]:.1f}/{o['loud'][1]:.1f} phon (1x/2x)  power p-p {o['power'][0]:.1f}/{o['power'][1]:.1f} dB")
    print('   band Hz ', ' '.join('%6d'%CEN[i] for i in idx))
    print('   depth dB', ' '.join('%6.1f'%o['depth'][i] for i in idx))
    print('   phase   ', ' '.join('%6.0f'%o['phase'][i] for i in idx))
    print('   2x/1x   ', ' '.join('%6.2f'%o['h2'][i] for i in idx))
    print('   3x/1x   ', ' '.join('%6.2f'%o['h3'][i] for i in idx))
if __name__=='__main__':
    for f in sys.argv[1:]:
        report(f.split('/')[-1][:34], analyze(rd(f)))

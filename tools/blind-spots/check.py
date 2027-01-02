# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
# Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
"""Blind spots: does the curve that Room correction keeps (24 points an octave) say how loud a bass note arrives? Recorded rooms with
several microphones: measured at one, the notes G1 to G3 heard there, 8 cm and 20 cm away (native/app/core/blind_spots.h).

    python3 tools/blind-spots/check.py RVB2014_type1_rir_*_near_angla.wav     (RIRS_NOISES, openslr.org/28)
"""
import sys
import numpy as np, soundfile as sf
rng=np.random.default_rng(1)
pts=20*2**(np.arange(0,24*10)/24)
def smooth(x,s):  # what Room correction keeps: 24 points an octave, each the power round it
    n=1<<18; P=abs(np.fft.rfft(x,n))**2; f=np.fft.rfftfreq(n,1/s); return np.array([10*np.log10(P[(f>p*2**(-1/48))&(f<p*2**(1/48))].mean()+1e-20) for p in pts if p<s/2.2])
def note(h,s,f0,dur=.6):
    t=np.arange(int(dur*s))/s; x=sum(np.sin(2*np.pi*f0*k*t)/k**1.5 for k in range(1,5) if k*f0<1500); x*=np.minimum(1,t/.01)*np.minimum(1,(dur-t)/.05)
    n=1<<18; y=np.fft.irfft(np.fft.rfft(x,n)*np.fft.rfft(h,n),n)[:len(x)+s//2]; return 10*np.log10((y**2).sum()), 
for f in sorted(sys.argv[1:]):
    x,s=sf.read(f,always_2d=True); print(f.split('rir_')[1],x.shape,s)
    for a,b,w in((0,0,'same spot'),(0,1,'next mic, 8 cm'),(0,4,'20 cm')):
        if b>=x.shape[1]: continue
        C=smooth(x[:,a],s); pf=pts[:len(C)]; err=[];hole=0;hit=0
        act=[];pre=[]
        for m in range(31,56):  # G1 to G3
            f0=440*2**((m-69)/12); act.append(note(x[:,b],s,f0)[0]); pre.append(10*np.log10(sum(10**(np.interp(np.log(k*f0),np.log(pf),C)/10)/k**3 for k in range(1,5))))
        act=np.array(act);pre=np.array(pre); e=(act-np.median(act))-(pre-np.median(pre)); q=np.array(pre)-np.median(pre)
        H=q<-5; print('  ',w,'within 3 dB: %d of %d, worst %.1f'%((abs(e)<3).sum(),len(e),abs(e).max()),'| said quiet %d, really 3 dB quiet %d'%(H.sum(),((act-np.median(act))[H]<-3).sum()),'| really 6 dB quiet and not said %d of %d'%((((act-np.median(act))<-6)&(q>-3)).sum(),((act-np.median(act))<-6).sum()))

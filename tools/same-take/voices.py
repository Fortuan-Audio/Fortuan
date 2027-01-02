# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
# Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
"""The sounds for check.cpp: 26 read voices (LibriSpeech dev-clean-2) in five recorded rooms (RIRS_NOISES), at 10, 20 and 40 cm.
Run in a folder that holds LibriSpeech/, the rooms and an empty folder w/."""
import numpy as np, soundfile as sf, glob, os
from scipy.signal import fftconvolve, butter, sosfiltfilt
rng=np.random.default_rng(3); SR=16000
spk={}
for d in sorted(glob.glob('LibriSpeech/dev-clean-2/*')):
    f=sorted(glob.glob(d+'/*/*.flac')); x=[]
    for g in f[:14]:
        a,_=sf.read(g)
        if len(a)>6*SR: x.append(a[:12*SR])
    if len(x)>=6: spk[os.path.basename(d)]=x[:6]
def ir(name):
    h,s=sf.read(name); h=h if h.ndim==1 else h[:,0]; h=h[:SR]; k=np.argmax(abs(h)); return h/abs(h[k]),k
def at(h,k,g):  # the direct sound g times louder: nearer
    o=h.copy(); a=max(0,k-8); o[a:k+24]*=g; return o
sos=butter(4,[500,5000],'band',fs=SR,output='sos')
base={'booth':('air_type1_air_binaural_booth_0_1.wav',.5),'small1':('RVB2014_type1_rir_smallroom1_near_angla.wav',.5),'small2':('RVB2014_type1_rir_smallroom2_near_angla.wav',.5),'medium1':('RVB2014_type1_rir_mediumroom1_near_angla.wav',.5),'office':('air_type1_air_binaural_office_0_1.wav',1.)}
for room,(f,r0) in base.items():
    h,k=ir(f)
    for r in(.1,.2,.4):
        hh=at(h,k,r0/r)*(.2/r)
        for s,x in spk.items():
            for i in range(0,6,2):
                a=np.concatenate([x[i],x[i+1]][:1 if len(x[i])>10*SR else 2]); a=a/np.std(a)*.03
                y=fftconvolve(a,hh)[:len(a)]*10**(rng.normal(0,1)/20)+rng.normal(0,1e-4,len(a)); sf.write(f'w/{room}_{r}_{s}_{i//2}.wav',y*.5,SR,subtype='FLOAT')

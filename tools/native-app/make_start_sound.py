# The sound Fortuan makes when it opens (native/app/res/sound/start.wav, frame/start_sound.cpp), the alpha's (Axolotl) theme,
# Ilja's pick 2 Jan 2027: the tick of "Arrival, almost silent", then "Arrival in Glass" (swell, G4 A4 D5, D major). Each next
# named version gets a theme of its own. All synthesised here, no samples.
# python3 tools/native-app/make_start_sound.py [out folder]: writes start.wav (the app's) and start-6.wav to start-10.wav.
import numpy as np, wave, struct, json, sys, os
R=44100; rng=np.random.default_rng(421); HERE=os.path.dirname(os.path.abspath(__file__))
ANS=[67,69,74]; HOME=[50,57,62,66]; BEAT=60/72
f=lambda m:440*2**((m-69)/12)
T=lambda s:np.arange(int(s*R))/R
def env(n,a,r):
    e=np.ones(n); A=max(1,min(n,int(a*R))); B=max(1,min(n,int(r*R)))
    e[:A]*=np.sin(np.linspace(0,np.pi/2,A))**2; e[-B:]*=np.cos(np.linspace(0,np.pi/2,B))**2; return e
def put(x,s,at,pan=0.0,g=1.0):
    i=int(at*R); n=min(len(s),len(x)-i)
    if n>0: x[i:i+n,0]+=s[:n]*g*np.cos((pan+1)*np.pi/4); x[i:i+n,1]+=s[:n]*g*np.sin((pan+1)*np.pi/4)
def band(sig,lo,hi):
    S=np.fft.rfft(sig); fr=np.fft.rfftfreq(len(sig),1/R); S*=1/(1+(lo/(fr+1e-9))**4)/(1+(fr/hi)**4); return np.fft.irfft(S,len(sig))
def voice(m,d,vowel='o'):  # three formants over a harmonic stack with vibrato
    t=T(d); F={'o':[(450,80),(800,100),(2830,170)],'a':[(700,110),(1220,120),(2600,180)],'u':[(325,60),(700,90),(2530,170)]}[vowel]
    ph=2*np.pi*np.cumsum(f(m)*(1+.006*np.sin(2*np.pi*5.1*t+rng.random()*6)*np.minimum(1,t/.4)))/R; y=0
    for k in range(1,int(5000/f(m))):
        a=sum(1/(1+((k*f(m)-fc)/(bw))**2)*(1,.6,.2)[i] for i,(fc,bw) in enumerate(F)); y=y+a/k**.3*np.sin(k*ph)
    return y*env(len(t),.09,.18)
def pluck(m,d=1.6):
    t=T(d); y=sum(np.sin(2*np.pi*f(m)*k*(1+.0004*k*k)*t)*np.exp(-t*(1.6+k*1.1))/k**1.1 for k in range(1,10)); return y*env(len(t),.002,.05)
def glass(m,d=1.4):
    t=T(d); y=sum(a*np.sin(2*np.pi*f(m)*r*t)*np.exp(-t*dc) for r,a,dc in[(1,1,2.6),(2.76,.35,5),(5.4,.15,9)]); return y*env(len(t),.003,.05)
def horn(m,d):
    t=T(d); e=env(len(t),d*.35,d*.45); y=0
    for det in(-.07,0,.08):
        ph=2*np.pi*f(m+det)*t; y=y+sum(np.sin(k*ph+rng.random()*6)/k*np.minimum(1,(e*7/k)**2) for k in range(1,24))
    return y*e
def tick(hz):
    t=T(.09); y=np.sin(2*np.pi*hz*t)*np.exp(-t*90)+.6*band(rng.standard_normal(len(t)),hz*.8,hz*2.5)*np.exp(-t*160); return y*env(len(t),.0005,.01)
def drop(hz):
    t=T(.22); return np.sin(2*np.pi*np.cumsum(hz*(1+1.6*np.minimum(1,t/.06)))/R)*np.exp(-t*24)*env(len(t),.002,.02)
def room(x,sec,wet):
    n=int(sec*R); out=x.copy()
    for ch in(0,1):
        ir=band(rng.standard_normal(n)*np.exp(-np.arange(n)/R*6.9/sec),180,5200); ir[:int(.012*R)]=0; ir/=np.sqrt(np.sum(ir**2))
        N=len(x)+n; w=np.fft.irfft(np.fft.rfft(x[:,ch],N)*np.fft.rfft(ir,N),N)[:len(x)]; out[:,ch]=x[:,ch]*(1-wet*.4)+w*wet
    return out
def app_sound(glass_sound,quiet_sound):  # the tick as loud as in "almost silent", the glass 0.3 s after it
    t=blank(4.2); put(t,tick(2600),.02,-.6,.5); t=room(t,1.2,.2); n=int(.1*R)
    t*=np.abs(quiet_sound[:n]).max()/np.abs(t[:n]).max()
    at=int(.3*R); t=t[:at+len(glass_sound)]; t[at:]+=glass_sound; t[-int(.05*R):]*=np.linspace(1,0,int(.05*R))[:,None]
    return t
def save(p,x):
    with wave.open(p,'wb') as w: w.setnchannels(2);w.setsampwidth(2);w.setframerate(R);w.writeframes((x*32767).astype('<i2').tobytes())
def finish(x,secs):
    x=x[:int(secs*R)]
    for ch in(0,1): x[:,ch]=band(x[:,ch],28,17000)
    x*=env(len(x),.004,.5)[:,None]; return x/np.abs(x).max()*10**(-3/20)
def blank(s=8): return np.zeros((int(s*R),2))

def swell(m,d,colour):  # grows, and stops exactly where the answer starts
    t=T(d); g=(t/d)**2.4; ph=2*np.pi*f(m)*t
    if colour=='glass': y=sum(a*np.sin(ph*r+rng.random()*6) for r,a in[(1,1),(2,.3),(2.76,.22),(5.4,.08)])
    elif colour=='harp': y=pluck(m,d)[::-1]*3+pluck(m+7,d)[::-1]*1.5; g=1
    elif colour=='deep': y=horn(m-12,d)/2; g=(t/d)**1.6
    elif colour=='water': y=band(rng.standard_normal(len(t)),150,1100)*.35+np.sin(ph/2)+np.sin(2*np.pi*(f(m)/2+3)*t)*.7
    else: y=np.sin(ph/2)+.2*np.sin(ph)
    return y*g*env(len(t),.02,.015)
def answer(x,at,inst,g,octv=0):
    for i,(m,b) in enumerate(zip(ANS,[0,.5,1])): put(x,inst(m+octv,2.2 if i==2 else .8),at+b*BEAT,(-.4,.4,0)[i],g)
def chord(x,at,inst,g,roll=.0):
    for i,m in enumerate(HOME): put(x,inst(m,1.9),at+i*roll,(-.6,.6,-.2,.2)[i],g)
def soft(m,d): t=T(d); return (np.sin(2*np.pi*f(m)*t)+.12*np.sin(4*np.pi*f(m)*t))*np.exp(-t*1.4)*env(len(t),.02,.2)
def brass(m,d): return horn(m,d)*.5

def glassy():
    x=blank(); s=1.4; a=s; put(x,swell(62,s,'glass'),0,0,.16)
    answer(x,a,glass,.5,12); answer(x,a,glass,.25); chord(x,a+BEAT,glass,.2,.015); chord(x,a+BEAT,soft,.07)
    return finish(room(x,1.6,.25),3.4)
def harp():
    x=blank(); s=1.3; put(x,swell(62,s,'harp'),0,0,.3); answer(x,s,pluck,.5); chord(x,s+BEAT,pluck,.34,.045); put(x,soft(38,1.8),s+BEAT,0,.12)
    return finish(room(x,1.5,.24),3.3)
def deep():
    x=blank(); s=1.5; put(x,swell(62,s,'deep'),0,0,.3); answer(x,s,brass,.13,-12); answer(x,s,soft,.1); chord(x,s+BEAT,brass,.11); put(x,horn(26,2),s+BEAT,0,.10)
    return finish(room(x,2.2,.3),3.5)
def quiet():  # tic, almost nothing, the answer very small, tac
    x=blank(); s=1.2; put(x,tick(2600),.02,-.6,.5); put(x,swell(62,s,'sine'),0,0,.10); answer(x,s,soft,.2,0); chord(x,s+BEAT,soft,.07); put(x,tick(1750),s+BEAT+1.05,.6,.5)
    return finish(room(x,1.2,.2),3.2)*.5
def water():
    x=blank(); s=1.7; put(x,swell(62,s,'water'),0,0,.15); put(x,drop(430),.35,-.5,.2); put(x,drop(640),.9,.5,.18)
    answer(x,s,soft,.3); answer(x,s,lambda m,d:glass(m,min(d,1.2)),.12,12); chord(x,s+BEAT,soft,.12,.02); put(x,drop(880),s+BEAT+.5,.3,.12)
    return finish(room(x,1.8,.3),3.5)

if __name__=='__main__':
    out=sys.argv[1] if len(sys.argv)>1 else HERE
    made={}
    for n,fn in enumerate([glassy,harp,deep,quiet,water],6):
        x=made[n]=fn(); save(f'{out}/start-{n}.wav',x)
        m=x.mean(1); e=[20*np.log10(np.sqrt((m[int(i*R/2):int((i+1)*R/2)]**2).mean())+1e-9) for i in range(int(len(m)/R*2))]
        S=np.abs(np.fft.rfft(m)); fr=np.fft.rfftfreq(len(m),1/R)
        print(n,fn.__name__,round(len(x)/R,2),'peak',round(20*np.log10(np.abs(x).max()),1),'rms',round(20*np.log10(np.sqrt((x**2).mean())),1),'centroid',int((S*fr).sum()/S.sum()),'per 0.5 s',[int(v) for v in e])
    save(f'{out}/start.wav',app_sound(made[6],made[9]))

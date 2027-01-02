# "First Light": an original minute, A minor, 124 bpm, 30 bars. Writes the song as JSON for make_demo.
import json, random, sys
random.seed(7)
BPM, BARS = 124, 30
def note(s,l,p,v): return {"s":round(s,4),"l":l,"p":p,"v":round(v,3)}
CH = [[57,60,64,71],[53,57,60,64],[48,55,60,64],[55,59,62,69]]  # Am(add9) Fmaj7 C G
ROOT = [33,29,36,31]
def chord(bar): return (bar//2)%4
def clip(i,name,bar,bars,notes): return {"id":f"c{i}","name":name,"start":bar*4,"len":bars*4,"off":0,"notes":notes}
def track(tid,name,color,vol,inst,fx,clips,pan=0): return {"id":tid,"name":name,"kind":"inst","color":color,"vol":vol,"pan":pan,"inst":inst,"fx":fx,"sends":{},"lanes":[],"clips":clips}

def pad(b0,n,v):
    out=[]
    for b in range(0,n,2):
        for p in CH[chord(b0+b)]: out.append(note(b*4,min(8,(n-b)*4),p,v))
    return out
def arp(b0,n,v,oct=12):
    out=[]; pat=[0,2,1,3,2,1,3,2]
    for b in range(n):
        c=CH[chord(b0+b)]
        for i in range(8):
            if i in (3,6) and (b0+b)%2==0: continue
            acc = 1.0 if i%4==0 else 0.75
            out.append(note(b*4+i*0.5,0.35,c[pat[i]]+oct,v*acc*random.uniform(.93,1.05)))
    return out
def kick(n): return [note(i,0.5,36,0.95) for i in range(n*4)]
def bass(b0,n):
    out=[]
    for b in range(n):
        r=ROOT[chord(b0+b)]
        for beat in range(4):
            for k,(off,v) in enumerate([(0.25,.8),(0.5,.92),(0.75,.72)]):
                p = r+12 if (beat==3 and k==2 and b%2==1) else r
                out.append(note(b*4+beat+off,0.2,p,v))
    return out
def clap(n): return [note(b*4+t,0.25,48,0.8) for b in range(n) for t in (1,3)]
def hats(n): 
    out=[]
    for i in range(n*16):
        s=i*0.25
        if i%4==2: out.append(note(s,0.2,60,0.85))
        elif i%2==1: out.append(note(s,0.1,60,random.uniform(.25,.4)))
    return out
def lead(b0,n,v):
    # one motif, two answers
    A=[(0,1.5,76),(1.5,0.5,74),(2,2,72),(4,1.5,72),(5.5,0.5,71),(6,2,69)]
    B=[(0,1.5,76),(1.5,0.5,79),(2,2,76),(4,1,74),(5,1,71),(6,2,74)]
    out=[]
    for k in range(0,n,2):
        chordi=chord(b0+k)
        m = A if chordi in (0,1) else B
        for s,l,p in m: out.append(note(k*4+s,l*0.95,p,v))
    return out

# 0-7 intro (pad, arp), 8-13 pulse (bass, hats, kick), 14-15 breath, 16-27 drop, 28-29 last chord
T=[]
T.append(track("t1","Kick","#ff6b5a",0.55,{"preset":"kick"},[],
  [clip(1,"Pulse",8,6,kick(6)), clip(2,"Drop",16,12,kick(12))]))
T.append(track("t2","Bass","#f2a33a",0.34,{"preset":"psyb"},[],
  [clip(3,"Roll",8,6,bass(8,6)), clip(4,"Roll",16,12,bass(16,12))]))
T.append(track("t3","Clap","#e8d44d",0.75,{"preset":"zclap"},[{"id":"r3","type":"reverb","on":True,"p":{"mix":18,"decay":1.2}}],
  [clip(5,"Two and four",16,12,clap(12))]))
T.append(track("t4","Hats","#7fd86a",0.7,{"preset":"zhat"},[],
  [clip(6,"Off beats",10,4,hats(4)), clip(7,"Off beats",16,12,hats(12))],0.12))
T.append(track("t5","Pad","#6aa8ff",0.85,{"preset":"pad","cutoff":5200},[
    {"id":"r5","type":"hall","on":True,"p":{"mix":30,"decay":3.5,"lowcut":220}}],
  [clip(8,"Chords",0,8,pad(0,8,0.55)), clip(9,"Chords",8,6,pad(8,6,0.45)), clip(10,"Breath",14,2,pad(14,2,0.6)), clip(11,"Chords",16,12,pad(16,12,0.5)), clip(12,"Last",28,2,pad(28,2,0.55))]))
T.append(track("t6","Pluck","#b98bff",0.85,{"preset":"pluck"},[
    {"id":"d6","type":"ech","on":True,"p":{"beat":0.75,"rep":38,"lev":-12,"lowc":350,"highc":4800}}],
  [clip(13,"Broken chords",0,8,arp(0,8,0.7)), clip(14,"Broken chords",8,8,arp(8,8,0.7)), clip(15,"Broken chords",16,12,arp(16,12,0.6))],-0.15))
T.append(track("t7","Piano","#ff8fc0",1.0,{"preset":"pno","use":"Studio Grand"},[
    {"id":"r7","type":"reverb","on":True,"p":{"mix":22,"decay":2.4}}],
  [clip(16,"Theme",0,8,[n for n in lead(0,8,0.72) if n["s"]>=8]), clip(17,"Theme",16,12,lead(16,12,0.82)),
   clip(18,"Last",28,2,[note(0,7.5,p,0.55) for p in (57,64,69,71,76)])]))
json.dump({"bpm":BPM,"master":0,"tracks":T}, open(sys.argv[1] if len(sys.argv) > 1 else "first-light.json", "w"))
print(BARS*4*60/BPM,"s")

# The page's picture of the minute: its real wave.  first-light-picture.py IN.wav OUT.png FONT_DIR
import sys, wave, numpy as np
from PIL import Image, ImageDraw, ImageFont
w=wave.open(sys.argv[1]); n=w.getnframes()
b=np.frombuffer(w.readframes(n),np.uint8).reshape(-1,3).astype(np.int32)
x=(((b[:,0]|b[:,1]<<8|b[:,2]<<16)<<8>>8)/2**23).reshape(-1,2).mean(1)
S=2; W,H=1600*S,360*S
im=Image.new('RGB',(W,H),(15,21,51)); d=ImageDraw.Draw(im)
L,R=40*S,W-40*S; mid=205*S; amp=125*S
edges=np.linspace(0,len(x),R-L+1).astype(int); pk=np.abs(x).max()
for i in range(R-L):
    s=x[edges[i]:edges[i+1]]
    d.line([(L+i,mid-s.max()/pk*amp),(L+i,mid-s.min()/pk*amp+1)],fill=(233,185,73))
B=lambda z: ImageFont.truetype(sys.argv[3]+'/Inter-Bold.ttf',z*S)
d.ellipse([40*S,24*S,88*S,72*S],fill=(233,185,73)); d.polygon([(57*S,36*S),(57*S,60*S),(78*S,48*S)],fill=(15,21,51))
d.text((104*S,48*S),'First Light',font=B(34),fill=(241,242,250),anchor='lm')
d.text((R,48*S),'1:00  ·  made in Fortuan',font=ImageFont.truetype(sys.argv[3]+'/Inter-Regular.ttf',24*S),fill=(169,175,208),anchor='rm')
im.resize((1600,360),Image.LANCZOS).save(sys.argv[2],optimize=True)

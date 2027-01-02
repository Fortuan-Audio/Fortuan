// The browser does the heavy part of sharing a sound: it draws the wave and cuts a short preview on the sharer's
// own computer. The server only keeps what comes out, so a long song costs it under 1 MB.
export const LEVELS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';

// A filled wave from pairs of (highest, lowest), each one character. Kept short: a page holds many.
export function wave(peaks) {
  if (!/^(?:[\w-]{2}){2,800}$/.test(peaks || '')) return '';
  const n = peaks.length / 2, y = c => LEVELS.indexOf(c);
  const top = [], bottom = [];
  for (let i = 0; i < n; i++) { top.push(i + ' ' + y(peaks[2 * i])); bottom.push(i + ' ' + y(peaks[2 * i + 1])); }
  return `<svg class="wave" viewBox="0 0 ${n - 1} 63" preserveAspectRatio="none" aria-hidden="true"><path d="M${top.join(' ')} ${bottom.reverse().join(' ')}Z"/></svg>`;
}

export const SCRIPT = (LIMIT) => `const f=document.getElementById('share'),file=document.getElementById('f'),say=t=>document.getElementById('said').textContent=t,L='${LEVELS}';
const AUDIO=/\\.(wav|flac|mp3|ogg|m4a|aiff?)$/i;
// 15 seconds from the loudest part, one channel, 32 kHz.
async function made(x){const ctx=new AudioContext(),a=await ctx.decodeAudioData(await x.arrayBuffer());ctx.close();
const ch=[...Array(a.numberOfChannels).keys()].map(i=>a.getChannelData(i)),n=a.length,mix=new Float32Array(n);
for(const c of ch)for(let i=0;i<n;i++)mix[i]+=c[i]/ch.length;
const points=Math.max(2,Math.min(400,n)),step=n/points;let peaks='',energy=[];
for(let p=0;p<points;p++){let hi=0,lo=0,e=0;const end=Math.floor((p+1)*step);for(let i=Math.floor(p*step);i<end;i++){const v=mix[i];if(v>hi)hi=v;if(v<lo)lo=v;e+=v*v}
const l=v=>L[Math.max(0,Math.min(63,Math.round(31.5-v*31.5)))];peaks+=l(hi)+l(lo);energy.push(e)}
const want=15*a.sampleRate,wide=Math.max(1,Math.round(want/step));let best=0,sum=0,most=-1;
for(let p=0;p<points;p++){sum+=energy[p]-(p>=wide?energy[p-wide]:0);if(sum>most){most=sum;best=Math.max(0,p-wide+1)}}
const from=Math.max(0,Math.min(Math.floor(best*step),n-want)),len=Math.min(want,n-from),rate=32000,off=new OfflineAudioContext(1,Math.max(1,Math.ceil(len/a.sampleRate*rate)),rate);
const b=off.createBuffer(1,len,a.sampleRate);b.copyToChannel(mix.subarray(from,from+len),0);const s=off.createBufferSource();s.buffer=b;s.connect(off.destination);s.start();
const out=(await off.startRendering()).getChannelData(0),w=new DataView(new ArrayBuffer(44+out.length*2)),put=(at,t)=>[...t].forEach((c,i)=>w.setUint8(at+i,c.charCodeAt(0)));
put(0,'RIFF');w.setUint32(4,36+out.length*2,true);put(8,'WAVEfmt ');w.setUint32(16,16,true);w.setUint16(20,1,true);w.setUint16(22,1,true);w.setUint32(24,rate,true);w.setUint32(28,rate*2,true);w.setUint16(32,2,true);w.setUint16(34,16,true);put(36,'data');w.setUint32(40,out.length*2,true);
for(let i=0;i<out.length;i++)w.setInt16(44+i*2,Math.max(-1,Math.min(1,out[i]))*32767,true);
return{peaks,preview:new Blob([w],{type:'audio/wav'})}}
f.onsubmit=async e=>{e.preventDefault();const go=f.querySelector('button');go.disabled=true;
try{const x=file.files[0],d=new FormData(f);if(x&&x.size>${LIMIT})d.delete('file');
if(x&&AUDIO.test(x.name)){say('Making the preview on your computer');try{const m=await made(x);d.set('preview',m.preview,'preview.wav');d.set('peaks',m.peaks)}catch(err){say('No preview from this file')}}
if(x&&x.size>${LIMIT}&&!d.has('preview')&&!d.get('link')){say('File is too big to keep here. Add a link to it in your own cloud.');go.disabled=false;return}
say('Sharing');const r=await fetch(f.action,{method:'POST',body:d});location.href=r.url}
catch(err){say('Did not go through. Try again.');go.disabled=false}};`;

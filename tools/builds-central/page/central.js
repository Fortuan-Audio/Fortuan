/* Builds Central: every build, and what is shown for it. Builds publish by themselves; nothing here holds one back.
   db: builds/<id> = what the build is (Claude and this page write it); sheets/<id> = what Ilja chose (only Ilja's edits,
   plus "applied", the savedAt Claude last carried to the download page). */
(function(){
var STOCK=["0-logo-wall.jpg","1-transform-box.jpg","2-mix-in-3d.jpg","3-instruments.jpg","4-effects.jpg","5-automation.jpg","6-mixer.jpg","7-push-and-lessons.jpg","8-shortcuts.jpg","9-mouse-buttons.jpg","10-stream-deck-and-loupedeck.jpg","logo-square.png","logo-poster.png"].filter(function(n){return /\.jpg$/.test(n)});
var db=null,assets=null,builds={},sheets={},gotB=false,gotS=false,sel=null,draft=null,timer=0,saving=false,again=false,stockOpen=false;
function $(i){return document.getElementById(i)}
function el(t,c,x){var e=document.createElement(t);if(c)e.className=c;if(x!=null)e.textContent=x;return e}
function idOf(v){return "v"+String(v).replace(/\./g,"-")}
function num(v){var p=String(v).split(".");return (+p[0])*100000+(+p[1]||0)}
function day(s){var d=new Date(s);return !s||isNaN(d)?"":d.toLocaleDateString("en-GB",{day:"numeric",month:"short",timeZone:"Europe/Brussels"})}
function when(s){var d=new Date(s);return !s||isNaN(d)?"":d.toLocaleString("en-GB",{day:"numeric",month:"short",hour:"2-digit",minute:"2-digit",timeZone:"Europe/Brussels"})}
var NAMES={mac:"Mac",win:"Windows",linux:"Linux"};
var SAY={out:"out",waiting:"not out yet",next:"next"};
function chips(b){var c=el("div","bc-chips");
  if(b.next){c.appendChild(el("span","bc-c next","Next update"));return c}
  if(b.skipped){c.appendChild(el("span","bc-c","Never published"));return c}
  ["mac","win","linux"].forEach(function(s){var v=(b.state||{})[s]||"";c.appendChild(el("span","bc-c "+v,NAMES[s]+(SAY[v]?" "+SAY[v]:"")))});return c}
function order(){return Object.keys(builds).sort(function(a,b){return num(builds[b].version)-num(builds[a].version)})}
function list(){var box=$("bc-list"),x=box.scrollLeft;box.textContent="";
  order().forEach(function(id){var b=builds[id],s=sheets[id],btn=el("button","bc-b");btn.type="button";btn.setAttribute("aria-pressed",sel===id?"true":"false");
    btn.appendChild(el("b",null,b.version));
    var sub=[day(b.date),s&&s.headline].filter(Boolean).join(" · ");if(sub)btn.appendChild(el("small",null,sub));
    btn.appendChild(chips(b));btn.onclick=function(){open(id)};box.appendChild(btn)});
  box.scrollLeft=x}
function blank(id){var b=builds[id]||{};return{headline:"",text:"",lines:(b.lines||[]).map(function(s){return{s:s,on:true}}),pictures:[],savedAt:"",applied:""}}
function fromStore(id){var s=sheets[id],d=blank(id);if(!s)return d;
  ["headline","text","savedAt","applied"].forEach(function(k){if(typeof s[k]==="string")d[k]=s[k]});
  if(Array.isArray(s.lines))d.lines=s.lines.map(function(l){return{s:String(l.s),on:l.on!==false}});
  if(Array.isArray(s.pictures))d.pictures=s.pictures.map(function(p){var o={caption:String(p.caption||"")};if(p.stock)o.stock=String(p.stock);if(p.asset){o.asset=String(p.asset);o.type=String(p.type||"")}return o});
  return d}
function src(p){return p.stock?(STOCK.indexOf(p.stock)>=0?"pics/"+p.stock:""):"/_blob/"+encodeURIComponent(p.asset)}
function state(t,warn){var s=$("bc-state");if(!s)return;s.textContent=t;s.className=warn?"bc-warn":""}
function status(){if(!draft)return;
  state(!draft.savedAt?"Nothing changed yet. This build goes out with its usual text."
    :draft.applied===draft.savedAt?"Saved, and on the download page."
    :"Saved. Claude takes it to the download page at the next release run (12:23, 16:39 or 19:39); the page changes at the publish run after that.")}
function touch(){draft.savedAt=new Date().toISOString();state("Saving…");preview();clearTimeout(timer);timer=setTimeout(save,700)}
async function save(){
  if(saving){again=true;return}saving=true;var id=sel,d=JSON.parse(JSON.stringify(draft));
  try{delete d.applied;var doc=db.doc("sheets/"+id),old=sheets[id];if(old&&old.applied)d.applied=old.applied;await doc.set(d);sheets[id]=d;if(id===sel)status();list()}
  catch(e){state("Not saved: "+(e&&(e.code||e.message)||"unknown reason")+". Trying again.",true);clearTimeout(timer);timer=setTimeout(save,5000)}
  saving=false;if(again){again=false;save()}}
function flush(){if(timer){clearTimeout(timer);timer=0;if(draft&&draft.savedAt&&db)save()}}
function preview(){var p=$("bc-prev");if(!p)return;p.textContent="";
  p.appendChild(el("b",null,draft.headline||"Fortuan "+builds[sel].version));
  if(draft.pictures[0]){var i=el("img");i.src=src(draft.pictures[0]);i.alt=draft.pictures[0].caption;p.appendChild(i)}
  if(draft.text)p.appendChild(el("div",null,draft.text));
  var u=el("ul");draft.lines.filter(function(l){return l.on&&l.s.trim()}).forEach(function(l){u.appendChild(el("li",null,l.s))});p.appendChild(u);
  if(draft.pictures.length>1)p.appendChild(el("div","bc-note","+ "+(draft.pictures.length-1)+" more pictures below the text"))}
function pictures(){var box=$("bc-pics");box.textContent="";
  draft.pictures.forEach(function(p,k){var c=el("div","bc-pic"),i=el("img");i.src=src(p);i.alt=p.caption;c.appendChild(i);
    var cap=el("input");cap.type="text";cap.placeholder="Caption";cap.value=p.caption;cap.setAttribute("aria-label","Caption");cap.oninput=function(){p.caption=cap.value;touch()};c.appendChild(cap);
    var r=el("div");
    if(k){var f=el("button","bc-btn","Make main");f.type="button";f.onclick=function(){draft.pictures.splice(k,1);draft.pictures.unshift(p);touch();pictures()};r.appendChild(f)}else r.appendChild(el("span","bc-c out","Main picture"));
    var x=el("button","bc-btn","Remove");x.type="button";x.onclick=function(){draft.pictures.splice(k,1);touch();pictures()};r.appendChild(x);c.appendChild(r);box.appendChild(c)});
  var st=$("bc-stock");st.hidden=!stockOpen;st.textContent="";
  STOCK.forEach(function(n){var b=el("button");b.type="button";var on=draft.pictures.some(function(p){return p.stock===n});b.setAttribute("aria-pressed",on?"true":"false");
    var i=el("img");i.src="pics/"+n;i.alt=n.replace(/^\d+-|\.jpg$/g,"").replace(/-/g," ");b.title=i.alt;b.appendChild(i);
    b.onclick=function(){if(on)draft.pictures=draft.pictures.filter(function(p){return p.stock!==n});else draft.pictures.push({stock:n,caption:""});touch();pictures()};st.appendChild(b)})}
async function upload(files){
  var id=sel,mine=draft;
  for(var k=0;k<files.length;k++){var f=files[k];if(!/^image\/(png|jpeg|gif|webp)$/.test(f.type)){state(f.name+" is not a PNG, JPEG, GIF or WebP picture.",true);continue}
    state("Adding "+f.name+"…");
    try{var r=await assets.upload(f);if(sel!==id||draft!==mine){state("You changed build while "+f.name+" was being added. Add it again.",true);return}draft.pictures.push({asset:r.id,type:f.type,caption:""});touch();pictures()}
    catch(e){state("Could not add "+f.name+": "+(e&&(e.message||e.code)||"unknown reason"),true)}}}
function open(id){flush();sel=id;draft=null;list();editor()}
function editor(){
  var ed=$("bc-ed");ed.textContent="";var b=builds[sel];if(!b)return;
  ed.appendChild(el("h2",null,"Fortuan "+b.version));ed.appendChild(chips(b));
  if(b.state&&b.state.win==="waiting"&&b.checked)ed.appendChild(el("div","bc-note","Checked "+when(b.checked)+"."));
  if(!gotS){ed.appendChild(el("p","bc-note",db===false?"Your choices cannot be read here. Open this page signed in to Claude.":"Loading your choices…"));return}
  draft=fromStore(sel);
  function h(t){ed.appendChild(el("h3",null,t))}
  h("Headline");var hl=el("input");hl.type="text";hl.value=draft.headline;hl.placeholder="Fortuan "+b.version;hl.setAttribute("aria-label","Headline");hl.oninput=function(){draft.headline=hl.value;touch()};ed.appendChild(hl);
  h("Your words");var tx=el("textarea");tx.rows=3;tx.value=draft.text;tx.setAttribute("aria-label","Text");tx.oninput=function(){draft.text=tx.value;touch()};ed.appendChild(tx);
  h("Pictures");var pg=el("div","bc-pics");pg.id="bc-pics";ed.appendChild(pg);
  var row=el("div","bc-chips"),add=el("button","bc-btn","Pick from the app's pictures");add.type="button";add.onclick=function(){stockOpen=!stockOpen;pictures()};row.appendChild(add);
  if(assets){var up=el("label","bc-btn","Add your own"),fi=el("input");fi.type="file";fi.accept="image/png,image/jpeg,image/gif,image/webp";fi.multiple=true;fi.hidden=true;fi.onchange=function(){upload(Array.from(fi.files));fi.value=""};up.appendChild(fi);row.appendChild(up)}
  ed.appendChild(row);var st=el("div","bc-stock");st.id="bc-stock";ed.appendChild(st);
  ed.appendChild(el("div","bc-note","Pictures you choose become public on the download page."));
  h("What is new");
  if(b.next)ed.appendChild(el("div","bc-note","Change these before the update is built and the app shows them too. Untick to leave a line out."));
  else ed.appendChild(el("div","bc-note","These change the download page only; the app already carries its own list. Untick to leave a line out."));
  draft.lines.forEach(function(l){var r=el("div","bc-line"+(l.on?"":" off")),c=el("input"),t=el("textarea");c.type="checkbox";c.checked=l.on;c.setAttribute("aria-label","Show this line");t.rows=1;t.value=l.s;t.setAttribute("aria-label","Line");
    c.onchange=function(){l.on=c.checked;r.className="bc-line"+(l.on?"":" off");touch()};t.oninput=function(){l.s=t.value;touch()};r.appendChild(c);r.appendChild(t);ed.appendChild(r)});
  h("How the download page will read");var pv=el("div","bc-prev");pv.id="bc-prev";ed.appendChild(pv);
  ed.appendChild(el("div","bc-note","Shown on the download page. Not yet on the website, Microsoft Store or Snap Store."));
  var s=el("div");s.id="bc-state";ed.appendChild(s);
  pictures();preview();status()}
function redraw(){list();if(!sel&&order().length){var o=order(),first=o.filter(function(i){return !builds[i].next&&!builds[i].skipped})[0]||o[0];sel=first;list();editor()}}
/* the builders' own reading: jobs per system, and versions that came out */
var SYS={Mac:"mac",Windows:"win",Linux:"linux"};
function live(B,at){
  var box=$("bc-sys");box.textContent="";
  var jobs=(B&&B.jobs)||[];
  Object.keys(SYS).forEach(function(n){
    var c=el("div","bc-s"),mine=jobs.filter(function(j){return j.system===n});
    var run=mine.filter(function(j){return j.state==="running"}),last=mine.filter(function(j){return j.state==="success"||j.state==="failed"})[0];
    c.appendChild(el("b",null,n));
    var pc=run.map(function(j){return j.percent}).filter(function(x){return typeof x==="number"});
    c.appendChild(el("span",null,run.length?"Building now"+(pc.length?", about "+Math.min.apply(null,pc)+"%":""):last?(last.state==="success"?"Last build passed":"Last build failed"):B?"Nothing running":"No reading yet"));
    if(run.length&&pc.length){var bar=el("div","bc-bar"),i=el("i");i.style.width=Math.max(0,Math.min(100,Math.min.apply(null,pc)))+"%";bar.appendChild(i);c.appendChild(bar)}
    box.appendChild(c)});
  var t=B&&B.at?(typeof B.at==="number"?B.at*1000:B.at):at;
  $("bc-at").textContent=t?"Builders read "+when(t)+" (Brussels).":"";
  merge(B)}
var pending=null;
function merge(B){
  if(!B)return;if(!gotB||!db){pending=B;return}
  (B.releases||[]).forEach(function(r){var v=String(r.version||"");if(!/^\d+\.\d+$/.test(v))return;var id=idOf(v),b=builds[id];
    if(b&&b.date&&!b.next&&!b.skipped)return;
    var n=Object.assign({},b||{version:v,lines:[],state:{}},{date:String(r.at||"").slice(0,10)});delete n.next;delete n.skipped;
    db.doc("builds/"+id).set(n).catch(function(){})})}
window.BC={live:live};
document.querySelectorAll(".bc-tabs button").forEach(function(t){t.onclick=function(){
  document.querySelectorAll(".bc-tabs button").forEach(function(o){o.setAttribute("aria-selected",o===t?"true":"false")});
  $("bc-builds").hidden=t.dataset.p!=="builds";$("bc-map").hidden=t.dataset.p!=="map"}});
window.addEventListener("pagehide",flush);
live(null);
(async function(){
  var slow=setTimeout(function(){if(!gotB)$("bc-list").textContent="The list has not loaded yet. It fills in by itself when it does."},10000);
  try{db=window.claude&&await window.claude.use("db")}catch(e){db=null}
  if(!db){clearTimeout(slow);db=false;$("bc-list").textContent="Builds can be read when this page is opened signed in to Claude.";return}
  try{assets=await window.claude.use("assets")}catch(e){assets=null}
  function watch(){
    db.collection("builds").onSnapshot(function(s){clearTimeout(slow);builds={};s.docs.forEach(function(x){var d=x.data();if(d&&d.version)builds[x.id]=d});gotB=true;redraw();if(pending){var p=pending;pending=null;merge(p)}},function(){setTimeout(watch,15000)})}
  function watchSheets(){
    db.collection("sheets").onSnapshot(function(s){var next={};s.docs.forEach(function(x){next[x.id]=x.data()});sheets=next;
      var first=!gotS;gotS=true;list();
      if(!sel)return;
      if(first||!draft){editor();return}
      /* another device saved, or Claude marked it applied: never rebuild a field being typed in */
      var inside=$("bc-ed").contains(document.activeElement)&&/INPUT|TEXTAREA/.test(document.activeElement.tagName);
      var far=sheets[sel];if(!far)return;
      if(far.savedAt===draft.savedAt){draft.applied=far.applied||"";status()}else if(!inside&&!saving&&far.savedAt>draft.savedAt)editor()},
      function(){setTimeout(watchSheets,15000)})}
  watch();watchSheets()})();
})();

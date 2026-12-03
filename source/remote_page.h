#pragma once
// The web page of the phone remote (see remote.h): one self-contained HTML page, served at "/".
// It asks the Switch for what is playing about once a second and sends commands to /api/cmd.

#include <string>

namespace remote_page {

inline std::string html() {
	return R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0d1117">
<title>ShaderFun Remote</title>
<style>
:root{--bg:#0d1117;--card:#161b22;--line:#262d37;--fg:#e6edf3;--dim:#8b96a3;--acc:#58a6ff;--acc2:#1f6feb}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;background:var(--bg);color:var(--fg);font:16px/1.35 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
body{padding:env(safe-area-inset-top) env(safe-area-inset-right) 0 env(safe-area-inset-left);max-width:760px;margin:0 auto}
#player{position:sticky;top:0;z-index:5;background:var(--card);border-bottom:1px solid var(--line);padding:12px 14px 10px}
#np{display:flex;align-items:center;gap:12px;min-height:72px}
.tx{flex:1;min-width:0}
#artbox{position:relative;width:72px;height:72px;flex:none;border-radius:8px;background:#21262d;overflow:hidden;display:flex;align-items:center;justify-content:center;font-size:2rem;color:var(--dim);cursor:pointer}
#artbox img{position:absolute;inset:0;width:100%;height:100%;object-fit:cover}
#artbox.noart img{display:none}
#big{display:none;position:fixed;inset:0;z-index:20;background:rgba(0,0,0,.98);overflow-y:auto;-webkit-overflow-scrolling:touch;padding:calc(16px + env(safe-area-inset-top)) 16px 40px}
#bigin{max-width:560px;margin:0 auto}
#bigx{position:fixed;top:calc(10px + env(safe-area-inset-top));right:12px;z-index:21;background:#21262d;color:var(--fg);border:0;border-radius:50%;width:40px;height:40px;font-size:1.2rem;cursor:pointer}
#bigimg{display:block;max-width:100%;max-height:44vh;margin:6px auto 14px;border-radius:10px;box-shadow:0 10px 40px rgba(0,0,0,.6)}
#bigph{text-align:center;font-size:4rem;color:var(--dim);margin:10px 0}
.hd b{display:block;font-size:1.3rem;line-height:1.25}.hd .ar{color:var(--acc)}.hd .al{color:var(--dim)}
.kv{display:grid;grid-template-columns:7.2rem 1fr;gap:5px 10px;font-size:.9rem;margin-bottom:6px}
.kv span:nth-child(odd){color:var(--dim)}.kv span:nth-child(even){word-break:break-word}
.pth{color:var(--dim);font-size:.8rem;word-break:break-all;margin-top:14px}
#title{font-weight:650;font-size:1.1rem;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#sub{color:var(--dim);font-size:.92rem;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.seek{display:flex;align-items:center;gap:8px;margin:8px 0 2px;color:var(--dim);font-size:.8rem;font-variant-numeric:tabular-nums}
input[type=range]{flex:1;accent-color:var(--acc);height:28px;margin:0}
.ctl{display:flex;align-items:center;justify-content:center;gap:10px;margin-top:2px}
.ctl button{background:#21262d;color:var(--fg);border:0;border-radius:50%;width:48px;height:48px;font-size:1.15rem;cursor:pointer}
.ctl button.big{width:60px;height:60px;background:var(--acc2);font-size:1.4rem}
.ctl button:active{filter:brightness(1.3)}
.ctl .mode{border-radius:20px;width:auto;padding:0 14px;height:38px;font-size:.8rem;color:var(--dim)}
.vol{display:flex;align-items:center;gap:8px;margin-top:6px;color:var(--dim);font-size:.85rem}
#off{display:none;background:#5a1d1d;color:#ffd7d7;text-align:center;padding:6px;font-size:.85rem}
nav{display:flex;overflow-x:auto;gap:4px;padding:8px 10px;border-bottom:1px solid var(--line);scrollbar-width:none}
nav button{flex:none;background:none;border:0;color:var(--dim);padding:8px 12px;border-radius:18px;font-size:.95rem;cursor:pointer}
nav button.on{background:var(--acc2);color:#fff}
#view{padding:6px 10px 90px}
.bar{display:flex;gap:8px;align-items:center;margin:8px 0}
.rform{flex-wrap:wrap}.rform input[type=text]{flex:1 1 140px}.rform .btn{flex:none}
.bar input[type=search],.bar input[type=text]{flex:1;min-width:0;background:var(--card);border:1px solid var(--line);color:var(--fg);border-radius:10px;padding:11px 12px;font-size:1rem}
.btn{background:#21262d;color:var(--fg);border:0;border-radius:10px;padding:9px 13px;font-size:.9rem;cursor:pointer}
.btn.p{background:var(--acc2)}
h3{margin:16px 4px 4px;font-size:.8rem;text-transform:uppercase;letter-spacing:.06em;color:var(--dim)}
.row{display:flex;align-items:center;gap:6px;padding:9px 6px;border-bottom:1px solid var(--line);cursor:pointer}
.row:active{background:#1c2230}
.row.now{background:#12233a}
#love{border-radius:50%;width:38px;height:38px;padding:0;font-size:1.05rem;color:#ff6b8b;display:none}
.lovebtn{display:none;margin:10px 0 2px}
.row .n{width:2rem;text-align:right;color:var(--dim);font-size:.8rem;flex:none}
.txt{flex:1;min-width:0}
.txt b{display:block;font-weight:550;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.txt small{display:block;color:var(--dim);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.row button{flex:none;background:none;border:1px solid var(--line);color:var(--dim);border-radius:8px;width:38px;height:36px;font-size:1rem;cursor:pointer}
.row button:active{background:#21262d}
.row button:disabled{opacity:.25;cursor:default}
.mv{flex:none;display:flex;flex-direction:column;gap:2px}
.row .mv button{width:38px;height:22px;font-size:.62rem;border-radius:6px;padding:0}
.row.moved{background:#1b3324;transition:background .6s}
.btn:disabled{opacity:.7;cursor:default}
.empty{color:var(--dim);text-align:center;padding:30px 10px}
#toast{position:fixed;left:50%;bottom:20px;transform:translateX(-50%);background:#30363d;color:#fff;padding:10px 16px;border-radius:20px;font-size:.9rem;opacity:0;transition:opacity .2s;pointer-events:none;max-width:90%;text-align:center;z-index:30}
#toast.on{opacity:1}
</style></head><body>
<div id="off">Cannot reach the Switch. Is ShaderFun still running and on Wi-Fi?</div>
<div id="player">
 <div id="np"><div id="artbox" class="noart"><img id="art" alt=""><span>&#9835;</span></div><div class="tx"><div id="title">Nothing playing</div><div id="sub">&nbsp;</div></div></div>
 <div class="seek"><span id="t0">0:00</span><input type="range" id="seek" min="0" max="1" step="1" value="0"><span id="t1">0:00</span></div>
 <div class="ctl"><button id="prev" title="Previous">&#9198;</button><button id="pp" class="big" title="Play / pause">&#9654;</button><button id="next" title="Next">&#9197;</button><button id="mode" class="mode" title="Play mode">Mode</button><button id="love" class="mode" title="Love on Last.fm">&#9829;</button></div>
 <div class="vol"><span>Vol</span><input type="range" id="vol" min="0" max="128" step="1" value="64"></div>
</div>
<nav id="tabs"></nav>
<div id="view"></div>
<div id="big"><button id="bigx" title="Close">&#10005;</button><div id="bigin"><img id="bigimg" alt=""><div id="bigph">&#9835;</div><div id="bigtxt"></div></div></div>
<div id="toast"></div>
<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s==null?'':s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const enc=encodeURIComponent;
const TABS=[['search','Search'],['queue','Queue'],['radio','Radio'],['albums','Albums'],['artists','Artists'],['genres','Genres'],['new','Recently added'],['history','History'],['lists','Playlists']];
let S={},tab='search',dragSeek=false,dragVol=false,items=[],groups=[],lastQ='',histMost=false,lastTc=-1,lastQn=-1,cache={};
let toastT=0;
function toast(m){const t=$('#toast');t.textContent=m;t.classList.add('on');clearTimeout(toastT);toastT=setTimeout(()=>t.classList.remove('on'),2600);}
async function j(u,o){const r=await fetch(u,o);if(!r.ok)throw new Error(r.status);return r.json();}
const form=o=>Object.entries(o).map(([k,v])=>enc(k)+'='+enc(v)).join('&');
async function cmd(o,quiet){
 try{const r=await j('/api/cmd',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:form(o)});
  if(r.problem)toast(r.problem);else if(!quiet&&r.ok===false)toast('That did not work');
  poll();return r;}
 catch(e){toast('Cannot reach the Switch');}
}
function fmt(s){s=Math.max(0,Math.floor(s||0));return Math.floor(s/60)+':'+String(s%60).padStart(2,'0');}
function curPos(){let p=S.pos||0;if(S.playing&&!S.paused&&!S.loading)p+=(Date.now()-(S.t||Date.now()))/1000;return S.dur?Math.min(p,S.dur):p;}
async function poll(){
 try{S=await j('/api/state');S.t=Date.now();$('#off').style.display='none';draw();}
 catch(e){$('#off').style.display='block';}
}
function draw(){
 $('#title').textContent=S.has?(S.title||'Unknown'):'Nothing playing';
 $('#sub').innerHTML=S.has?(S.loading?'Loading song...':esc(S.sub)||'&nbsp;'):'&nbsp;';
 const run=S.playing&&!S.paused;
 $('#pp').innerHTML=run?'&#9208;':'&#9654;';
 $('#mode').textContent=S.mode||'Mode';
 if(!dragVol)$('#vol').value=S.vol;
 $('#seek').disabled=!S.canSeek;
 tick();
 $('#love').style.display=S.lfm&&S.has&&!S.radio?'inline-block':'none'; // (a radio station cannot be loved)
 if(lastLc!==null&&S.lc!==lastLc&&S.lm){toast(S.lm);loveDone(S.lm);}
 lastLc=S.lc;
 const key=S.has?S.tc+'|'+S.title:'-';
 if(key!==artKey){artKey=key;loadArt();}
 if(tab==='queue'&&(S.tc!==lastTc||S.qn!==lastQn||S.qi!==lastQi))loadQueue(true);
 if(tab==='radio'&&(S.tc!==lastTc||S.qi!==lastQi))refreshRadioList(true); // (which station is playing)
 lastTc=S.tc;lastQn=S.qn;lastQi=S.qi;
}
let lastQi=-1,artKey=null,lastLc=null;
// the cover of the song that is playing: asked for again only when the song changes; no cover = the note symbol stays
function loadArt(){
 const b=$('#artbox'),i=$('#art');
 b.classList.add('noart');
 if(!S.has)return;
 i.onload=()=>b.classList.remove('noart');
 i.onerror=()=>b.classList.add('noart');
 i.src='/api/art?tc='+S.tc;
}
// tap the cover: it gets big, with the song's tags and file details (the same as R3 on the Switch)
$('#artbox').onclick=async()=>{
 if(!S.has)return;
 const noart=$('#artbox').classList.contains('noart');
 $('#bigimg').style.display=noart?'none':'block';$('#bigph').style.display=noart?'block':'none';
 if(!noart)$('#bigimg').src=$('#art').src;
 $('#bigtxt').innerHTML='<div class="empty">Loading...</div>';
 $('#big').style.display='block';$('#big').scrollTop=0;
 try{
  const r=await j('/api/info');
  const kv=l=>l.length?'<div class="kv">'+l.map(p=>'<span>'+esc(p[0])+'</span><span>'+esc(p[1])+'</span>').join('')+'</div>':'';
  $('#bigtxt').innerHTML='<div class="hd"><b>'+esc(r.title||S.title)+'</b>'+(r.artist?'<b class="ar" style="font-size:1rem">'+esc(r.artist)+'</b>':'')+(r.album?'<b class="al" style="font-size:1rem;font-weight:400">'+esc(r.album)+'</b>':'')+'</div>'
   +(S.lfm?'<button class="btn lovebtn" style="display:inline-block" data-love="1" data-tc="'+S.tc+'">&#9829; Love on Last.fm</button>':'')
   +'<h3>Tags</h3>'+(r.tags.length?kv(r.tags):'<div style="color:var(--dim)">No tags in this file</div>')
   +'<h3>File</h3>'+kv(r.file)+'<div class="pth">'+esc(r.path)+'</div>';
 }catch(e){$('#bigtxt').innerHTML=empty('Could not load the details');}
};
$('#big').onclick=e=>{if(!e.target.closest('#bigtxt')&&e.target.id!=='bigimg')$('#big').style.display='none';};
$('#bigx').onclick=()=>{$('#big').style.display='none';};
function tick(){
 if(dragSeek)return;
 const d=S.dur||0,p=curPos();
 $('#seek').max=Math.max(1,Math.floor(d));$('#seek').value=Math.floor(p);
 $('#t0').textContent=fmt(p);$('#t1').textContent=d?fmt(d):(S.radio?'LIVE':'-:--');
}
setInterval(tick,250);setInterval(poll,1000);
$('#pp').onclick=()=>cmd({c:'toggle'});
$('#prev').onclick=()=>cmd({c:'prev'});
$('#next').onclick=()=>cmd({c:'next'});
$('#mode').onclick=()=>cmd({c:'mode'});
// The heart. From the tags panel (b = its button) the button shows what is happening; the answer from Last.fm arrives a moment later
// with the next state (see loveDone). The panel belongs to the song it was opened for: the Switch refuses if another one plays now.
async function love(b){
 if(b&&b.disabled)return;
 const old=b?b.innerHTML:'';
 if(b){b.disabled=true;b.innerHTML='&#9829; Sending...';setTimeout(()=>{if(b.disabled&&b.innerHTML.indexOf('Sending')>=0){b.disabled=false;b.innerHTML=old;}},15000);}
 const o={c:'love'};if(b&&b.dataset.tc)o.tc=b.dataset.tc;
 const r=await cmd(o,true);
 if(!r||!r.ok||r.problem){if(b){b.disabled=false;b.innerHTML=old;}return;} // (cmd() has shown the reason)
 toast('Sending to Last.fm...');
}
function loveDone(m){
 const ok=m.indexOf('Loved on Last.fm')===0;
 document.querySelectorAll('.lovebtn').forEach(b=>{b.disabled=ok;b.innerHTML=ok?'&#9829; Loved on Last.fm':'&#9825; Try again: love on Last.fm';});
}
$('#love').onclick=()=>love(null);
document.addEventListener('click',e=>{const b=e.target.closest('[data-love]');if(b)love(b);});
$('#seek').addEventListener('input',e=>{dragSeek=true;$('#t0').textContent=fmt(e.target.value);});
$('#seek').addEventListener('change',e=>{cmd({c:'seek',v:e.target.value},true);setTimeout(()=>dragSeek=false,400);});
$('#vol').addEventListener('input',e=>{dragVol=true;});
$('#vol').addEventListener('change',e=>{cmd({c:'volume',v:e.target.value},true);setTimeout(()=>dragVol=false,400);});

// ---- tabs
$('#tabs').innerHTML=TABS.map(([k,l])=>'<button data-t="'+k+'">'+l+'</button>').join('');
$('#tabs').onclick=e=>{const b=e.target.closest('button');if(b)show(b.dataset.t);};
function show(t){
 tab=t;
 document.querySelectorAll('#tabs button').forEach(b=>b.classList.toggle('on',b.dataset.t===t));
 if(t==='search')viewSearch();else if(t==='queue')loadQueue();else if(t==='radio')loadRadio();
 else if(t==='albums'||t==='artists'||t==='genres')loadGroups(t);
 else if(t==='new')loadItems('/api/recent','Nothing in the library yet');
 else if(t==='history')viewHistory();else if(t==='lists')loadPlaylists();
}
const V=()=>$('#view');
function empty(m){return '<div class="empty">'+esc(m)+'</div>';}
function when(w){if(!w)return '';const d=Math.floor((Date.now()/1000-w)/86400);return d<=0?'today':d===1?'yesterday':d+' days ago';}
function trackRows(list,withN){
 items=list;
 return list.map((t,i)=>'<div class="row" data-i="'+i+'"><div class="txt"><b>'+esc(t.t)+'</b><small>'+esc([t.a,t.l].filter(Boolean).join(' \u00b7 '))+(t.w?(' \u00b7 '+(withN&&t.n?t.n+' plays \u00b7 last ':'added ')+when(t.w)):'')+'</small></div>'
  +'<button data-a="next" title="Play next">&#10515;</button><button data-a="add" title="Add to queue">+</button></div>').join('');
}
function playBar(){return '<div class="bar"><button class="btn p" data-a="playall">Play all</button><button class="btn" data-a="addall">Add all to queue</button></div>';}
function groupRows(gs,kind){
 groups=gs;
 return gs.map((g,i)=>'<div class="row" data-g="'+i+'" data-k="'+kind+'"><div class="txt"><b>'+esc(g.n)+'</b><small>'+esc(g.s&&kind==='albums'?g.s+' \u00b7 ':'')+(g.c?g.c+' songs':'')+'</small></div></div>').join('');
}
V().onclick=async e=>{
 const btn=e.target.closest('button[data-a]'),row=e.target.closest('.row');
 const a=btn?btn.dataset.a:null;
 if(a==='playall'){return playList(0);}
 if(a==='addall'){return addList(items,false);}
 if(a==='back'){return show(tab);}
 if(a==='clear'){await cmd({c:'qclear'});return loadQueue(true);}
 if(a==='saveq')return showSaveForm();
 if(a==='saveqgo')return saveQueue();
 if(a==='saveqno')return loadQueue(true);
 if(a==='recent'||a==='most'){histMost=a==='most';return viewHistory();}
 if(a==='radd')return addStation();
 if(!row)return;
 if(row.dataset.s!==undefined){ // a station
  const i=+row.dataset.s,u=row.dataset.u,nm=row.dataset.nm;
  if(a==='rrm'){if(!confirm('Remove "'+nm+'" from the list?'))return;await cmd({c:'radioremove',v:i,u:u});return refreshRadioList(true);}
  if(a==='rname'){const n=prompt('Station name',nm);if(n===null)return;await cmd({c:'radiorename',v:i,u:u,name:n});return refreshRadioList(true);}
  const r=await cmd({c:'radioplay',v:i,u:u});
  if(r&&r.ok&&!r.problem)toast('Playing '+nm);
  return refreshRadioList(true);
 }
 if(row.dataset.q!==undefined){
  const q=+row.dataset.q;
  if(a==='qnext'){await cmd({c:'qnext',v:q});toast('Plays next');return loadQueue(true);}
  if(a==='qrm'){await cmd({c:'qremove',v:q});return loadQueue(true);}
  if(a==='qup'||a==='qdown'){
   if(btn.disabled)return;
   const to=a==='qup'?q-1:q+1,top=row.getBoundingClientRect().top;
   const r=await cmd({c:'qmove',v:q,to:to,h:row.dataset.h||''},true);
   await loadQueue(true);
   // keep the moved song where the finger is, so the arrow can be tapped again to move it further
   const nr=V().querySelector('.row[data-q="'+to+'"]');
   if(nr&&r&&r.ok){window.scrollBy(0,nr.getBoundingClientRect().top-top);flashQ=to;clearTimeout(flashT);flashT=setTimeout(()=>{flashQ=null;const m=V().querySelector('.row.moved');if(m)m.classList.remove('moved');},900);flashRow();}
   return;
  }
  return cmd({c:'qjump',v:q});
 }
 if(row.dataset.g!==undefined){
  const g=groups[+row.dataset.g],k=row.dataset.k;
  if(k==='lists')return openList(g);
  return openGroup(k,g);
 }
 if(row.dataset.i!==undefined){
  const i=+row.dataset.i;
  if(a==='next')return addList([items[i]],true);
  if(a==='add')return addList([items[i]],false);
  return playList(i);
 }
};
async function playList(i){
 const r=await cmd({c:'playtracks',paths:items.map(t=>t.p).join('\n'),start:i});
 if(r&&r.ok&&!r.problem)toast('Playing');
}
async function addList(list,next){
 if(!list.length)return;
 const r=await cmd({c:'enqueue',paths:list.map(t=>t.p).join('\n'),next:next?1:0},true);
 if(r&&r.ok&&!r.problem)toast(next?'Plays next':(r.added>1?'Added '+r.added+' songs':'Added to queue'));
}
async function loadItems(url,emptyMsg){
 V().innerHTML=empty('Loading...');
 try{const r=await j(url);V().innerHTML=r.items.length?playBar()+trackRows(r.items):empty(emptyMsg);}
 catch(e){V().innerHTML=empty('Could not load');}
}
// ---- search
function viewSearch(){
 V().innerHTML='<div class="bar"><input type="search" id="q" placeholder="Search songs, albums, artists" autocomplete="off" value="'+esc(lastQ)+'"></div><div id="res"></div>';
 const q=$('#q');let t=0;
 q.oninput=()=>{clearTimeout(t);t=setTimeout(()=>doSearch(q.value),300);};
 if(lastQ)doSearch(lastQ);
}
async function doSearch(q){
 lastQ=q;q=q.trim();const res=$('#res');if(!res)return;
 if(!q){res.innerHTML='';return;}
 try{
  const r=await j('/api/search?q='+enc(q));if(q!==lastQ.trim())return;
  let h='';
  if(r.albums.length){groups=r.albums;h+='<h3>Albums</h3>'+groupRows(r.albums,'albums');}
  const albumsG=r.albums;
  if(r.artists.length){h+='<h3>Artists</h3>'+r.artists.map((g,i)=>'<div class="row" data-g="'+(albumsG.length+i)+'" data-k="artists"><div class="txt"><b>'+esc(g.n)+'</b><small>'+g.c+' songs</small></div></div>').join('');groups=albumsG.concat(r.artists);}
  if(r.songs.length){const keep=groups;h+='<h3>Songs</h3>'+trackRows(r.songs);groups=keep;}
  res.innerHTML=h||empty('Nothing found');
 }catch(e){res.innerHTML=empty('Search failed');}
}
// ---- albums / artists / genres / playlists
async function loadGroups(kind){
 V().innerHTML=empty('Loading...');
 try{
  if(!cache[kind])cache[kind]=(await j('/api/list?kind='+kind)).groups;
  drawGroups(kind);
 }catch(e){V().innerHTML=empty('Could not load');}
}
function drawGroups(kind){
 const all=cache[kind];
 V().innerHTML='<div class="bar"><input type="text" id="flt" placeholder="Filter" autocomplete="off"></div><div id="gl"></div>';
 const draw=f=>{const fl=f.trim().toLowerCase();const gs=all.filter(g=>!fl||(g.n+' '+(g.s||'')).toLowerCase().includes(fl));$('#gl').innerHTML=gs.length?groupRows(gs.slice(0,400),kind)+(gs.length>400?empty('Type to narrow down ('+gs.length+' matches)'):''):empty('Nothing here');};
 $('#flt').oninput=e=>draw(e.target.value);draw('');
}
async function openGroup(kind,g){
 V().innerHTML=empty('Loading...');
 try{
  const r=await j('/api/group?kind='+kind+'&name='+enc(g.n)+'&sub='+enc(g.s||''));
  V().innerHTML='<div class="bar"><button class="btn" data-a="back">&#8249; Back</button>'+'<b style="flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">'+esc(g.n)+'</b></div>'+playBar()+trackRows(r.items);
 }catch(e){V().innerHTML=empty('Could not load');}
}
async function loadPlaylists(){
 V().innerHTML=empty('Loading...');
 try{const r=await j('/api/playlists');V().innerHTML=r.groups.length?groupRows(r.groups,'lists'):empty('No playlists yet');}
 catch(e){V().innerHTML=empty('Could not load');}
}
async function openList(g){
 V().innerHTML=empty('Loading...');
 try{
  const r=await j('/api/playlist?path='+enc(g.s));
  V().innerHTML='<div class="bar"><button class="btn" data-a="back">&#8249; Back</button><b style="flex:1">'+esc(g.n)+'</b></div>'+(r.items.length?playBar()+trackRows(r.items):empty('Empty playlist'));
 }catch(e){V().innerHTML=empty('Could not load');}
}
function viewHistory(){
 V().innerHTML='<div class="bar"><button class="btn'+(histMost?'':' p')+'" data-a="recent">Recently played</button><button class="btn'+(histMost?' p':'')+'" data-a="most">Most played</button></div><div id="hl"></div>';
 j('/api/history?most='+(histMost?1:0)).then(r=>{$('#hl').innerHTML=r.items.length?playBar()+trackRows(r.items,true):empty('Nothing played yet');}).catch(()=>{$('#hl').innerHTML=empty('Could not load');});
}
// ---- radio: stations from radio.txt. The form is drawn once; only the list underneath is drawn again (so what is typed stays)
function hostOf(u){try{return new URL(u).host;}catch(e){return u;}}
function loadRadio(){
 V().innerHTML='<div class="bar rform"><input type="text" id="rn" placeholder="Name (optional)" maxlength="60" autocomplete="off"><input type="text" id="ru" placeholder="Address: a stream, or a .pls / .m3u" inputmode="url" autocapitalize="off" autocorrect="off" spellcheck="false" autocomplete="off"><button class="btn p" data-a="radd">Add</button></div><div id="rl"></div>';
 refreshRadioList(false);
}
async function refreshRadioList(quiet){
 const box=$('#rl');if(!box)return;
 const y=window.scrollY;
 if(!quiet)box.innerHTML=empty('Loading...');
 try{
  const r=await j('/api/radio');
  if(!$('#rl'))return;
  $('#rl').innerHTML=r.items.length?r.items.map(s=>'<div class="row'+(s.p?' now':'')+'" data-s="'+s.i+'" data-u="'+esc(s.u)+'" data-nm="'+esc(s.n)+'"><span class="n">'+(s.p?'&#9654;':s.i+1)+'</span><div class="txt"><b>'+esc(s.n)+'</b><small>'+esc(hostOf(s.u))+'</small></div><button data-a="rname" title="Rename">&#9998;</button><button data-a="rrm" title="Remove">&#10005;</button></div>').join(''):empty('No stations yet: add one above');
  if(quiet)window.scrollTo(0,y);
 }catch(e){if(!quiet)box.innerHTML=empty('Could not load');}
}
async function addStation(){
 const u=$('#ru').value.trim(),n=$('#rn').value.trim();
 if(!u){toast('Type the address of the station');$('#ru').focus();return;}
 const r=await cmd({c:'radioadd',name:n,url:u});
 if(r&&r.ok&&!r.problem){$('#ru').value='';$('#rn').value='';toast('Added to the list');refreshRadioList(true);}
}
// ---- queue
// "Save as playlist": the name is typed in the bar itself (the whole queue is saved, like on the Switch)
function showSaveForm(){
 const d=new Date(),p=n=>String(n).padStart(2,'0');
 const def='Queue '+d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())+' '+p(d.getHours())+'-'+p(d.getMinutes());
 const bar=$('#qbar');if(!bar)return;
 bar.innerHTML='<input type="text" id="plname" maxlength="48" value="'+esc(def)+'" autocomplete="off" style="flex:1;min-width:10rem;background:var(--card);border:1px solid var(--line);color:var(--fg);border-radius:10px;padding:10px 12px;font-size:1rem"><button class="btn p" data-a="saveqgo">Save</button><button class="btn" data-a="saveqno">Cancel</button>';
 const i=$('#plname');i.focus();i.select();
 i.onkeydown=e=>{if(e.key==='Enter')saveQueue();else if(e.key==='Escape')loadQueue(true);};
}
async function saveQueue(){
 const i=$('#plname');if(!i)return;
 const r=await cmd({c:'qsave',name:i.value},true);
 if(r&&r.ok)toast('Saved playlist: '+r.name+' ('+r.n+' songs)');
 loadQueue(true);
}
let flashQ=null,flashT=0;
function flashRow(){if(flashQ===null)return;const nr=V().querySelector('.row[data-q="'+flashQ+'"]');if(nr)nr.classList.add('moved');}
async function loadQueue(quiet){
 if(!quiet)V().innerHTML=empty('Loading...');
 try{
  const r=await j('/api/queue');if(tab!=='queue')return;
  const y=window.scrollY;
  V().innerHTML=(r.items.length?'<div class="bar" id="qbar" style="flex-wrap:wrap"><span style="flex:1;color:var(--dim);min-width:8rem">'+r.n+' songs in the queue</span><button class="btn" data-a="saveq">Save as playlist</button><button class="btn" data-a="clear">Clear queue</button></div>':'')
   +(r.items.map(t=>{const cur=t.i===r.now;
   return '<div class="row'+(cur?' now':'')+'" data-q="'+t.i+'" data-h="'+esc(t.h||'')+'"><span class="n">'+(cur?'&#9654;':t.i+1)+'</span><div class="txt"><b>'+esc(t.t)+'</b><small>'+esc([t.a,t.l].filter(Boolean).join(' \u00b7 '))+'</small></div>'
    +(cur?'':'<span class="mv"><button data-a="qup" title="Move up"'+(t.i===0?' disabled':'')+'>&#9650;</button><button data-a="qdown" title="Move down"'+(t.i===r.items.length-1?' disabled':'')+'>&#9660;</button></span><button data-a="qnext" title="Play next">&#10515;</button>')
    +'<button data-a="qrm" title="Remove">&#10005;</button></div>';}).join('')||empty('The queue is empty'));
  if(quiet)window.scrollTo(0,y);
  flashRow();
 }catch(e){if(!quiet)V().innerHTML=empty('Could not load');}
}
show('search');poll();
</script></body></html>)HTML";
}

} // namespace remote_page

'use strict';

/* ---------- tiny helpers ---------- */
const $  = s => document.querySelector(s);
const $$ = s => document.querySelectorAll(s);
const esc = s => String(s == null ? '' : s).replace(/[&<>"]/g, c =>
  ({ '&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;' }[c]));
const enc = encodeURIComponent;
const form = o => Object.entries(o).map(([k,v]) => enc(k)+'='+enc(v)).join('&');

/* ---------- theme ---------- */
const THEME_KEY = 'sf-theme';
function applyTheme(name){
  document.body.classList.remove('theme-day','theme-night');
  document.body.classList.add('theme-' + name);
  $('#themeIcon').innerHTML = name === 'night' ? '&#9790;' : '&#9788;';
  try { localStorage.setItem(THEME_KEY, name); } catch {}
}
(function initTheme(){
  let name = 'day';
  try { name = localStorage.getItem(THEME_KEY) || 'day'; } catch {}
  applyTheme(name);
})();
$('#themeBtn').onclick = () => {
  const cur = document.body.classList.contains('theme-night') ? 'night' : 'day';
  applyTheme(cur === 'night' ? 'day' : 'night');
};

/* ---------- tabs ---------- */
const TABS = [
  ['search',  'Search'],
  ['queue',   'Queue'],
  ['radio',   'Radio'],
  ['albums',  'Albums'],
  ['artists', 'Artists'],
  ['genres',  'Genres'],
  ['new',     'Recently added'],
  ['history', 'History'],
  ['lists',   'Playlists'],
];

/* ---------- state ---------- */
let S = {};
let tab = 'search';
let items = [];
let groups = [];
let cache = {};
let lastQ = '';
let histMost = false;
let lastTc = -1, lastQn = -1, lastQi = -1;
let artKey = null, lastLc = null;
let dragSeek = false, dragVol = false;
let flashQ = null, flashT = 0;

/* ---------- toast ---------- */
function toast(msg){
  const t = $('#toast');
  t.textContent = msg;
  t.classList.add('on');
  clearTimeout(t._t);
  t._t = setTimeout(() => t.classList.remove('on'), 2600);
}

/* ---------- net ---------- */
async function j(url, opts){
  const r = await fetch(url, opts);
  if (!r.ok) throw new Error(r.status);
  return r.json();
}
async function cmd(o, quiet){
  try{
    const r = await j('/api/cmd', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: form(o),
    });
    if (r.problem) toast(r.problem);
    else if (!quiet && r.ok === false) toast('That did not work');
    poll();
    return r;
  } catch { toast('Cannot reach the Switch'); }
}

/* ---------- formatting ---------- */
function fmt(s){ s = Math.max(0, Math.floor(s||0)); return Math.floor(s/60)+':'+String(s%60).padStart(2,'0'); }
function curPos(){
  let p = S.pos || 0;
  if (S.playing && !S.paused && !S.loading) p += (Date.now() - (S.t || Date.now()))/1000;
  return S.dur ? Math.min(p, S.dur) : p;
}
function fill(el){
  const min = +el.min || 0, max = +el.max || 1, v = +el.value;
  el.style.setProperty('--fill', ((v-min)/(max-min)*100) + '%');
}
function when(w){
  if (!w) return '';
  const d = Math.floor((Date.now()/1000 - w)/86400);
  return d <= 0 ? 'today' : d === 1 ? 'yesterday' : d + ' days ago';
}

/* ---------- icons ---------- */
function modeIcon(mode){
  const m = (mode || '').toLowerCase();
  if (m.includes('shuffle')) return `<svg viewBox="0 0 24 24"><path d="M16 3h5v5M4 20L21 3M21 16v5h-5M15 15l6 6M4 4l5 5"/></svg>`;
  if (m.includes('once') || m.includes('1')) return `<svg viewBox="0 0 24 24"><path d="M17 2l4 4-4 4"/><path d="M3 11v-1a4 4 0 0 1 4-4h14"/><path d="M7 22l-4-4 4-4"/><path d="M21 13v1a4 4 0 0 1-4 4H3"/><text x="12" y="16" font-size="10" font-family="sans-serif" font-weight="bold" text-anchor="middle" stroke="none" fill="currentColor">1</text></svg>`;
  return `<svg viewBox="0 0 24 24"><path d="M17 2l4 4-4 4"/><path d="M3 11v-1a4 4 0 0 1 4-4h14"/><path d="M7 22l-4-4 4-4"/><path d="M21 13v1a4 4 0 0 1-4 4H3"/></svg>`;
}

/* ---------- poll + draw ---------- */
async function poll(){
  try{
    S = await j('/api/state');
    S.t = Date.now();
    $('#off').style.display = 'none';
    const pill = $('#netpill');
    pill.textContent = 'online'; pill.className = 'pill ok';
    draw();
  } catch {
    $('#off').style.display = 'block';
    const pill = $('#netpill');
    pill.textContent = 'offline'; pill.className = 'pill bad';
  }
}

function draw(){
  const has = !!S.has;
  const run = S.playing && !S.paused;
  const title = has ? (S.title || 'Unknown') : 'Nothing playing';
  const sub   = has ? (S.loading ? 'Loading…' : (S.sub || '\u00A0')) : '\u00A0';

  $('#nowTitle').textContent = title;
  $('#nowSub').textContent   = sub;
  $('#sheetTitle').textContent = title;
  $('#sheetSub').textContent   = sub;

  $('#nowToggle').innerHTML = run ? '&#9208;' : '&#9654;';
  $('#pp').innerHTML        = run ? '&#9208;' : '&#9654;';
  $('#spp').innerHTML       = run ? '&#9208;' : '&#9654;';
  
  // Set the mode icons
  const mIco = modeIcon(S.mode);
  $('#mode').innerHTML  = mIco;
  $('#smode').innerHTML = mIco;
  
  // Set the mode tooltip (title attribute) so hovering shows the text
  $('#mode').title  = S.mode || 'Mode';
  $('#smode').title = S.mode || 'Mode';

  const p = curPos(), d = S.dur || 0;
  if (!dragSeek){
    $('#seek').max = Math.max(1, Math.floor(d));
    $('#seek').value = Math.floor(p);
    fill($('#seek'));
    $('#nowPos').textContent = fmt(p);
    $('#nowDur').textContent = d ? fmt(d) : (S.radio ? 'LIVE' : '-:--');
    $('#sseek').max = Math.max(1, Math.floor(d));
    $('#sseek').value = Math.floor(p);
    fill($('#sseek'));
    $('#st0').textContent = fmt(p);
    $('#st1').textContent = d ? fmt(d) : (S.radio ? 'LIVE' : '-:--');
  }
  if (!dragVol){
    $('#vol').value = S.vol;
    $('#volv').textContent = S.vol;
    fill($('#vol'));
    $('#svol').value = S.vol;
    $('#svolv').textContent = S.vol;
    fill($('#svol'));
  }

  // A station cannot be seeked and cannot be loved.
  $('#seek').disabled = !S.canSeek || !!S.radio;
  $('#sseek').disabled = !S.canSeek || !!S.radio;
  $('#love').style.display   = (S.lfm && has && !S.radio) ? 'inline-flex' : 'none';
  $('#slove').style.display  = (S.lfm && has && !S.radio) ? 'inline-flex' : 'none';

  if (lastLc !== null && S.lc !== lastLc && S.lm){ toast(S.lm); loveDone(S.lm); }
  lastLc = S.lc;

  const key = has ? S.tc + '|' + title : '-';
  if (key !== artKey){ artKey = key; loadArt(); }

  if (tab === 'queue' && (S.tc !== lastTc || S.qn !== lastQn || S.qi !== lastQi)) loadQueue(true);
  if (tab === 'radio' && (S.tc !== lastTc || S.qi !== lastQi)) refreshRadioList(true);
  lastTc = S.tc; lastQn = S.qn; lastQi = S.qi;
}

function loadArt(){
  const a = $('#nowArt'), b = $('#sheetArt');
  const ai = $('#nowImg'), bi = $('#sheetImg');
  a.classList.add('noart'); b.classList.add('noart');
  if (!S.has) return;
  const ok = () => { a.classList.remove('noart'); b.classList.remove('noart'); };
  const no = () => { a.classList.add('noart');    b.classList.add('noart');    };
  ai.onload = ok; ai.onerror = no;
  bi.onload = ok; bi.onerror = no;
  const src = '/api/art?tc=' + S.tc;
  ai.src = src; bi.src = src;
}

/* ---------- sheet open/close ---------- */
function openSheet(){ 
  $('#sheet').classList.add('open');  
  $('#sheet').setAttribute('aria-hidden','false'); 
  document.body.classList.add('no-scroll'); 
}
function closeSheet(){ 
  $('#sheet').classList.remove('open'); 
  $('#sheet').setAttribute('aria-hidden','true'); 
  document.body.classList.remove('no-scroll'); 
}
$('#nowOpen').onclick = openSheet;
$('#sheetClose').onclick = closeSheet;

/* ---------- transport ---------- */
$('#prev').onclick = () => cmd({ c:'prev' });
$('#next').onclick = () => cmd({ c:'next' });
$('#pp').onclick   = () => cmd({ c:'toggle' });
$('#mode').onclick = () => cmd({ c:'mode' });
$('#sprev').onclick = () => cmd({ c:'prev' });
$('#snext').onclick = () => cmd({ c:'next' });
$('#spp').onclick   = () => cmd({ c:'toggle' });
$('#smode').onclick = () => cmd({ c:'mode' });
$('#sheetInfo').onclick = openBig;

$('#seek').addEventListener('input', e => { dragSeek = true; $('#nowPos').textContent = fmt(e.target.value); fill(e.target); });
$('#seek').addEventListener('change', e => { cmd({ c:'seek', v:e.target.value }, true); setTimeout(()=>dragSeek=false, 400); });
$('#sseek').addEventListener('input', e => { dragSeek = true; $('#st0').textContent = fmt(e.target.value); fill(e.target); });
$('#sseek').addEventListener('change', e => { cmd({ c:'seek', v:e.target.value }, true); setTimeout(()=>dragSeek=false, 400); });
$('#vol').addEventListener('input', e => { dragVol = true; $('#volv').textContent = e.target.value; fill(e.target); });
$('#vol').addEventListener('change', e => { cmd({ c:'volume', v:e.target.value }, true); setTimeout(()=>dragVol=false, 400); });
$('#svol').addEventListener('input', e => { dragVol = true; $('#svolv').textContent = e.target.value; fill(e.target); });
$('#svol').addEventListener('change', e => { cmd({ c:'volume', v:e.target.value }, true); setTimeout(()=>dragVol=false, 400); });

/* ---------- love ---------- */
async function love(btn){
  if (btn && btn.disabled) return;
  const old = btn ? btn.innerHTML : '';
  if (btn){ btn.disabled = true; btn.innerHTML = '&#9829; sending…'; }
  const o = { c:'love' };
  if (btn && btn.dataset.tc) o.tc = btn.dataset.tc;
  const r = await cmd(o, true);
  if (!r || !r.ok || r.problem){ if (btn){ btn.disabled = false; btn.innerHTML = old; } return; }
  toast('Sending to Last.fm…');
}
function loveDone(m){
  const ok = m.indexOf('Loved on Last.fm') === 0;
  $$('.lovebtn').forEach(b => {
    b.disabled = ok;
    b.innerHTML = ok ? '&#9829; Loved' : '&#9825; Try again';
  });
}
$('#love').onclick  = () => love(null);
$('#slove').onclick = () => love(null);
document.addEventListener('click', e => { const b = e.target.closest('[data-love]'); if (b) love(b); });

/* ---------- details overlay ---------- */
async function openBig(){
  if (!S.has) return;
  const noart = $('#sheetArt').classList.contains('noart');
  $('#bigimg').style.display = noart ? 'none' : 'block';
  $('#bigph').style.display  = noart ? 'block' : 'none';
  if (!noart) $('#bigimg').src = $('#sheetImg').src;
  $('#bigtxt').innerHTML = '<div class="empty">Loading…</div>';
  $('#big').classList.add('open');
  $('#big').scrollTop = 0;
  document.body.classList.add('no-scroll');
  try{
    const r = await j('/api/info');
    const kv = l => l.length
      ? '<div class="kv">' + l.map(p => '<span>'+esc(p[0])+'</span><span>'+esc(p[1])+'</span>').join('') + '</div>'
      : '';
    $('#bigtxt').innerHTML =
      '<div class="hd"><b>'+esc(r.title||S.title)+'</b>' +
      (r.artist?'<b class="ar" style="font-size:1rem">'+esc(r.artist)+'</b>':'') +
      (r.album?'<b class="al" style="font-size:1rem;font-weight:400">'+esc(r.album)+'</b>':'') + '</div>' +
      (S.lfm && !S.radio ? '<button class="btn p lovebtn" data-love="1" data-tc="'+S.tc+'">&#9829; Love on Last.fm</button>' : '') +
      '<h3>Tags</h3>' + (r.tags.length ? kv(r.tags) : '<div style="color:var(--dim)">No tags in this file</div>') +
      '<h3>File</h3>' + kv(r.file) + '<div class="pth">'+esc(r.path)+'</div>';
  } catch { $('#bigtxt').innerHTML = empty('Could not load the details'); }
}
function closeBig(){
  $('#big').classList.remove('open');
  document.body.classList.remove('no-scroll');
}
$('#bigx').onclick = closeBig;
$('#big').onclick  = e => { if (e.target.id === 'big') closeBig(); };

/* ---------- shared view helpers ---------- */
const V = () => $('#view');
function empty(m){ return '<div class="empty">'+esc(m)+'</div>'; }

function trackRows(list, opts = {}){
  items = list;
  const withN = !!opts.withN;
  const movable = !!opts.movable;
  return '<div class="list">' + list.map((t, i) => {
    const cur = movable ? (t.i === opts.now) : false;
    const num = movable ? (cur ? '\u25B6' : (t.i + 1)) : (i + 1);
    const dataIdx = movable ? `data-q="${t.i}" data-h="${esc(t.h||'')}"` : `data-i="${i}"`;
    const extra = movable
      ? (cur ? '' : `
          <span class="mv">
            <button data-a="qup" title="Move up">&#9650;</button>
            <button data-a="qdown" title="Move down">&#9660;</button>
          </span>
          <button data-a="qnext" title="Play next">&#10515;</button>`)
      : `<button data-a="next" title="Play next">&#10515;</button>
         <button data-a="add"  title="Add to queue">+</button>`;
    const remove = movable ? `<button data-a="qrm" title="Remove">&#10005;</button>` : '';
    const sub = [t.a, t.l].filter(Boolean).join(' \u00B7 ') +
      (t.w ? ' \u00B7 ' + ((withN && t.n) ? t.n + ' plays \u00B7 last ' : 'added ') + when(t.w) : '');
    return `<div class="row${cur?' now':''}" ${dataIdx}>
      <div class="lead">${num}</div>
      <div class="txt"><b>${esc(t.t)}</b><small>${esc(sub)}</small></div>
      <div class="actions">${extra}${remove}</div>
    </div>`;
  }).join('') + '</div>';
}

function groupRows(gs, kind){
  groups = gs;
  return '<div class="list">' + gs.map((g, i) => {
    const sub = (g.s && kind === 'albums' ? g.s + ' \u00B7 ' : '') + (g.c ? g.c + ' songs' : '');
    return `<div class="row" data-g="${i}" data-k="${kind}">
      <div class="lead">${kind==='artists'?'\u266A':kind==='lists'?'\u2630':'\u25A6'}</div>
      <div class="txt"><b>${esc(g.n)}</b><small>${esc(sub)}</small></div>
    </div>`;
  }).join('') + '</div>';
}

function playBar(){
  return '<div class="bar"><button class="btn p" data-a="playall">Play all</button>' +
         '<button class="btn" data-a="addall">Add all</button></div>';
}

/* ---------- tabs ---------- */
$('#tabs').innerHTML = TABS.map(([k,l]) => `<button role="tab" data-t="${k}">${l}</button>`).join('');
$('#tabs').onclick = e => { const b = e.target.closest('button'); if (b) show(b.dataset.t); };

function show(t){
  tab = t;
  $$('#tabs button').forEach(b => b.classList.toggle('on', b.dataset.t === t));
  window.scrollTo(0, 0);
  if (t === 'search')        viewSearch();
  else if (t === 'queue')    loadQueue();
  else if (t === 'radio')    loadRadio();
  else if (t === 'albums' || t === 'artists' || t === 'genres') loadGroups(t);
  else if (t === 'new')      loadItems('/api/recent', 'Nothing in the library yet');
  else if (t === 'history')  viewHistory();
  else if (t === 'lists')    loadPlaylists();
}

/* ---------- click routing ---------- */
V().onclick = async e => {
  const btn = e.target.closest('button[data-a]');
  const row = e.target.closest('.row');
  const a = btn ? btn.dataset.a : null;

  if (a === 'playall') return playList(0);
  if (a === 'addall')  return addList(items, false);
  if (a === 'back')    return show(tab);
  if (a === 'clear')   { await cmd({ c:'qclear' }); return loadQueue(true); }
  if (a === 'saveq')   return showSaveForm();
  if (a === 'saveqgo') return saveQueue();
  if (a === 'saveqno') return loadQueue(true);
  if (a === 'recent' || a === 'most'){ histMost = a === 'most'; return viewHistory(); }
  if (a === 'radd')    return addStation();

  if (!row) return;

  // radio
  if (row.dataset.s !== undefined){
    const i = +row.dataset.s, u = row.dataset.u, nm = row.dataset.nm;
    if (a === 'rrm'){
      if (!confirm('Remove "' + nm + '" from the list?')) return;
      await cmd({ c:'radioremove', v:i, u });
      return refreshRadioList(true);
    }
    if (a === 'rname'){
      const n = prompt('Station name', nm);
      if (n === null) return;
      await cmd({ c:'radiorename', v:i, u, name:n });
      return refreshRadioList(true);
    }
    const r = await cmd({ c:'radioplay', v:i, u });
    if (r && r.ok && !r.problem) toast('Playing ' + nm);
    return refreshRadioList(true);
  }

  // queue
  if (row.dataset.q !== undefined){
    const q = +row.dataset.q;
    if (a === 'qnext'){ await cmd({ c:'qnext', v:q }); toast('Plays next'); return loadQueue(true); }
    if (a === 'qrm')  { await cmd({ c:'qremove', v:q }); return loadQueue(true); }
    if (a === 'qup' || a === 'qdown'){
      if (btn.disabled) return;
      const to = a === 'qup' ? q-1 : q+1, top = row.getBoundingClientRect().top;
      const r = await cmd({ c:'qmove', v:q, to, h: row.dataset.h || '' }, true);
      await loadQueue(true);
      const nr = V().querySelector('.row[data-q="'+to+'"]');
      if (nr && r && r.ok){
        window.scrollBy(0, nr.getBoundingClientRect().top - top);
        flashQ = to;
        clearTimeout(flashT);
        flashT = setTimeout(() => {
          flashQ = null;
          const m = V().querySelector('.row.moved');
          if (m) m.classList.remove('moved');
        }, 900);
        flashRow();
      }
      return;
    }
    return cmd({ c:'qjump', v:q });
  }

  // groups
  if (row.dataset.g !== undefined){
    const g = groups[+row.dataset.g], k = row.dataset.k;
    if (k === 'lists') return openList(g);
    return openGroup(k, g);
  }

  // track
  if (row.dataset.i !== undefined){
    const i = +row.dataset.i;
    if (a === 'next') return addList([items[i]], true);
    if (a === 'add')  return addList([items[i]], false);
    return playList(i);
  }
};

async function playList(i){
  const r = await cmd({ c:'playtracks', paths: items.map(t=>t.p).join('\n'), start: i });
  if (r && r.ok && !r.problem) toast('Playing');
}
async function addList(list, next){
  if (!list.length) return;
  const r = await cmd({ c:'enqueue', paths: list.map(t=>t.p).join('\n'), next: next?1:0 }, true);
  if (r && r.ok && !r.problem)
    toast(next ? 'Plays next' : (r.added > 1 ? 'Added ' + r.added + ' songs' : 'Added to queue'));
}

/* ---------- items / search / groups / playlists ---------- */
async function loadItems(url, emptyMsg){
  V().innerHTML = empty('Loading…');
  try{
    const r = await j(url);
    V().innerHTML = r.items.length ? playBar() + trackRows(r.items) : empty(emptyMsg);
  } catch { V().innerHTML = empty('Could not load'); }
}

function viewSearch(){
  V().innerHTML =
    '<div class="bar"><input type="search" id="q" placeholder="Search songs, albums, artists" autocomplete="off" value="'+esc(lastQ)+'"></div>' +
    '<div id="res"></div>';
  const q = $('#q'); let t = 0;
  q.oninput = () => { clearTimeout(t); t = setTimeout(() => doSearch(q.value), 300); };
  if (lastQ) doSearch(lastQ);
}
async function doSearch(q){
  lastQ = q;
  q = q.trim();
  const res = $('#res'); if (!res) return;
  if (!q){ res.innerHTML = ''; return; }
  try{
    const r = await j('/api/search?q=' + enc(q));
    if (q !== lastQ.trim()) return;
    let h = '';
    if (r.albums.length){ groups = r.albums; h += '<h3>Albums</h3>' + groupRows(r.albums, 'albums'); }
    const albumsG = r.albums;
    if (r.artists.length){
      h += '<h3>Artists</h3>' + r.artists.map((g,i) =>
        '<div class="row" data-g="'+(albumsG.length+i)+'" data-k="artists"><div class="txt"><b>'+esc(g.n)+'</b><small>'+g.c+' songs</small></div></div>').join('');
      groups = albumsG.concat(r.artists);
    }
    if (r.songs.length){
      const keep = groups;
      h += '<h3>Songs</h3>' + trackRows(r.songs);
      groups = keep;
    }
    res.innerHTML = h || empty('Nothing found');
  } catch { res.innerHTML = empty('Search failed'); }
}

async function loadGroups(kind){
  V().innerHTML = empty('Loading…');
  try{
    if (!cache[kind]) cache[kind] = (await j('/api/list?kind=' + kind)).groups;
    drawGroups(kind);
  } catch { V().innerHTML = empty('Could not load'); }
}
function drawGroups(kind){
  const all = cache[kind];
  V().innerHTML = '<div class="bar"><input type="text" id="flt" placeholder="Filter" autocomplete="off"></div><div id="gl"></div>';
  const draw = f => {
    const fl = f.trim().toLowerCase();
    const gs = all.filter(g => !fl || (g.n + ' ' + (g.s || '')).toLowerCase().includes(fl));
    $('#gl').innerHTML = gs.length
      ? groupRows(gs.slice(0, 400), kind) + (gs.length > 400 ? empty('Type to narrow down ('+gs.length+' matches)') : '')
      : empty('Nothing here');
  };
  $('#flt').oninput = e => draw(e.target.value);
  draw('');
}
async function openGroup(kind, g){
  V().innerHTML = empty('Loading…');
  try{
    const r = await j('/api/group?kind=' + kind + '&name=' + enc(g.n) + '&sub=' + enc(g.s || ''));
    V().innerHTML =
      '<div class="bar"><button class="btn" data-a="back">&#8249; Back</button>' +
      '<b style="flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">'+esc(g.n)+'</b></div>' +
      playBar() + trackRows(r.items);
  } catch { V().innerHTML = empty('Could not load'); }
}

async function loadPlaylists(){
  V().innerHTML = empty('Loading…');
  try{
    const r = await j('/api/playlists');
    V().innerHTML = r.groups.length ? groupRows(r.groups, 'lists') : empty('No playlists yet');
  } catch { V().innerHTML = empty('Could not load'); }
}
async function openList(g){
  V().innerHTML = empty('Loading…');
  try{
    const r = await j('/api/playlist?path=' + enc(g.s));
    V().innerHTML =
      '<div class="bar"><button class="btn" data-a="back">&#8249; Back</button><b style="flex:1">'+esc(g.n)+'</b></div>' +
      (r.items.length ? playBar() + trackRows(r.items) : empty('Empty playlist'));
  } catch { V().innerHTML = empty('Could not load'); }
}

/* ---------- history ---------- */
function viewHistory(){
  V().innerHTML =
    '<div class="chips">' +
    `<button class="chip${histMost?'':' on'}" data-a="recent">Recently played</button>` +
    `<button class="chip${histMost?' on':''}" data-a="most">Most played</button>` +
    '</div><div id="hl"></div>';
  j('/api/history?most=' + (histMost ? 1 : 0))
    .then(r => {
      $('#hl').innerHTML = r.items.length
        ? playBar() + trackRows(r.items, { withN: true })
        : empty('Nothing played yet');
    })
    .catch(() => { $('#hl').innerHTML = empty('Could not load'); });
}

/* ---------- radio ---------- */
function hostOf(u){ try { return new URL(u).host; } catch { return u; } }

function loadRadio(){
  V().innerHTML =
    '<div class="bar rform">' +
      '<input type="text" id="rn" placeholder="Name (optional)" maxlength="60" autocomplete="off">' +
      '<input type="text" id="ru" placeholder="Address: a stream, or a .pls / .m3u" ' +
        'inputmode="url" autocapitalize="off" autocorrect="off" spellcheck="false" autocomplete="off">' +
      '<button class="btn p" data-a="radd">Add</button>' +
    '</div>' +
    '<div id="rl"></div>';
  refreshRadioList(false);
}
async function refreshRadioList(quiet){
  const box = $('#rl'); if (!box) return;
  const y = window.scrollY;
  if (!quiet) box.innerHTML = empty('Loading…');
  try{
    const r = await j('/api/radio');
    if (!document.contains(box)) return;
    box.innerHTML = r.items.length
      ? '<div class="list">' + r.items.map(s => `
          <div class="row${s.p?' now':''}" data-s="${s.i}" data-u="${esc(s.u)}" data-nm="${esc(s.n)}">
            <div class="lead">${s.p ? '\u25B6' : s.i+1}</div>
            <div class="txt"><b>${esc(s.n)}</b><small>${esc(hostOf(s.u))}</small></div>
            <div class="actions">
              <button data-a="rname" title="Rename">&#9998;</button>
              <button data-a="rrm"   title="Remove">&#10005;</button>
            </div>
          </div>`).join('') + '</div>'
      : empty('No stations yet: add one above');
    if (quiet) window.scrollTo(0, y);
  } catch { if (!quiet) box.innerHTML = empty('Could not load'); }
}
async function addStation(){
  const u = $('#ru').value.trim(), n = $('#rn').value.trim();
  if (!u){ toast('Type the address of the station'); $('#ru').focus(); return; }
  const r = await cmd({ c:'radioadd', name:n, url:u });
  if (r && r.ok && !r.problem){
    $('#ru').value = ''; $('#rn').value = '';
    toast('Added to the list');
    refreshRadioList(true);
  }
}

/* ---------- queue ---------- */
function showSaveForm(){
  const d = new Date(), p = n => String(n).padStart(2, '0');
  const def = 'Queue ' + d.getFullYear() + '-' + p(d.getMonth()+1) + '-' + p(d.getDate()) +
              ' ' + p(d.getHours()) + '-' + p(d.getMinutes());
  const bar = $('#qbar'); if (!bar) return;
  bar.innerHTML =
    `<input type="text" id="plname" maxlength="48" value="${esc(def)}" autocomplete="off">` +
    `<button class="btn p" data-a="saveqgo">Save</button>` +
    `<button class="btn" data-a="saveqno">Cancel</button>`;
  const i = $('#plname');
  i.focus(); i.select();
  i.onkeydown = e => { if (e.key === 'Enter') saveQueue(); else if (e.key === 'Escape') loadQueue(true); };
}
async function saveQueue(){
  const i = $('#plname'); if (!i) return;
  const r = await cmd({ c:'qsave', name: i.value }, true);
  if (r && r.ok) toast('Saved: ' + r.name + ' (' + r.n + ' songs)');
  loadQueue(true);
}
function flashRow(){
  if (flashQ === null) return;
  const nr = V().querySelector('.row[data-q="'+flashQ+'"]');
  if (nr) nr.classList.add('moved');
}
async function loadQueue(quiet){
  if (!quiet) V().innerHTML = empty('Loading…');
  try{
    const r = await j('/api/queue');
    if (tab !== 'queue') return;
    const y = window.scrollY;
    const header = r.items.length
      ? `<div class="bar" id="qbar" style="flex-wrap:wrap">
           <span style="flex:1;color:var(--dim);min-width:8rem">${r.n} songs in the queue</span>
           <button class="btn" data-a="saveq">Save as playlist</button>
           <button class="btn" data-a="clear">Clear queue</button>
         </div>`
      : '';
    V().innerHTML = header + (r.items.length ? trackRows(r.items, { movable: true, now: r.now }) : empty('The queue is empty'));
    if (quiet) window.scrollTo(0, y);
    flashRow();
  } catch { if (!quiet) V().innerHTML = empty('Could not load'); }
}

/* ---------- boot ---------- */
setInterval(() => {         // smooth local progress between polls
  if (!dragSeek && S.has){
    const p = curPos(), d = S.dur || 0;
    if ($('#sheet').classList.contains('open') && !S.radio){
      $('#sseek').value = Math.floor(p);
      fill($('#sseek'));
      $('#st0').textContent = fmt(p);
    }
  }
}, 250);
setInterval(poll, 1000);
show('search');
poll();
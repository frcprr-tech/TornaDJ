// TornaDJ — página del control remoto (se sirve tal cual al celular)
// SPDX-License-Identifier: AGPL-3.0-or-later
namespace torna
{
extern const char* remotePageHtml;
const char* remotePageHtml = R"HTML(<!DOCTYPE html>
<html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>TornaDJ · Control remoto</title>
<style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:#131417;color:#dde1e6;font-family:system-ui,sans-serif}
header{padding:14px 16px;background:#0c0d0f;border-bottom:1px solid #34383f;display:flex;justify-content:space-between;align-items:center}
h1{font-size:18px;margin:0}h1 b{color:#e14b52}
.now{padding:16px}.t{font-size:20px;font-weight:700}.a{color:#8b929c}.n{color:#8b929c;font-size:13px;margin-top:6px}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:10px;padding:0 16px 12px}
button{background:#26292e;color:#dde1e6;border:1px solid #34383f;border-radius:12px;font-size:17px;padding:18px 8px;font-weight:600}
button.on{background:#1f6b45;border-color:#3ddc84}button.big{grid-column:1/3;font-size:22px;padding:22px}
button.rec.on{background:#7a1f1f;border-color:#ff3b3b}
.row{padding:6px 16px 14px}.row label{display:block;color:#8b929c;font-size:13px;margin-bottom:6px}
input[type=range]{width:100%;height:36px}
h2{font-size:13px;color:#8b929c;padding:8px 16px 0;margin:0;text-transform:uppercase;letter-spacing:.06em}
.pads{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;padding:8px 16px 14px}.pads button{font-size:13px;padding:14px 2px}
#pin{position:fixed;inset:0;background:#131417;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:16px}
#pin input{font-size:36px;width:180px;text-align:center;letter-spacing:10px;background:#0f1012;color:#fff;border:1px solid #34383f;border-radius:12px;padding:12px}
.err{color:#ff5a5a;min-height:20px}
.it{display:flex;gap:8px;align-items:center;padding:10px;border:1px solid #34383f;border-radius:12px;margin:6px 0;background:#1b1d21}
.it .x{flex:1;min-width:0}.it b{display:block;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.it small{color:#8b929c}
.it button{padding:10px 10px;font-size:14px}.lic{font-size:11px;color:#ffc857}
.up{padding:0 16px 14px}.up div{padding:9px 10px;border-bottom:1px solid #26292e;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.up div:first-child{color:#3ddc84;font-weight:600}
/* tableta (o celular de lado): dos columnas, los controles a la izquierda y la cola y la búsqueda a la derecha */
@media (min-width:760px){
 #main{display:grid;grid-template-columns:minmax(360px,1fr) minmax(320px,1fr);gap:8px;align-items:start}
 .t{font-size:26px}button{font-size:19px;padding:22px 10px}button.big{font-size:26px;padding:28px}
 .pads button{font-size:15px;padding:18px 4px}input[type=range]{height:44px}
 #col2{border-left:1px solid #26292e;min-height:calc(100vh - 60px)}
}
#vc{display:block;width:100%;margin-top:10px;padding:12px;font-size:16px}
#cv{position:fixed;inset:0;background:#131417;display:none;flex-direction:column;z-index:5}
#cv header{position:sticky;top:0}#cv header button{padding:8px 14px;font-size:15px}
#cvl{overflow-y:auto;flex:1;padding:6px 16px 24px}
.q{display:flex;gap:10px;align-items:baseline;padding:11px 4px;border-bottom:1px solid #26292e}
.q .nn{color:#8b929c;min-width:26px;text-align:right;font-size:13px}.q .x{flex:1;min-width:0}
.q b{display:block;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-weight:600}.q small{color:#8b929c}
.q .h{color:#8b929c;font-size:13px;white-space:nowrap}
.q{align-items:center}.q .hd{touch-action:none;color:#8b929c;font-size:20px;padding:6px 8px;cursor:grab;user-select:none}
.q.drag{opacity:.45}.q.antes{box-shadow:0 -3px 0 #3ddc84}#cvl.fin .q:last-child{box-shadow:0 3px 0 #3ddc84}
.acc{display:grid;grid-template-columns:repeat(5,1fr);gap:6px;padding:4px 0 12px;border-bottom:1px solid #26292e}
.acc button{font-size:13px;padding:12px 2px;border-radius:10px}.acc button:disabled{opacity:.35}.acc .del{color:#ff8a8a}
#cvh{padding:2px 16px 0;color:#8b929c;font-size:12px}
.q.ya{background:#16301f;border-radius:10px}.q.ya b{color:#3ddc84}.q.sk b{color:#8b929c;text-decoration:line-through}
.sx{position:relative;width:100%}.sx input{padding-right:46px}.sx .x{position:absolute;right:7px;top:50%;transform:translateY(-50%);width:32px;height:32px;padding:0;border-radius:50%;background:#2a2f3a;color:#eef1f6;border:0;font-size:15px;line-height:32px;display:none}.sx input:not(:placeholder-shown)+.x{display:block}
</style></head><body>
<div id="pin"><h1>TORNA<b>DJ</b> · control remoto</h1><div>Escribe el PIN que aparece en TornaDJ</div>
<input id="p" inputmode="numeric" maxlength="4" autofocus><button onclick="entrar()">Entrar</button><div class="err" id="perr"></div></div>
<header><h1>TORNA<b>DJ</b></h1><span id="bpm" class="a"></span></header>
<div id="main"><div id="col1">
<div class="now"><div class="t" id="t">—</div><div class="a" id="ar"></div><div class="n" id="nx"></div><div class="n" id="cola"></div><div class="n" id="aviso" style="color:#ffb347;font-weight:600"></div>
<button id="vc" onclick="verCola(true)">📋 Ver la cola del automix</button></div>
<div class="grid">
<button class="big" id="bp" onclick="cmd('play')">⏯ Pausa / sigue</button>
<button onclick="cmd('siguiente')">⏭ Siguiente</button><button id="am" onclick="cmd('automix',am?'0':'1')">Automix</button>
<button id="mic" onclick="cmd('mic',mic?'0':'1')">🎤 Micrófono</button><button id="rec" class="rec" onclick="cmd('grabar',rec?'0':'1')">● Grabar</button>
<button onclick="cmd('energia','-1')">▼ Más suave</button><button onclick="cmd('energia','1')">▲ Más energía</button>
</div>
<div class="row"><label>Volumen general</label><input type="range" id="vol" min="0" max="150" oninput="cmdLater('volumen',this.value)"></div>
<div class="row"><label>Crossfader</label><input type="range" id="xf" min="0" max="100" oninput="cmdLater('crossfader',this.value)"></div>
<h2>Jingles</h2><div class="pads" id="jg"></div><h2>Sonidos</h2><div class="pads" id="pd"></div>
</div><div id="col2">
<h2>Lo que viene en el automix</h2><div class="up" id="up"></div>
<h2>Agregar al automix</h2>
<div class="row"><div class="sx"><input id="q" placeholder="Busca canción o artista…" autocomplete="off" style="width:100%;padding:13px;border-radius:12px;border:1px solid #34383f;background:#0f1012;color:#fff;font-size:16px"><button class="x" type="button" aria-label="Borrar la búsqueda" onclick="const i=this.previousElementSibling;i.value='';i.dispatchEvent(new Event('input'));i.focus()">✕</button></div>
<label style="margin-top:8px"><input type="checkbox" id="lib"> También en música libre (Jamendo, ccMixter, Internet Archive)</label></div>
<div id="res" style="padding:0 16px"></div>
</div></div>
<div id="cv"><header><h1>Cola del <b>automix</b></h1><button onclick="verCola(false)">✕ Cerrar</button></header>
<div class="n" id="cvr" style="padding:10px 16px 0"></div><div id="cvh">Toca una canción para sonarla ya, ponerla a continuación, subirla, bajarla o quitarla. Arrastra ☰ para cambiarla de sitio.</div><div id="cvl"></div></div>
<script>
let pin=new URLSearchParams(location.search).get('pin')||localStorage.getItem('tornadj-pin')||'',am=false,mic=false,rec=false,touching=0,timer=null;
function api(a,q){return fetch('/api/dj/'+a+'?pin='+pin+(q||'')).then(r=>r.json())}
function entrar(){pin=document.getElementById('p').value;api('estado').then(s=>{if(s.error){document.getElementById('perr').textContent=s.error=='pin'?'PIN incorrecto':'Demasiados intentos: espera '+s.espera+' s';return}
localStorage.setItem('tornadj-pin',pin);document.getElementById('pin').style.display='none';pinta(s)})}
function cmd(c,a){api(c,'&a='+encodeURIComponent(a||'')).then(r=>{if(r.error=='pin'){document.getElementById('pin').style.display='flex'}setTimeout(est,250)})}
function cmdLater(c,a){touching=Date.now();clearTimeout(timer);timer=setTimeout(()=>cmd(c,a),120)}
function boton(cont,lista,c){const el=document.getElementById(cont);const key=lista.join('|');if(el.dataset.k==key)return;el.dataset.k=key;el.innerHTML='';
lista.forEach((n,i)=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>cmd(c,i);el.appendChild(b)})}
function pinta(s){ultimo=s;if(colaAbierta)pintaCola(s);
document.getElementById('vc').textContent='📋 Ver la cola del automix'+((s.colaLista||[]).length?' ('+(s.cola||0)+')':'');document.getElementById('t').textContent=s.suena||'Nada sonando';document.getElementById('ar').textContent=s.artista||'';
document.getElementById('nx').textContent=(s.quedan>0?'Quedan '+Math.floor(s.quedan/60)+':'+String(s.quedan%60).padStart(2,'0')+' · ':'')+(s.luego?'Luego: '+s.luego:'');
document.getElementById('bpm').textContent=s.bpm>0?s.bpm.toFixed(1)+' BPM':'';
{const h=Math.floor((s.colaSeg||0)/3600),m=Math.floor(((s.colaSeg||0)%3600)/60);document.getElementById('cola').textContent=s.automix||s.cola>0?'Cola: '+s.cola+(s.cola==1?' canción · ':' canciones · ')+(h>0?h+' h ':'')+m+' min'+(s.colaFin?' · termina hacia las '+s.colaFin:''):'';
document.getElementById('aviso').textContent=s.aviso||''}
am=s.automix;mic=s.mic;rec=s.grabando;document.getElementById('am').classList.toggle('on',am);document.getElementById('mic').classList.toggle('on',mic);
document.getElementById('rec').classList.toggle('on',rec);document.getElementById('bp').classList.toggle('on',s.sonando);
if(Date.now()-touching>1500){document.getElementById('vol').value=Math.round(s.master*100);document.getElementById('xf').value=Math.round(s.crossfader*100)}
boton('jg',s.jingles||[],'jingle');boton('pd',s.pads||[],'pad');
{const u=document.getElementById('up');const l=s.proximas||[];const k=l.join('|');if(u.dataset.k!=k){u.dataset.k=k;u.innerHTML=l.length?l.map(x=>'<div>'+esc(x)+'</div>').join(''):'<small style="color:#8b929c">La cola está vacía</small>'}}}
let ultimo=null,colaAbierta=false;
const mmss=d=>d>0?Math.floor(d/60)+':'+String(d%60).padStart(2,'0'):'';
function verCola(si){colaAbierta=si;document.getElementById('cv').style.display=si?'flex':'none';if(si&&ultimo)pintaCola(ultimo)}
let abierta=null,arr=null;
function pintaCola(s){const l=s.colaLista||[];const el=document.getElementById('cvl');
{const h=Math.floor((s.colaSeg||0)/3600),m=Math.floor(((s.colaSeg||0)%3600)/60);
document.getElementById('cvr').textContent=(s.cola||0)+(s.cola==1?' canción por sonar':' canciones por sonar')+' · '+(h>0?h+' h ':'')+m+' min'+(s.colaFin?' · termina hacia las '+s.colaFin:'')+(s.colaSonadas>0?' · ya sonaron '+s.colaSonadas:'')+(s.automix?'':' · el automix está apagado')}
if(arr)return;   // mientras se arrastra no se redibuja
const k=JSON.stringify(l)+'|'+abierta;if(el.dataset.k==k)return;el.dataset.k=k;
pend=l.filter(q=>!q.suena);let n=0;
el.innerHTML=l.length?l.map(q=>{const p=q.suena?-1:pend.indexOf(q);const num=q.suena?'▶':(q.salta?'':++n);
const info=q.suena?'Suena ahora':q.salta?'Se saltará':(q.h?'Hacia las '+q.h:'');const ab=!q.suena&&abierta==q.i+':'+q.k;
return '<div class="q'+(q.suena?' ya':'')+(q.salta?' sk':'')+'"'+(q.suena?'':' data-p="'+p+'"')+'>'+(q.suena?'':'<span class="hd" data-p="'+p+'">☰</span>')+'<span class="nn">'+num+'</span><div class="x"'+(q.suena?'':' onclick="toca('+p+')"')+'><b>'+esc(q.t)+'</b><small>'+esc(q.a)+(q.d?' · '+mmss(q.d):'')+(q.salta?'<br>dañada o fuera del horario familiar':'')+'</small></div><span class="h">'+esc(info)+'</span></div>'
+(ab?'<div class="acc"><button onclick="colaCmd(\'sonar\','+p+')">▶<br>Sonar ya</button><button onclick="colaCmd(\'siguiente\','+p+')"'+(p==0?' disabled':'')+'>⏭<br>A continuación</button><button onclick="moverA('+p+','+(p-1)+')"'+(p==0?' disabled':'')+'>▲<br>Subir</button><button onclick="moverA('+p+','+(p+2)+')"'+(p==pend.length-1?' disabled':'')+'>▼<br>Bajar</button><button class="del" onclick="quitar('+p+')">✕<br>Quitar</button></div>':'')}).join('')
:'<p style="color:#8b929c">La cola está vacía. Agrega canciones con «Agregar al automix».</p>';
el.querySelectorAll('.hd').forEach(h=>h.onpointerdown=empieza)}
let pend=[];
function toca(p){const q=pend[p];if(!q)return;const id=q.i+':'+q.k;abierta=abierta==id?null:id;document.getElementById('cvl').dataset.k='';if(ultimo)pintaCola(ultimo)}
function colaCmd(a,p,extra){const q=pend[p];if(!q)return;abierta=null;cmd('cola',a+':'+q.i+':'+q.k+(extra||''));
const m={sonar:'Sonando «'+q.t+'»…',siguiente:'«'+q.t+'» sonará a continuación'}[a];if(m)aviso(m)}
// mover la canción p para que quede delante de la que ahora está en la posición t (t ≥ largo = al final)
function moverA(p,t){if(t==p||t==p+1)return;const d=pend[t];colaCmd('mover',p,d?':'+d.i+':'+d.k:':fin:')}
function quitar(p){const q=pend[p];if(q&&confirm('¿Quitar «'+q.t+'» de la cola del automix?'))colaCmd('quitar',p)}
function aviso(t){const e=document.getElementById('cvr');e.textContent=t;e.style.color='#3ddc84';setTimeout(()=>e.style.color='',1500)}
function destino(y){const rows=[...document.querySelectorAll('#cvl .q[data-p]')];for(const r of rows){const b=r.getBoundingClientRect();if(y<b.top+b.height/2)return +r.dataset.p}return pend.length}
function marca(t){document.querySelectorAll('#cvl .q.antes').forEach(r=>r.classList.remove('antes'));const el=document.getElementById('cvl');el.classList.toggle('fin',t>=pend.length);
const r=document.querySelector('#cvl .q[data-p="'+t+'"]');if(r&&t<pend.length)r.classList.add('antes')}
function empieza(e){e.preventDefault();const p=+e.target.dataset.p;const row=e.target.closest('.q');arr={p:p,t:p,row:row,y:e.clientY};row.classList.add('drag');
e.target.setPointerCapture(e.pointerId);e.target.onpointermove=ev=>{arr.y=ev.clientY;arr.t=destino(ev.clientY);marca(arr.t)};
e.target.onpointerup=e.target.onpointercancel=ev=>{const a=arr;arr=null;clearInterval(rodar);row.classList.remove('drag');marca(-1);document.getElementById('cvl').classList.remove('fin');
e.target.onpointermove=e.target.onpointerup=null;if(ev.type=='pointerup')moverA(a.p,a.t);document.getElementById('cvl').dataset.k='';if(ultimo)pintaCola(ultimo)};
// cerca del borde la lista se desplaza sola, para llevarla lejos
clearInterval(rodar);rodar=setInterval(()=>{if(!arr)return;const l=document.getElementById('cvl'),b=l.getBoundingClientRect();
if(arr.y<b.top+50)l.scrollTop-=12;else if(arr.y>b.bottom-50)l.scrollTop+=12;else return;arr.t=destino(arr.y);marca(arr.t)},30)}
let rodar=null;
function est(){if(!pin)return;api('estado').then(s=>{if(s.error){document.getElementById('pin').style.display='flex';return}document.getElementById('pin').style.display='none';pinta(s)}).catch(()=>{})}
let qt;document.getElementById('q').oninput=()=>{clearTimeout(qt);qt=setTimeout(buscar,350)};
document.getElementById('lib').onchange=buscar;
const esc=s=>(s||'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
function buscar(){const q=document.getElementById('q').value.trim();const r=document.getElementById('res');if(!q){r.innerHTML='';return}
const libre=document.getElementById('lib').checked;r.innerHTML='<small style="color:#8b929c">Buscando'+(libre?' (la música libre tarda unos segundos)':'')+'…</small>';
api('buscar','&q='+encodeURIComponent(q)+(libre?'&libre=1':'')).then(l=>{if(l.error){r.innerHTML='';return}
r.innerHTML=l.length?l.map(s=>`<div class="it"><div class="x"><b>${esc(s.t)}</b><small>${esc(s.a)}${s.d?' · '+Math.floor(s.d/60)+':'+String(s.d%60).padStart(2,'0'):''}</small>${s.lic?'<div class="lic">'+esc(s.lic)+'</div>':''}</div>
<button onclick="agregar('siguiente','${s.id}')">▶ Siguiente</button><button onclick="agregar('final','${s.id}')">＋</button></div>`).join(''):'<small style="color:#8b929c">Nada encontrado</small>'})}
function agregar(m,id){cmd('agregar',m+':'+id);document.getElementById('res').innerHTML='<small style="color:#3ddc84">Agregada '+(m=='siguiente'?'como siguiente':'al final de la cola')+' ✓</small>'}
if(pin)est();setInterval(est,1000);
</script></body></html>)HTML";
}

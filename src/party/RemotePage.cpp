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
.sx{position:relative;width:100%}.sx input{padding-right:46px}.sx .x{position:absolute;right:7px;top:50%;transform:translateY(-50%);width:32px;height:32px;padding:0;border-radius:50%;background:#2a2f3a;color:#eef1f6;border:0;font-size:15px;line-height:32px;display:none}.sx input:not(:placeholder-shown)+.x{display:block}
</style></head><body>
<div id="pin"><h1>TORNA<b>DJ</b> · control remoto</h1><div>Escribe el PIN que aparece en TornaDJ</div>
<input id="p" inputmode="numeric" maxlength="4" autofocus><button onclick="entrar()">Entrar</button><div class="err" id="perr"></div></div>
<header><h1>TORNA<b>DJ</b></h1><span id="bpm" class="a"></span></header>
<div id="main"><div id="col1">
<div class="now"><div class="t" id="t">—</div><div class="a" id="ar"></div><div class="n" id="nx"></div><div class="n" id="cola"></div><div class="n" id="aviso" style="color:#ffb347;font-weight:600"></div></div>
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
<script>
let pin=new URLSearchParams(location.search).get('pin')||localStorage.getItem('tornadj-pin')||'',am=false,mic=false,rec=false,touching=0,timer=null;
function api(a,q){return fetch('/api/dj/'+a+'?pin='+pin+(q||'')).then(r=>r.json())}
function entrar(){pin=document.getElementById('p').value;api('estado').then(s=>{if(s.error){document.getElementById('perr').textContent=s.error=='pin'?'PIN incorrecto':'Demasiados intentos: espera '+s.espera+' s';return}
localStorage.setItem('tornadj-pin',pin);document.getElementById('pin').style.display='none';pinta(s)})}
function cmd(c,a){api(c,'&a='+encodeURIComponent(a||'')).then(r=>{if(r.error=='pin'){document.getElementById('pin').style.display='flex'}setTimeout(est,250)})}
function cmdLater(c,a){touching=Date.now();clearTimeout(timer);timer=setTimeout(()=>cmd(c,a),120)}
function boton(cont,lista,c){const el=document.getElementById(cont);const key=lista.join('|');if(el.dataset.k==key)return;el.dataset.k=key;el.innerHTML='';
lista.forEach((n,i)=>{const b=document.createElement('button');b.textContent=n;b.onclick=()=>cmd(c,i);el.appendChild(b)})}
function pinta(s){document.getElementById('t').textContent=s.suena||'Nada sonando';document.getElementById('ar').textContent=s.artista||'';
document.getElementById('nx').textContent=(s.quedan>0?'Quedan '+Math.floor(s.quedan/60)+':'+String(s.quedan%60).padStart(2,'0')+' · ':'')+(s.luego?'Luego: '+s.luego:'');
document.getElementById('bpm').textContent=s.bpm>0?s.bpm.toFixed(1)+' BPM':'';
{const h=Math.floor((s.colaSeg||0)/3600),m=Math.floor(((s.colaSeg||0)%3600)/60);document.getElementById('cola').textContent=s.automix||s.cola>0?'Cola: '+s.cola+(s.cola==1?' canción · ':' canciones · ')+(h>0?h+' h ':'')+m+' min'+(s.colaFin?' · termina hacia las '+s.colaFin:''):'';
document.getElementById('aviso').textContent=s.aviso||''}
am=s.automix;mic=s.mic;rec=s.grabando;document.getElementById('am').classList.toggle('on',am);document.getElementById('mic').classList.toggle('on',mic);
document.getElementById('rec').classList.toggle('on',rec);document.getElementById('bp').classList.toggle('on',s.sonando);
if(Date.now()-touching>1500){document.getElementById('vol').value=Math.round(s.master*100);document.getElementById('xf').value=Math.round(s.crossfader*100)}
boton('jg',s.jingles||[],'jingle');boton('pd',s.pads||[],'pad');
{const u=document.getElementById('up');const l=s.proximas||[];const k=l.join('|');if(u.dataset.k!=k){u.dataset.k=k;u.innerHTML=l.length?l.map(x=>'<div>'+esc(x)+'</div>').join(''):'<small style="color:#8b929c">La cola está vacía</small>'}}}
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

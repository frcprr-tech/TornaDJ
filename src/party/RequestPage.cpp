// TornaDJ — la página que ven los invitados en el celular (HTML + JS sin dependencias)
// SPDX-License-Identifier: AGPL-3.0-or-later
namespace torna
{
extern const char* requestPageHtml;
const char* requestPageHtml = R"HTML(<!DOCTYPE html>
<html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pide tu canción</title>
<style>
:root{--bg:#0f1115;--card:#1a1d24;--line:#2a2f3a;--text:#eef1f6;--dim:#9aa3b2;--a:#22c3e6;--b:#ff4d6d;--ok:#3ddc84}
*{box-sizing:border-box}body{margin:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--text)}
header{padding:18px 16px 10px;background:linear-gradient(135deg,#123,#301);border-bottom:1px solid var(--line)}
h1{margin:0;font-size:22px}h1 span{color:var(--b)}#ev{color:var(--dim);font-size:14px;margin-top:2px}
#now{margin-top:10px;font-size:14px;color:var(--a)}main{padding:14px;max-width:640px;margin:auto}
input{width:100%;padding:13px 14px;border-radius:12px;border:1px solid var(--line);background:var(--card);color:var(--text);font-size:16px}
.row{display:flex;gap:10px;align-items:center;padding:11px 12px;background:var(--card);border:1px solid var(--line);border-radius:12px;margin-top:8px}
.row .t{flex:1;min-width:0}.row b{display:block;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.row small{color:var(--dim)}
button{border:0;border-radius:10px;padding:10px 14px;font-size:15px;font-weight:600;background:var(--a);color:#001}
button.v{background:#2a2f3a;color:var(--text)}button.v.on{background:var(--b);color:#fff}
h2{font-size:16px;margin:22px 0 4px;color:var(--dim)}.chip{font-size:12px;padding:2px 8px;border-radius:20px;background:#2a2f3a;margin-left:6px}
.chip.ok{background:var(--ok);color:#012}#msg{position:fixed;left:12px;right:12px;bottom:14px;padding:13px;border-radius:12px;background:#223;border:1px solid var(--a);display:none;text-align:center}
footer{color:var(--dim);font-size:12px;text-align:center;padding:24px}
.sx{position:relative;width:100%}.sx input{padding-right:46px}.sx .x{position:absolute;right:7px;top:50%;transform:translateY(-50%);width:32px;height:32px;padding:0;border-radius:50%;background:#2a2f3a;color:#eef1f6;border:0;font-size:15px;line-height:32px;display:none}.sx input:not(:placeholder-shown)+.x{display:block}
</style></head><body>
<header><h1>Torna<span>DJ</span> · pide tu canción</h1><div id="ev"></div><div id="now"></div></header>
<main>
<input id="name" placeholder="Tu nombre (opcional)" maxlength="30">
<div style="height:10px"></div>
<div class="sx"><input id="q" placeholder="Busca por canción o artista…" autocomplete="off"><button class="x" type="button" aria-label="Borrar la búsqueda" onclick="const i=this.previousElementSibling;i.value='';i.dispatchEvent(new Event('input'));i.focus()">✕</button></div>
<div id="res"></div>
<h2>Peticiones</h2><div id="list"><small style="color:var(--dim)">Todavía no hay peticiones. ¡Sé el primero!</small></div>
</main>
<div id="msg"></div>
<footer>TornaDJ · software libre</footer>
<script>
const $=s=>document.querySelector(s);const esc=s=>(s||'').replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
$('#name').value=localStorage.getItem('n')||'';$('#name').oninput=()=>localStorage.setItem('n',$('#name').value);
function toast(t){const m=$('#msg');m.textContent=t;m.style.display='block';clearTimeout(m._t);m._t=setTimeout(()=>m.style.display='none',3200)}
function dur(s){return s>0?Math.floor(s/60)+':'+String(s%60).padStart(2,'0'):''}
let timer;$('#q').oninput=()=>{clearTimeout(timer);timer=setTimeout(search,250)};
async function search(){const q=$('#q').value.trim();if(!q){$('#res').innerHTML='';return}
const r=await (await fetch('/api/buscar?q='+encodeURIComponent(q))).json();
const row=s=>`<div class="row"><div class="t"><b>${esc(s.t)}</b><small>${esc(s.a)} ${dur(s.d)}${String(s.id)[0]=='L'?' · música libre':''}</small></div><button onclick="pedir('${s.id}')">Pedir</button></div>`;
$('#res').innerHTML=(r.length?r.map(row).join(''):'<div class="row"><small>No está en la música del DJ.</small></div>')+'<div class="row"><small style="flex:1">¿No la encuentras? Busca en catálogos de música libre (gratis y legal).</small><button class="v" onclick="libre()">Buscar</button></div>'+'<div class="row"><small style="flex:1">O pídesela al DJ por su nombre: «'+esc($('#q').value.trim())+'»</small><button class="v" onclick="texto()">Pedir</button></div>'}
async function texto(){const q=$('#q').value.trim();if(q.length<3)return;const r=await (await fetch('/api/pedir?texto='+encodeURIComponent(q)+'&quien='+encodeURIComponent($('#name').value))).json();toast(r.msg);$('#q').value='';$('#res').innerHTML='';estado()}
async function libre(){const q=$('#q').value.trim();if(!q)return;$('#res').innerHTML='<div class="row"><small>Buscando en música libre…</small></div>';
const r=await (await fetch('/api/libre?q='+encodeURIComponent(q))).json();
$('#res').innerHTML=r.length?r.map(s=>`<div class="row"><div class="t"><b>${esc(s.t)}</b><small>${esc(s.a)} ${dur(s.d)} · música libre</small></div><button onclick="pedir('${s.id}')">Pedir</button></div>`).join(''):'<div class="row"><small>Tampoco hay resultados (o espera unos segundos y vuelve a intentar).</small></div>'}
async function pedir(id){const r=await (await fetch('/api/pedir?id='+encodeURIComponent(id)+'&quien='+encodeURIComponent($('#name').value))).json();toast(r.msg);$('#q').value='';$('#res').innerHTML='';estado()}
async function votar(id){await fetch('/api/votar?id='+id);estado()}
async function estado(){try{const e=await (await fetch('/api/estado')).json();
$('#ev').textContent=e.evento||'';$('#now').textContent=e.sonando?'♪ Sonando: '+e.sonando:'';
const st=['','<span class="chip ok">aceptada ✓</span>','','<span class="chip">ya sonó</span>'];
$('#list').innerHTML=e.peticiones.length?e.peticiones.map(p=>`<div class="row"><div class="t"><b>${esc(p.t)}${st[p.e]||''}</b><small>${esc(p.a)}${p.q?' · pidió '+esc(p.q):''}</small></div><button class="v ${p.yo?'on':''}" onclick="votar(${p.id})">♥ ${p.v}</button></div>`).join(''):'<small style="color:var(--dim)">Todavía no hay peticiones. ¡Sé el primero!</small>'}catch(x){}}
estado();setInterval(estado,5000);
</script></body></html>)HTML";
} // namespace torna

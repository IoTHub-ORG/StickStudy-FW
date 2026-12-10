#include "wifi_ota.h"
#include "routine_app.h"
#include "hal.h"
#include "ui.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>

static WebServer s_server(80);
static DNSServer s_dns;
static File s_uploadFile;
static String s_uploadPath;
static bool s_routesReady = false;
static bool s_uploadErr = false;

static const char WEBUI_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>StickStudy OTA</title>
<style>
  :root{--bg:#0b0f14;--card:#141b24;--border:#243040;--acc:#00e5ff;--txt:#e6edf3;--mut:#8b949e;--ok:#3fb950;--err:#f85149;}
  *{box-sizing:border-box;font-family:system-ui,-apple-system,sans-serif;}
  body{margin:0;padding:12px;background:var(--bg);color:var(--txt);max-width:540px;margin:auto;}
  h1{font-size:1.25rem;margin:0 0 6px;color:var(--acc);display:flex;justify-content:space-between;align-items:center;}
  .badge{font-size:.75rem;background:#1c2735;padding:3px 8px;border-radius:12px;color:var(--txt);}
  .pill{font-size:.7rem;padding:2px 7px;border-radius:10px;background:#1f2a38;color:var(--mut);float:right;}
  .pill.set{background:#122b1a;color:var(--ok);}
  .card{background:var(--card);border:1px solid var(--border);border-radius:10px;padding:12px;margin-bottom:12px;}
  h2{font-size:.95rem;margin:0 0 8px;color:var(--acc);}
  label{display:block;font-size:.78rem;color:var(--mut);margin:6px 0 3px;}
  input,textarea,select,button{width:100%;padding:9px 10px;border-radius:7px;border:1px solid var(--border);background:#0d131a;color:var(--txt);font-size:.88rem;}
  textarea{min-height:90px;resize:vertical;font-family:monospace;}
  button{background:var(--acc);color:#000;font-weight:700;border:none;margin-top:8px;cursor:pointer;}
  button.sec{background:#1f2a38;color:var(--txt);border:1px solid var(--border);}
  button.del{background:#3a1619;color:#ff8b8b;padding:5px 8px;width:auto;margin:0;font-size:.75rem;}
  button.pin{background:#2d2612;color:#ffd54f;padding:5px 8px;width:auto;margin:0 4px 0 0;font-size:.75rem;}
  button.chk{background:#132f1e;color:#4ae17a;padding:5px 8px;width:auto;margin:0 4px 0 0;font-size:.75rem;}
  .row{display:flex;gap:8px;align-items:center;}
  .row>*{flex:1;}
  .bar{height:8px;background:#1f2a38;border-radius:4px;overflow:hidden;margin:6px 0;}
  .bar>div{height:100%;background:var(--acc);width:0%;transition:width .3s;}
  .file-item{display:flex;justify-content:space-between;align-items:center;padding:8px 0;border-bottom:1px solid var(--border);font-size:.85rem;gap:6px;}
  .file-item:last-child{border-bottom:none;}
  .fname{word-break:break-all;flex:1;}
  .done{text-decoration:line-through;color:var(--mut);}
  .fsize{font-size:.72rem;color:var(--mut);}
  #status{font-size:.82rem;padding:8px;border-radius:6px;margin-bottom:10px;display:none;}
  .ok{background:#122b1a;color:var(--ok);border:1px solid #235332;}
  .err{background:#2d1417;color:var(--err);border:1px solid #5c2227;}
  canvas{display:block;max-width:100%;margin:8px auto;border:1px solid var(--border);border-radius:4px;background:#000;}
  .hint{font-size:.74rem;color:var(--mut);margin-top:4px;line-height:1.35;}
  hr{border:none;border-top:1px solid var(--border);margin:12px 0;}
</style>
</head>
<body>
<h1>StickStudy v2.2 <span class="badge" id="bat">--%</span></h1>
<div id="status"></div>

<div class="card">
  <div class="row" style="justify-content:space-between;font-size:.8rem;">
    <span>LittleFS Storage</span>
    <span id="fsText">Loading...</span>
  </div>
  <div class="bar"><div id="fsBar"></div></div>
</div>

<div class="card">
  <h2>0A. Speech-to-Text (STT) Provider <span class="pill" id="sttBadge">Key: --</span></h2>
  <label>Quick Preset (auto-fills URL &amp; Model)</label>
  <select id="sttPreset" onchange="applySttPreset()">
    <option value="">-- Choose Preset or Edit Manually --</option>
    <option value="groq_turbo">Groq: whisper-large-v3-turbo (Free)</option>
    <option value="groq_v3">Groq: whisper-large-v3 (Free)</option>
    <option value="openai">OpenAI: whisper-1</option>
    <option value="local">Local LAN Whisper (HTTP)</option>
  </select>
  <label>STT Endpoint URL (OpenAI-compatible)</label>
  <input id="sttUrl" placeholder="https://api.groq.com/openai/v1/audio/transcriptions">
  <div class="row">
    <div>
      <label>STT Model</label>
      <input id="sttMod" placeholder="whisper-large-v3-turbo">
    </div>
    <div>
      <label>STT API Key (blank = keep)</label>
      <input id="sttKey" type="password" placeholder="Paste STT API key">
    </div>
  </div>
  <button onclick="saveStt()">Save STT Provider</button>

  <hr>

  <h2>0B. Text Generation (LLM) Provider <span class="pill" id="llmBadge">Key: --</span></h2>
  <label>Quick Preset (auto-fills URL &amp; Model)</label>
  <select id="llmPreset" onchange="applyLlmPreset()">
    <option value="">-- Choose Preset or Edit Manually --</option>
    <option value="gemini_lite">Google Gemini: gemini-3.5-flash-lite (Free)</option>
    <option value="gemma4">Google Gemma 4: gemma-4-31b-it (14.4K/day Free)</option>
    <option value="gemini_flash">Google Gemini: gemini-3.8-flash (Free)</option>
    <option value="groq_20b">Groq: openai/gpt-oss-20b (Free)</option>
    <option value="groq_120b">Groq: openai/gpt-oss-120b (Free)</option>
    <option value="groq_qwen">Groq: qwen/qwen3.8-27b (Free)</option>
    <option value="cerebras">Cerebras: qwen-3-32b (1M tok/day Free)</option>
    <option value="openrouter">OpenRouter: Free Model (:free)</option>
    <option value="local">Local LAN Ollama / LM Studio</option>
  </select>
  <label>LLM Endpoint URL (OpenAI-compatible)</label>
  <input id="llmUrl" placeholder="https://generativelanguage.googleapis.com/v1beta/openai/chat/completions">
  <div class="row">
    <div>
      <label>LLM Model ID</label>
      <input id="llmMod" placeholder="gemini-3.5-flash-lite">
    </div>
    <div>
      <label>LLM API Key (blank = keep)</label>
      <input id="llmKey" type="password" placeholder="Paste LLM API key">
    </div>
  </div>
  <button onclick="saveLlm()">Save Text AI Provider</button>
  <div class="hint">Keys are stored privately in device NVS and never exposed back to the browser. You can mix any OpenAI-compatible STT and LLM provider freely.</div>

  <hr>

  <label>GitHub Auto-OTA Latest Release .bin URL</label>
  <input id="otaUrl" placeholder="https://github.com/USER/REPO/releases/latest/download/StickStudy-m5stack-cplus2-M5Launcher.bin">
  <button class="sec" onclick="saveOtaUrl()">Save GitHub Update URL</button>
</div>

<div class="card">
  <h2>1. Daily Routine &amp; Schedule</h2>
  <div class="row">
    <input id="rtTime" type="time" value="06:30" style="max-width:125px;">
    <input id="rtDesc" placeholder="e.g. Revise Trig Identities & PYQs">
  </div>
  <div class="row">
    <button onclick="addTask()">Add Task</button>
    <button class="sec" onclick="resetTasks()">Uncheck All</button>
  </div>
  <div id="rtList" style="margin-top:8px;">Loading routine...</div>
</div>

<div class="card">
  <h2>2. Quick Text / Formula Note</h2>
  <div class="row">
    <input id="noteName" placeholder="trig_identities.txt">
    <select id="notePin" style="max-width:140px;">
      <option value="0">Normal Note</option>
      <option value="1">Formula Sheet</option>
    </select>
  </div>
  <textarea id="noteBody" placeholder="Paste formulas, definitions, or revision notes here..."></textarea>
  <button onclick="saveNote()">Save Note to StickC</button>
</div>

<div class="card">
  <h2>3. Color Image / Wide Diagram (.jpg)</h2>
  <input type="file" id="imgFile" accept="image/*" onchange="previewImg()">
  <div class="row">
    <div>
      <label>Size Mode</label>
      <select id="imgMode" onchange="previewImg()">
        <option value="640x328" selected>HD Diagram (640x328 - Best Zoom)</option>
        <option value="960x492">Ultra-HD Sheet (960x492 - Deep Zoom)</option>
        <option value="320x164">Medium (320x164 - 2x Zoom)</option>
        <option value="160x82">Fit Screen Only (160x82)</option>
      </select>
    </div>
    <div>
      <label>JPEG Quality</label>
      <select id="imgQual" onchange="previewImg()">
        <option value="0.82" selected>High (82%)</option>
        <option value="0.65">Medium (65%)</option>
        <option value="0.92">Ultra (92%)</option>
      </select>
    </div>
  </div>
  <div class="row">
    <input id="imgName" placeholder="diagram.jpg">
    <select id="imgPin" style="max-width:140px;">
      <option value="0">Normal Image</option>
      <option value="1">Formula Sheet</option>
    </select>
  </div>
  <canvas id="imgCanvas" width="160" height="82" style="display:none;"></canvas>
  <button onclick="uploadImage()">Convert &amp; Upload Baseline JPG</button>
</div>

<div class="card">
  <h2>4. PDF / Document Importer</h2>
  <input type="file" id="docFile" accept=".pdf,.txt,.md,.csv">
  <div class="row">
    <div>
      <label>PDF Conversion Mode</label>
      <select id="pdfMode">
        <option value="txt">Extract Text (.txt Reader)</option>
        <option value="img160">Render Pages as JPG (320x164)</option>
        <option value="img320">Render Pages as HD JPG (640x328)</option>
      </select>
    </div>
    <div>
      <label>Max Pages</label>
      <input id="pdfMax" type="number" value="5" min="1" max="20">
    </div>
  </div>
  <button onclick="importDocument()">Convert &amp; Upload Document</button>
</div>

<div class="card">
  <h2>5. Saved Files on Device</h2>
  <div id="fileList">Loading files...</div>
  <button class="sec" onclick="loadFiles()">Refresh List</button>
</div>

<script>
function toast(msg, isErr){
  const el = document.getElementById('status');
  el.textContent = msg;
  el.className = isErr ? 'err' : 'ok';
  el.style.display = 'block';
  setTimeout(()=>{ el.style.display='none'; }, 4000);
}

function applySttPreset(){
  const p = document.getElementById('sttPreset').value;
  const presets = {
    groq_turbo: ['https://api.groq.com/openai/v1/audio/transcriptions', 'whisper-large-v3-turbo'],
    groq_v3:    ['https://api.groq.com/openai/v1/audio/transcriptions', 'whisper-large-v3'],
    openai:     ['https://api.openai.com/v1/audio/transcriptions', 'whisper-1'],
    local:      ['http://192.168.1.100:8000/v1/audio/transcriptions', 'whisper-1']
  };
  if(presets[p]){
    document.getElementById('sttUrl').value = presets[p][0];
    document.getElementById('sttMod').value = presets[p][1];
  }
}

function applyLlmPreset(){
  const p = document.getElementById('llmPreset').value;
  const presets = {
    gemini_lite:  ['https://generativelanguage.googleapis.com/v1beta/openai/chat/completions', 'gemini-3.5-flash-lite'],
    gemma4:       ['https://generativelanguage.googleapis.com/v1beta/openai/chat/completions', 'gemma-4-31b-it'],
    gemini_flash: ['https://generativelanguage.googleapis.com/v1beta/openai/chat/completions', 'gemini-3.8-flash'],
    groq_20b:     ['https://api.groq.com/openai/v1/chat/completions', 'openai/gpt-oss-20b'],
    groq_120b:    ['https://api.groq.com/openai/v1/chat/completions', 'openai/gpt-oss-120b'],
    groq_qwen:    ['https://api.groq.com/openai/v1/chat/completions', 'qwen/qwen3.8-27b'],
    cerebras:     ['https://api.cerebras.ai/v1/chat/completions', 'qwen-3-32b'],
    openrouter:   ['https://openrouter.ai/api/v1/chat/completions', 'google/gemma-4-31b-it:free'],
    local:        ['http://192.168.1.100:11434/v1/chat/completions', 'llama3.2']
  };
  if(presets[p]){
    document.getElementById('llmUrl').value = presets[p][0];
    document.getElementById('llmMod').value = presets[p][1];
  }
}

async function saveStt(){
  const url = document.getElementById('sttUrl').value.trim();
  const mod = document.getElementById('sttMod').value.trim();
  const key = document.getElementById('sttKey').value.trim();
  if(!url.startsWith('http')){ toast('STT URL must start with http:// or https://', true); return; }
  if(!mod){ toast('Enter an STT model name', true); return; }
  const body = new URLSearchParams({ url, model: mod, key });
  const r = await fetch('/api/stt', { method:'POST', body });
  if(!r.ok){ toast('Failed to save STT', true); return; }
  document.getElementById('sttKey').value = '';
  toast('STT provider saved to NVS!');
  loadStatus();
}

async function saveLlm(){
  const url = document.getElementById('llmUrl').value.trim();
  const mod = document.getElementById('llmMod').value.trim();
  const key = document.getElementById('llmKey').value.trim();
  if(!url.startsWith('http')){ toast('LLM URL must start with http:// or https://', true); return; }
  if(!mod){ toast('Enter an LLM model ID', true); return; }
  const body = new URLSearchParams({ url, model: mod, key });
  const r = await fetch('/api/llm', { method:'POST', body });
  if(!r.ok){ toast('Failed to save LLM', true); return; }
  document.getElementById('llmKey').value = '';
  toast('Text AI provider saved to NVS!');
  loadStatus();
}

async function saveOtaUrl(){
  const u = document.getElementById('otaUrl').value.trim();
  if(!u.startsWith('http')){ toast('Enter valid https:// URL', true); return; }
  const body = new URLSearchParams({ url: u });
  await fetch('/api/otaurl', { method:'POST', body });
  toast('GitHub OTA URL saved!');
}

function cleanName(name, ext){
  let base = (name||'file').replace(/[^a-zA-Z0-9._-]/g, '_');
  if(!base.toLowerCase().endsWith(ext)) base += ext;
  if(base.length > 28) base = base.slice(0, 28 - ext.length) + ext;
  return base;
}

async function loadStatus(){
  try{
    const r = await fetch('/api/status');
    const d = await r.json();
    document.getElementById('bat').textContent = d.bat + '% (' + d.volts + 'V)';
    const usedKB = (d.used/1024).toFixed(1);
    const totKB = (d.total/1024).toFixed(0);
    const pct = d.total ? Math.min(100, (d.used*100/d.total)).toFixed(1) : 0;
    document.getElementById('fsText').textContent = usedKB + ' / ' + totKB + ' KB (' + pct + '%)';
    document.getElementById('fsBar').style.width = pct + '%';

    if(d.sttUrl && !document.getElementById('sttUrl').value) document.getElementById('sttUrl').value = d.sttUrl;
    if(d.sttModel && !document.getElementById('sttMod').value) document.getElementById('sttMod').value = d.sttModel;
    const sb = document.getElementById('sttBadge');
    sb.textContent = d.hasSttKey ? 'Key: Saved' : 'Key: Not set';
    sb.className = 'pill' + (d.hasSttKey ? ' set' : '');

    if(d.llmUrl && !document.getElementById('llmUrl').value) document.getElementById('llmUrl').value = d.llmUrl;
    if(d.llmModel && !document.getElementById('llmMod').value) document.getElementById('llmMod').value = d.llmModel;
    const lb = document.getElementById('llmBadge');
    lb.textContent = d.hasLlmKey ? 'Key: Saved' : 'Key: Not set';
    lb.className = 'pill' + (d.hasLlmKey ? ' set' : '');

    if(d.otaUrl && !document.getElementById('otaUrl').value) document.getElementById('otaUrl').value = d.otaUrl;
  }catch(e){}
}

async function loadRoutine(){
  try{
    const r = await fetch('/api/routine');
    const arr = await r.json();
    const box = document.getElementById('rtList');
    if(!arr.length){ box.innerHTML='<div class="hint">No routine tasks yet. Add your first schedule item above.</div>'; return; }
    box.innerHTML = arr.map((t, i) => `
      <div class="file-item">
        <div class="fname ${t.done ? 'done' : ''}"><b>${t.time}</b> &mdash; ${t.desc}</div>
        <button class="chk" onclick="toggleTask(${i})">${t.done ? 'Undo' : 'Tick'}</button>
        <button class="del" onclick="delTask(${i})">Del</button>
      </div>`).join('');
  }catch(e){}
}

async function addTask(){
  const time = document.getElementById('rtTime').value || '07:00';
  const desc = document.getElementById('rtDesc').value.trim();
  if(!desc){ toast('Enter a task description', true); return; }
  await fetch('/api/routine?action=add&time=' + encodeURIComponent(time) + '&desc=' + encodeURIComponent(desc), {method:'POST'});
  document.getElementById('rtDesc').value = '';
  toast('Task added to Routine');
  loadRoutine();
}

async function toggleTask(idx){
  await fetch('/api/routine?action=toggle&idx=' + idx, {method:'POST'});
  loadRoutine();
}

async function delTask(idx){
  await fetch('/api/routine?action=delete&idx=' + idx, {method:'POST'});
  toast('Task removed');
  loadRoutine();
}

async function resetTasks(){
  await fetch('/api/routine?action=reset', {method:'POST'});
  toast('All checkboxes cleared for new day');
  loadRoutine();
}

async function loadFiles(){
  try{
    const r = await fetch('/api/files');
    const arr = await r.json();
    const box = document.getElementById('fileList');
    if(!arr.length){ box.innerHTML='<div class="hint">No files uploaded yet.</div>'; return; }
    box.innerHTML = arr.map(f => `
      <div class="file-item">
        <div class="fname">${f.pin ? '&#9733; ' : ''}${f.name}<div class="fsize">${(f.size/1024).toFixed(1)} KB</div></div>
        <button class="pin" onclick="togglePin('${encodeURIComponent(f.path)}')">${f.pin ? 'Unpin' : 'Pin'}</button>
        <button class="del" onclick="delFile('${encodeURIComponent(f.path)}')">Del</button>
      </div>`).join('');
  }catch(e){ toast('Failed to load files', true); }
}

async function togglePin(p){ await fetch('/api/pin?path=' + p, {method:'POST'}); loadFiles(); }

async function delFile(p){
  if(!confirm('Delete ' + decodeURIComponent(p) + '?')) return;
  await fetch('/api/delete?path=' + p, {method:'POST'});
  toast('Deleted file');
  loadFiles(); loadStatus();
}

async function uploadBlob(filename, blob, pin){
  const fd = new FormData();
  fd.append('file', blob, filename);
  const url = '/upload?name=' + encodeURIComponent(filename) + '&pin=' + (pin ? '1' : '0');
  const r = await fetch(url, { method:'POST', body:fd });
  if(!r.ok) throw new Error('Upload failed');
}

async function saveNote(){
  const name = cleanName(document.getElementById('noteName').value.trim() || 'note', '.txt');
  const body = document.getElementById('noteBody').value;
  const pin = document.getElementById('notePin').value === '1';
  if(!body.trim()){ toast('Note text is empty', true); return; }
  try{
    await uploadBlob(name, new Blob([body], {type:'text/plain'}), pin);
    toast('Saved ' + name);
    document.getElementById('noteBody').value = '';
    loadFiles(); loadStatus();
  }catch(e){ toast(e.message, true); }
}

let loadedImg = null;
function previewImg(){
  const inp = document.getElementById('imgFile');
  if(!inp.files.length) return;
  const f = inp.files[0];
  if(!document.getElementById('imgName').value) {
    document.getElementById('imgName').value = f.name.replace(/\.[^.]+$/, '') + '.jpg';
  }
  const reader = new FileReader();
  reader.onload = ev => {
    const im = new Image();
    im.onload = () => { loadedImg = im; renderImgCanvas(); };
    im.src = ev.target.result;
  };
  reader.readAsDataURL(f);
}

function renderImgCanvas(){
  if(!loadedImg) return;
  const [tw, th] = document.getElementById('imgMode').value.split('x').map(Number);
  const cv = document.getElementById('imgCanvas');
  cv.width = tw; cv.height = th;
  cv.style.display = 'block';
  const ctx = cv.getContext('2d');
  ctx.fillStyle = '#000000';
  ctx.fillRect(0, 0, tw, th);
  const sc = Math.min(tw / loadedImg.width, th / loadedImg.height);
  const dw = Math.round(loadedImg.width * sc);
  const dh = Math.round(loadedImg.height * sc);
  ctx.drawImage(loadedImg, Math.floor((tw-dw)/2), Math.floor((th-dh)/2), dw, dh);
}

async function uploadImage(){
  if(!loadedImg){ toast('Select an image first', true); return; }
  renderImgCanvas();
  const cv = document.getElementById('imgCanvas');
  const q = parseFloat(document.getElementById('imgQual').value);
  const name = cleanName(document.getElementById('imgName').value.trim() || 'image', '.jpg');
  const pin = document.getElementById('imgPin').value === '1';
  cv.toBlob(async blob => {
    try{
      await uploadBlob(name, blob, pin);
      toast('Uploaded ' + name + ' (' + (blob.size/1024).toFixed(1) + ' KB)');
      loadFiles(); loadStatus();
    }catch(e){ toast(e.message, true); }
  }, 'image/jpeg', q);
}

function loadPdfJs(){
  return new Promise((res, rej) => {
    if(window.pdfjsLib) return res(window.pdfjsLib);
    const s = document.createElement('script');
    s.src = 'https://cdnjs.cloudflare.com/ajax/libs/pdf.js/3.11.174/pdf.min.js';
    s.onload = () => {
      window.pdfjsLib.GlobalWorkerOptions.workerSrc =
        'https://cdnjs.cloudflare.com/ajax/libs/pdf.js/3.11.174/pdf.worker.min.js';
      res(window.pdfjsLib);
    };
    s.onerror = () => rej(new Error('PDF engine needs internet (use Wi-Fi mode or paste text in box 2).'));
    document.head.appendChild(s);
  });
}

async function importDocument(){
  const inp = document.getElementById('docFile');
  if(!inp.files.length){ toast('Pick a PDF or TXT file first', true); return; }
  const f = inp.files[0];
  const lower = f.name.toLowerCase();

  if(!lower.endsWith('.pdf')){
    const txt = await f.text();
    const name = cleanName(f.name.replace(/\.[^.]+$/, ''), '.txt');
    await uploadBlob(name, new Blob([txt], {type:'text/plain'}), false);
    toast('Uploaded ' + name);
    loadFiles(); loadStatus();
    return;
  }

  try{
    toast('Loading PDF engine...');
    const pdfjs = await loadPdfJs();
    const data = new Uint8Array(await f.arrayBuffer());
    const pdf = await pdfjs.getDocument({data}).promise;
    const maxP = Math.min(pdf.numPages, parseInt(document.getElementById('pdfMax').value) || 5);
    const mode = document.getElementById('pdfMode').value;
    const base = f.name.replace(/\.pdf$/i, '').replace(/[^a-zA-Z0-9_-]/g, '_').slice(0, 16);

    if(mode === 'txt'){
      let fullText = '';
      for(let p=1; p<=maxP; p++){
        const page = await pdf.getPage(p);
        const content = await page.getTextContent();
        fullText += '--- Page ' + p + ' ---\n';
        fullText += content.items.map(it => it.str).join(' ') + '\n\n';
      }
      const fname = cleanName(base, '.txt');
      await uploadBlob(fname, new Blob([fullText], {type:'text/plain'}), false);
      toast('Extracted ' + maxP + ' pages -> ' + fname);
    } else {
      const tw = (mode === 'img320') ? 640 : 320;
      const th = (mode === 'img320') ? 328 : 164;
      const cv = document.createElement('canvas');
      cv.width = tw; cv.height = th;
      const ctx = cv.getContext('2d');
      for(let p=1; p<=maxP; p++){
        toast('Rendering page ' + p + '/' + maxP + '...');
        const page = await pdf.getPage(p);
        const vp0 = page.getViewport({scale:1});
        const sc = Math.min(tw / vp0.width, th / vp0.height);
        const vp = page.getViewport({scale:sc});
        ctx.fillStyle = '#ffffff';
        ctx.fillRect(0, 0, tw, th);
        ctx.save();
        ctx.translate((tw - vp.width)/2, (th - vp.height)/2);
        await page.render({canvasContext:ctx, viewport:vp}).promise;
        ctx.restore();
        const blob = await new Promise(r => cv.toBlob(r, 'image/jpeg', 0.80));
        const fname = cleanName(base + '_p' + p, '.jpg');
        await uploadBlob(fname, blob, false);
      }
      toast('Uploaded ' + maxP + ' HD PDF pages!');
    }
    loadFiles(); loadStatus();
  }catch(e){ toast(e.message, true); }
}

loadStatus();
loadRoutine();
loadFiles();
</script>
</body>
</html>
)rawliteral";

static String jsonEscape(const String& s) {
    String out;
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

// =============================================================================
// Resolve GitHub 302 redirect using GET (preserves GET-signed CDN URL!)
// =============================================================================
static String resolveGithubCdnUrl(const String& startUrl, String& outSig) {
    outSig = "";
    if (WiFi.status() != WL_CONNECTED || !startUrl.startsWith("http")) return "";

    String currentUrl = startUrl;
    String tagHint = "";

    for (int hop = 0; hop < 4; hop++) {
        WiFiClientSecure client;
        client.setInsecure();
        client.setTimeout(15);

        HTTPClient http;
        http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
        http.setTimeout(15000);
        const char* hdrKeys[] = { "Location", "ETag", "Last-Modified", "Content-Length" };
        http.collectHeaders(hdrKeys, 4);

        if (!http.begin(client, currentUrl)) return "";
        int code = http.GET();

        if (code == 301 || code == 302 || code == 307 || code == 308) {
            String loc = http.header("Location");
            http.end();
            if (loc.length() < 8) return "";

            int dlIdx = loc.indexOf("/releases/download/");
            if (dlIdx >= 0) {
                tagHint = loc.substring(dlIdx + 19);
                int sl = tagHint.indexOf('/');
                if (sl > 0) tagHint = tagHint.substring(0, sl);
            }

            if (loc.startsWith("/")) {
                int slash = currentUrl.indexOf('/', 8);
                String origin = (slash > 0) ? currentUrl.substring(0, slash) : currentUrl;
                currentUrl = origin + loc;
            } else {
                currentUrl = loc;
            }
            continue;
        }

        if (code == 200) {
            String etag = http.header("ETag");
            String lmod = http.header("Last-Modified");
            String clen = http.header("Content-Length");
            etag.replace("\"", "");
            outSig = tagHint + "|" + etag + "|" + lmod + "|" + clen;
            http.end();
            return currentUrl;
        }

        http.end();
        return "";
    }
    return "";
}

static String fetchRemoteReleaseSig(const String& url) {
    String sig;
    resolveGithubCdnUrl(url, sig);
    return sig;
}

// =============================================================================
// Direct GitHub Releases Flasher (overwrites inactive OTA slot, 0 KB LittleFS)
// =============================================================================
static void runGithubOtaUpdate(bool wipeStudyFiles) {
    if (cfg.otaUrl.length() < 12 || !cfg.otaUrl.startsWith("http")) {
        uiDrawMessage("FW Update", "Set GitHub .bin URL", "in OTA WebUI first!", COL_YELLOW);
        delay(1600);
        return;
    }

    if (WiFi.status() != WL_CONNECTED) {
        if (cfg.wifiSsid.length() > 0) {
            uiDrawMessage("FW Update", "Connecting Wi-Fi...", cfg.wifiSsid.c_str(), uiPrimary());
            WiFi.mode(WIFI_STA);
            WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
            uint32_t st = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - st) < 12000) {
                if (halPollButtons() == BTN_C_SHORT) { WiFi.disconnect(true); return; }
                delay(150);
            }
        }
        if (WiFi.status() != WL_CONNECTED && !wifiScanAndPick()) {
            return;
        }
    }

    g_sleepInhibit = true;
    uint16_t bgMain = uiBg();
    uint16_t prim = uiPrimary();

    gfx->fillScreen(bgMain);
    uiDrawHeader("GitHub OTA");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 18);
    gfx->print("Resolving GitHub CDN...");
    gfx->setTextColor(COL_GRAY, bgMain);
    gfx->setCursor(6, 30);
    gfx->print("Do NOT power off!");
    gfx->drawRect(6, 46, 148, 12, uiSecondary());

    if (LittleFS.exists("/rec.wav")) LittleFS.remove("/rec.wav");

    String newSig;
    String directUrl = resolveGithubCdnUrl(cfg.otaUrl, newSig);
    if (directUrl.length() < 12) {
        halBeep(400, 120);
        uiDrawMessage("OTA Failed", "Cannot reach release", "Check Public Repo/URL", COL_RED);
        delay(2000);
        g_sleepInhibit = false;
        halResetIdleTimer();
        return;
    }

    gfx->fillRect(6, 18, 150, 10, bgMain);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 18);
    gfx->print("Downloading & Flashing");

    int lastPct = -1;
    httpUpdate.onProgress([&](int cur, int total) {
        if (total <= 0) return;
        int pct = (cur * 100) / total;
        if (pct == lastPct) return;
        lastPct = pct;
        int barW = (pct * 144) / 100;
        if (barW > 144) barW = 144;
        gfx->fillRect(8, 48, barW, 8, prim);
        gfx->setTextColor(uiText(), bgMain);
        gfx->setCursor(6, 63);
        gfx->printf("Flashing: %3d%% (%uKB)  ", pct, (unsigned)(cur / 1024));
    });

    t_httpUpdate_return ret;
    {
        WiFiClientSecure client;
        client.setInsecure();
        client.setTimeout(30);
        httpUpdate.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
        httpUpdate.rebootOnUpdate(false);
        ret = httpUpdate.update(client, directUrl);
    }

    if (ret == HTTP_UPDATE_OK) {
        if (newSig.length() > 3) {
            settingsSaveOtaSig(newSig);
        }
        if (wipeStudyFiles) {
            uiDrawMessage("Clean Wipe", "Erasing old files...", "Keeping Wi-Fi & Keys", COL_YELLOW);
            LittleFS.format();
            LittleFS.begin(true);
            LittleFS.mkdir("/formulas");
        }
        halBeep(2000, 60);
        uiDrawMessage("Update Done!", "Old FW overwritten.", "Rebooting now...", COL_GREEN);
        delay(1200);
        ESP.restart();
    } else {
        halBeep(400, 120);
        String err = httpUpdate.getLastErrorString();
        if (err.length() > 24) err = err.substring(0, 24);
        uiDrawMessage("OTA Failed", err.c_str(), "Check URL / Partitions", COL_RED);
        delay(2200);
    }
    g_sleepInhibit = false;
    halResetIdleTimer();
}

// =============================================================================
// Auto-Check GitHub Release on Wi-Fi Connect
// =============================================================================
static void autoCheckGithubRelease() {
    if (!cfg.autoOtaUpdate || cfg.otaUrl.length() < 12) return;

    uiDrawMessage("GitHub OTA", "Checking for update...", "", uiPrimary());
    String remoteSig = fetchRemoteReleaseSig(cfg.otaUrl);
    if (remoteSig.length() <= 3) return;

    if (cfg.lastOtaSig.length() == 0) {
        settingsSaveOtaSig(remoteSig);
        return;
    }

    if (remoteSig != cfg.lastOtaSig) {
        halBeep(1800, 30);
        uiDrawMessage("New Update!", "Found new GitHub build", "Installing in 2s (C:Skip)", COL_GREEN);
        uint32_t wStart = millis();
        while (millis() - wStart < 2000) {
            if (halPollButtons() == BTN_C_SHORT) return;
            delay(20);
        }
        runGithubOtaUpdate(false);
    }
}

static void setupWebRoutes() {
    if (s_routesReady) return;
    s_routesReady = true;

    s_server.on("/", HTTP_GET, []() {
        s_server.send_P(200, "text/html", WEBUI_HTML);
    });

    s_server.on("/api/stt", HTTP_POST, []() {
        String url = s_server.arg("url");
        String key = s_server.arg("key");
        String mod = s_server.arg("model");
        url.trim(); key.trim(); mod.trim();
        settingsSaveStt(url, key, mod);
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/api/llm", HTTP_POST, []() {
        String url = s_server.arg("url");
        String key = s_server.arg("key");
        String mod = s_server.arg("model");
        url.trim(); key.trim(); mod.trim();
        settingsSaveLlm(url, key, mod);
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/api/otaurl", HTTP_POST, []() {
        if (s_server.hasArg("url")) {
            String u = s_server.arg("url");
            u.trim();
            settingsSaveOtaUrl(u);
            settingsSaveOtaSig("");
        }
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/api/status", HTTP_GET, []() {
        String json = "{\"used\":" + String((unsigned)LittleFS.usedBytes()) +
                      ",\"total\":" + String((unsigned)LittleFS.totalBytes()) +
                      ",\"bat\":" + String((unsigned)halGetBatteryPercent()) +
                      ",\"volts\":\"" + String(halGetBatteryVoltage(), 2) + "\"" +
                      ",\"sttUrl\":\"" + jsonEscape(cfg.sttUrl) + "\"" +
                      ",\"sttModel\":\"" + jsonEscape(cfg.sttModel) + "\"" +
                      ",\"hasSttKey\":" + String(cfg.sttKey.length() >= 4 ? "true" : "false") +
                      ",\"llmUrl\":\"" + jsonEscape(cfg.llmUrl) + "\"" +
                      ",\"llmModel\":\"" + jsonEscape(cfg.llmModel) + "\"" +
                      ",\"hasLlmKey\":" + String(cfg.llmKey.length() >= 4 ? "true" : "false") +
                      ",\"otaUrl\":\"" + jsonEscape(cfg.otaUrl) + "\"}";
        s_server.send(200, "application/json", json);
    });

    s_server.on("/api/routine", HTTP_GET, []() {
        auto list = routineLoad();
        String json = "[";
        for (size_t i = 0; i < list.size(); i++) {
            if (i > 0) json += ",";
            json += "{\"done\":" + String(list[i].done ? "true" : "false") +
                    ",\"time\":\"" + jsonEscape(list[i].timeStr) +
                    "\",\"desc\":\"" + jsonEscape(list[i].desc) + "\"}";
        }
        json += "]";
        s_server.send(200, "application/json", json);
    });

    s_server.on("/api/routine", HTTP_POST, []() {
        String act = s_server.arg("action");
        auto list = routineLoad();
        if (act == "add") {
            RoutineTask t;
            t.done = false;
            t.timeStr = s_server.arg("time");
            t.desc = s_server.arg("desc");
            t.timeStr.trim();
            t.desc.trim();
            if (t.timeStr.length() == 0) t.timeStr = "07:00";
            if (t.desc.length() > 0) {
                list.push_back(t);
                routineSave(list);
            }
        } else if (act == "toggle") {
            int idx = s_server.arg("idx").toInt();
            if (idx >= 0 && idx < (int)list.size()) {
                list[idx].done = !list[idx].done;
                routineSave(list);
            }
        } else if (act == "delete") {
            int idx = s_server.arg("idx").toInt();
            if (idx >= 0 && idx < (int)list.size()) {
                list.erase(list.begin() + idx);
                routineSave(list);
            }
        } else if (act == "reset") {
            for (auto& t : list) t.done = false;
            routineSave(list);
        }
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/api/files", HTTP_GET, []() {
        String json = "[";
        bool first = true;
        auto scanDir = [&](const char* dirPath) {
            File dir = LittleFS.open(dirPath);
            if (!dir || !dir.isDirectory()) return;
            File f = dir.openNextFile();
            while (f) {
                if (!f.isDirectory()) {
                    String fp = String(f.path());
                    if (!fp.startsWith("/")) fp = String(dirPath) + "/" + fp;
                    fp.replace("//", "/");
                    if (fp != "/routine.txt" && fp != "/rec.wav") {
                        String fname = fp;
                        int slash = fname.lastIndexOf('/');
                        if (slash >= 0) fname = fname.substring(slash + 1);
                        if (!first) json += ",";
                        first = false;
                        json += "{\"name\":\"" + jsonEscape(fname) +
                                "\",\"path\":\"" + jsonEscape(fp) +
                                "\",\"size\":" + String(f.size()) +
                                ",\"pin\":" + String(pinsIsPinned(fp) ? "true" : "false") + "}";
                    }
                }
                f = dir.openNextFile();
            }
        };
        scanDir("/");
        scanDir("/formulas");
        json += "]";
        s_server.send(200, "application/json", json);
    });

    s_server.on("/api/pin", HTTP_POST, []() {
        if (s_server.hasArg("path")) pinsToggle(s_server.arg("path"));
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/api/delete", HTTP_POST, []() {
        if (s_server.hasArg("path")) {
            String p = s_server.arg("path");
            if (LittleFS.exists(p)) LittleFS.remove(p);
            pinsRemove(p);
        }
        s_server.send(200, "text/plain", "OK");
    });

    s_server.on("/upload", HTTP_POST,
        []() {
            if (s_uploadErr) {
                s_server.send(507, "text/plain", "Storage Full");
                return;
            }
            if (s_server.hasArg("pin") && s_server.arg("pin") == "1" && s_uploadPath.length() > 0) {
                if (!pinsIsPinned(s_uploadPath)) pinsToggle(s_uploadPath);
            }
            s_server.send(200, "text/plain", "OK");
        },
        []() {
            HTTPUpload& up = s_server.upload();
            if (up.status == UPLOAD_FILE_START) {
                s_uploadErr = false;
                String fname = s_server.hasArg("name") ? s_server.arg("name") : up.filename;
                fname.trim();
                fname.replace("/", "_");
                fname.replace("\\", "_");
                if (fname.length() == 0) fname = "upload.txt";
                s_uploadPath = "/" + fname;
                if (LittleFS.exists(s_uploadPath)) LittleFS.remove(s_uploadPath);
                s_uploadFile = LittleFS.open(s_uploadPath, "w");
                if (!s_uploadFile) s_uploadErr = true;
            } else if (up.status == UPLOAD_FILE_WRITE) {
                if (s_uploadFile && !s_uploadErr) {
                    if (s_uploadFile.write(up.buf, up.currentSize) != up.currentSize) {
                        s_uploadErr = true;
                    }
                }
            } else if (up.status == UPLOAD_FILE_END) {
                if (s_uploadFile) s_uploadFile.close();
                if (s_uploadErr && LittleFS.exists(s_uploadPath)) LittleFS.remove(s_uploadPath);
            }
        }
    );

    s_server.onNotFound([]() {
        if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
            s_server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
            s_server.send(302, "text/plain", "");
        } else {
            s_server.send(404, "text/plain", "Not Found");
        }
    });
}

static bool connectToWifi(const String& ssid, const String& pass, bool allowAutoOta = true) {
    uiDrawMessage("Wi-Fi", ("SSID: " + ssid).c_str(), "Connecting...", uiPrimary());
    uiDrawFooter("C:Cancel");
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());

    uint32_t start = millis();
    int dots = 0;
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < 12000) {
        if (halPollButtons() == BTN_C_SHORT) {
            WiFi.disconnect(true);
            return false;
        }
        gfx->fillRect(85, 40, 40, 8, uiBg());
        gfx->setCursor(85, 40);
        gfx->setTextColor(COL_GRAY, uiBg());
        for (int i = 0; i <= (dots % 3); i++) gfx->print(".");
        dots++;
        delay(250);
    }
    if (WiFi.status() == WL_CONNECTED) {
        uiDrawMessage("Wi-Fi", "Connected!", "Syncing live RTC time...", COL_GREEN);
        rtcSyncNTP(3500);
        if (allowAutoOta) {
            autoCheckGithubRelease();
        }
        return true;
    }
    return false;
}

bool wifiScanAndPick() {
    uiDrawMessage("Wi-Fi Scan", "Scanning networks...", "Please wait", uiPrimary());
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(100);
    int n = WiFi.scanNetworks();
    if (n <= 0) {
        WiFi.scanDelete();
        uiDrawMessage("Wi-Fi Scan", "No networks found", "Check router", COL_RED);
        delay(1200);
        return false;
    }
    if (n > 12) n = 12;

    int sel = 0;
    int top = 0;
    bool redraw = true;
    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Select Wi-Fi");
            for (int i = 0; i < 5 && (top + i) < n; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool active = (idx == sel);
                uint16_t bg = active ? uiPrimary() : bgMain;
                uint16_t fg = active ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);
                String s = WiFi.SSID(idx);
                if (s.length() > 19) s = s.substring(0, 19);
                gfx->print(s);
                gfx->setCursor(SCREEN_W - 26, y + 1);
                gfx->printf("%d", WiFi.RSSI(idx));
            }
            uiDrawFooter("A:Pick  B:Dn  H-C:Back");
        }
        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            sel = (sel + 1) % n;
            if (sel < top) top = sel;
            if (sel >= top + 5) top = sel - 4;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            sel = (sel + n - 1) % n;
            if (sel < top) top = sel;
            if (sel >= top + 5) top = sel - 4;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            WiFi.scanDelete();
            return false;
        } else if (ev == BTN_A_SHORT) {
            String pickedSsid = WiFi.SSID(sel);
            String pass = (pickedSsid == cfg.wifiSsid) ? cfg.wifiPass : "";
            if (WiFi.encryptionType(sel) != WIFI_AUTH_OPEN) {
                if (!uiKeyboardInput("Pass", pass, false)) {
                    redraw = true;
                    continue;
                }
            }
            if (connectToWifi(pickedSsid, pass, true)) {
                settingsSaveWifi(pickedSsid, pass);
                WiFi.scanDelete();
                halBeep(2000, 40);
                return true;
            } else {
                uiDrawMessage("Wi-Fi Error", "Connection failed!", "Check password", COL_RED);
                delay(1500);
                redraw = true;
            }
        }
        delay(15);
    }
}

static void runWebPortal(bool apMode) {
    g_sleepInhibit = true;
    if (apMode) {
        WiFi.mode(WIFI_AP);
        WiFi.softAP("StickStudy-AP", "12345678");
        delay(100);
        s_dns.start(53, "*", WiFi.softAPIP());
    }

    setupWebRoutes();
    s_server.begin();

    String ipStr = apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    uint16_t bgMain = uiBg();

    gfx->fillScreen(bgMain);
    uiDrawHeader(apMode ? "OTA: AP Mode" : "OTA: Wi-Fi");
    gfx->setTextSize(1);
    if (apMode) {
        gfx->setTextColor(uiPrimary(), bgMain);
        gfx->setCursor(4, 16);
        gfx->print("SSID: StickStudy-AP");
        gfx->setTextColor(uiText(), bgMain);
        gfx->setCursor(4, 27);
        gfx->print("PASS: 12345678");
    } else {
        gfx->setTextColor(uiPrimary(), bgMain);
        gfx->setCursor(4, 16);
        String s = "Net: " + cfg.wifiSsid;
        if (s.length() > 25) s = s.substring(0, 25);
        gfx->print(s);
        gfx->setTextColor(COL_GREEN, bgMain);
        gfx->setCursor(4, 27);
        gfx->print("Status: Connected");
    }

    gfx->drawRoundRect(3, 39, SCREEN_W - 6, 18, 3, uiPrimary());
    gfx->setTextColor(COL_YELLOW, bgMain);
    gfx->setCursor(8, 44);
    gfx->print("http://" + ipStr);

    gfx->setTextColor(COL_GRAY, bgMain);
    gfx->setCursor(4, 60);
    gfx->printf("Free FS: %u KB", (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));

    uiDrawFooter("Hold C: Stop & Exit");

    uint32_t lastRefresh = 0;
    while (true) {
        if (apMode) s_dns.processNextRequest();
        s_server.handleClient();

        if (millis() - lastRefresh > 2000) {
            lastRefresh = millis();
            uiDrawHeader(apMode ? "OTA: AP Mode" : "OTA: Wi-Fi");
            gfx->fillRect(4, 60, 152, 9, bgMain);
            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(4, 60);
            gfx->printf("Free FS: %u KB", (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024));
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) break;
        delay(5);
    }

    s_server.stop();
    if (apMode) {
        s_dns.stop();
        WiFi.softAPdisconnect(true);
    }
    g_sleepInhibit = false;
    halResetIdleTimer();
}

void wifiBootPrompt() {
    if (!cfg.bootWifiAsk || cfg.wifiSsid.length() == 0) return;

    uint16_t bgMain = uiBg();
    gfx->fillScreen(bgMain);
    uiDrawHeader("Saved Wi-Fi");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 18);
    gfx->print("Connect saved Wi-Fi?");
    gfx->setTextColor(uiPrimary(), bgMain);
    gfx->setCursor(6, 31);
    String s = cfg.wifiSsid;
    if (s.length() > 24) s = s.substring(0, 24);
    gfx->print(s);

    gfx->setTextColor(COL_GRAY, bgMain);
    gfx->setCursor(6, 46);
    gfx->print("A:Connect  B:Offline");
    gfx->setCursor(6, 57);
    gfx->print("C:Change Wi-Fi");
    uiDrawFooter("Auto-skip in 8s...");

    uint32_t start = millis();
    while (millis() - start < 8000) {
        BtnEvent ev = halPollButtons();
        if (ev == BTN_A_SHORT) {
            if (connectToWifi(cfg.wifiSsid, cfg.wifiPass, true)) {
                halBeep(2000, 35);
                uiDrawMessage("Wi-Fi", "Connected & Synced!", WiFi.localIP().toString().c_str(), COL_GREEN);
                delay(900);
            } else {
                uiDrawMessage("Wi-Fi", "Failed to connect", "Continuing offline", COL_RED);
                delay(1000);
            }
            return;
        } else if (ev == BTN_B_SHORT) {
            return;
        } else if (ev == BTN_C_SHORT) {
            wifiScanAndPick();
            return;
        }
        delay(15);
    }
}

void appOtaRun() {
    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        bool connected = (WiFi.status() == WL_CONNECTED);
        const char* items[7] = {
            connected ? "Open Wi-Fi WebUI" : "Connect My Wi-Fi",
            "Start AP Mode",
            "GitHub Update (Keep)",
            "GitHub Clean Update",
            "Change Wi-Fi / Pass",
            connected ? "Disconnect Wi-Fi" : "Back to Menu",
            "Back to Menu"
        };
        int count = connected ? 7 : 6;
        if (sel >= count) sel = 0;

        const int VISIBLE = 5;
        if (sel < top) top = sel;
        if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("OTA Uploader");
            for (int i = 0; i < VISIBLE && (top + i) < count; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(6, y + 1);
                gfx->print(items[idx]);
            }
            uiDrawFooter("A:Select B:Dn H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            sel = (sel + 1) % count;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            sel = (sel + count - 1) % count;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1400, 20);
            if (sel == 0) {
                if (WiFi.status() == WL_CONNECTED) runWebPortal(false);
                else if (cfg.wifiSsid.length() > 0 && connectToWifi(cfg.wifiSsid, cfg.wifiPass, true)) runWebPortal(false);
                else if (wifiScanAndPick()) runWebPortal(false);
            } else if (sel == 1) {
                runWebPortal(true);
            } else if (sel == 2) {
                if (uiConfirmDialog("GitHub Update", "Flash latest .bin?")) {
                    runGithubOtaUpdate(false);
                }
            } else if (sel == 3) {
                if (uiConfirmDialog("Clean FW Update", "Flash & wipe old files?")) {
                    runGithubOtaUpdate(true);
                }
            } else if (sel == 4) {
                if (wifiScanAndPick()) runWebPortal(false);
            } else if (connected && sel == 5) {
                WiFi.disconnect(true);
                WiFi.mode(WIFI_OFF);
                uiDrawMessage("Wi-Fi", "Disconnected", "Battery saved", COL_YELLOW);
                delay(700);
            } else {
                return;
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(15);
    }
}

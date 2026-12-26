
#include "ControlServer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cJSON.h>
#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <qrcodegen.h>

#include "DeviceName.h"
#include "Timezones.h"

static const char *TAG = "ControlServer";

// ---------------------------------------------------------------------------
// HTML page
// ---------------------------------------------------------------------------

static const char *CONTROL_HTML = R"html(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>IR Heat Pump</title>
<style>
  :root { --bg:#f6f7f9; --card:#fff; --fg:#1d2329; --muted:#6b7480; --line:#e2e5e9; --accent:#2f6fde;
          --heat:#d9541e; --cool:#2f7fd9; --hum:#3aa0a8; --on:#1a8a3a; --danger:#c0392b; }
  @media (prefers-color-scheme: dark) {
    :root { --bg:#14171a; --card:#1e2226; --fg:#e7eaee; --muted:#9aa3ad; --line:#30363d; --accent:#5b8ff0;
            --heat:#f07a45; --cool:#5aa0f0; --hum:#5cc3cb; --on:#45c26a; --danger:#e8675a; }
  }
  * { box-sizing:border-box; }
  body { font-family:system-ui,-apple-system,Segoe UI,sans-serif; background:var(--bg); color:var(--fg);
         max-width:720px; margin:0 auto; padding:16px; }
  h1 { font-size:1.3em; margin:4px 0 16px; display:flex; justify-content:space-between; align-items:center;
       flex-wrap:wrap; gap:4px 14px; }
  h1 a { font-size:0.6em; font-weight:normal; color:var(--accent); text-decoration:none; }
  h2 { font-size:1em; margin:0 0 12px; color:var(--muted); font-weight:600; text-transform:uppercase; letter-spacing:.04em; }
  .card { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:16px; margin-bottom:16px; }
  .row { display:flex; align-items:center; gap:10px; flex-wrap:wrap; margin:10px 0; }
  .muted { color:var(--muted); font-size:0.9em; }
  button, select, input { font:inherit; padding:8px 14px; border-radius:8px; border:1px solid var(--line);
                   background:var(--bg); color:var(--fg); cursor:pointer; }
  input { cursor:text; flex:1; min-width:0; max-width:320px; }
  button:hover { border-color:var(--accent); }
  button.sel { background:var(--accent); border-color:var(--accent); color:#fff; }
  button.danger { color:var(--danger); }
  .seg { display:flex; flex-wrap:wrap; gap:6px; }
  .big { display:flex; align-items:center; gap:14px; }
  .sp { font-size:3em; font-weight:300; min-width:2.6em; text-align:center; font-variant-numeric:tabular-nums; }
  .sp small { font-size:0.4em; color:var(--muted); }
  .round { width:46px; height:46px; border-radius:50%; font-size:1.4em; padding:0; }
  .power { font-weight:600; }
  .power.on { background:var(--on); border-color:var(--on); color:#fff; }
  .room { margin-left:auto; text-align:right; }
  .room .t { font-size:1.8em; font-variant-numeric:tabular-nums; }
  .badge { font-size:0.75em; padding:2px 6px; border-radius:6px; border:1px solid var(--line); color:var(--muted); }
  .grid { display:grid; grid-template-columns:auto 1fr; gap:4px 16px; font-size:0.9em; }
  .grid div:nth-child(odd) { color:var(--muted); }
  table { border-collapse:collapse; width:100%; font-size:0.9em; }
  td { padding:5px 8px 5px 0; border-bottom:1px solid var(--line); vertical-align:top; }
  td:first-child { white-space:nowrap; color:var(--muted); }
  canvas { display:block; width:100%; height:220px; }
  .legend { display:flex; gap:14px; font-size:0.8em; color:var(--muted); flex-wrap:wrap; }
  .legend i { display:inline-block; width:12px; height:3px; vertical-align:middle; margin-right:4px; }
  code { font-size:0.85em; word-break:break-all; }
  #msg { min-height:1.2em; }
  #offline { display:none; position:sticky; top:8px; z-index:1; border-color:var(--danger); color:var(--danger); padding:10px 16px; }
  .pair { display:flex; gap:20px; align-items:center; flex-wrap:wrap; }
  .qr { background:#fff; padding:10px; border-radius:8px; line-height:0; }
  .qr svg { width:180px; height:180px; display:block; }
  .hkcode { font:600 1.9em ui-monospace,Menlo,Consolas,monospace; letter-spacing:.06em; }
  h1 .links { display:flex; gap:14px; white-space:nowrap; }
  #name { overflow-wrap:anywhere; }
</style>
</head>
<body>
<h1><span id="name">IR Heat Pump</span> <span class="links"><a href="/logs">Device log</a><a href="/update">Firmware update &rarr;</a></span></h1>

<div class="card" id="offline"></div>

<div class="card" id="hk-card" style="display:none">
  <h2>Add to HomeKit</h2>
  <div class="pair">
    <div class="qr" id="hk-qr"></div>
    <div>
      <div class="muted">Setup code</div>
      <div class="hkcode" id="hk-code">--</div>
      <p class="muted">In the Home app tap <b>+</b>, <b>Add Accessory</b>, and scan the code, or tap
      <b>More options</b> and type the setup code.</p>
      <div class="row" id="hk-closed" style="display:none">
        <span class="muted">The pairing window has closed.</span>
        <button onclick="act('pairing_open')">Open pairing</button>
      </div>
    </div>
  </div>
</div>

<div class="card">
  <div class="row">
    <button id="power" class="power" onclick="send({power:!S.power})">--</button>
    <span class="badge" id="brand">--</span>
    <div class="room">
      <div class="t"><span id="rt">--</span>&deg;</div>
      <div class="muted"><span id="rhw"><span id="rh">--</span>% RH</span> <span id="mock" class="badge" style="display:none">simulated</span></div>
    </div>
  </div>
  <div class="row big">
    <button class="round" onclick="bump(-1)">&minus;</button>
    <div class="sp"><span id="sp">--</span>&deg;<br><small>set point</small></div>
    <button class="round" onclick="bump(1)">+</button>
  </div>
  <div class="row"><span class="muted" style="min-width:44px">Mode</span>
    <div class="seg" id="modes"></div></div>
  <div class="row"><span class="muted" style="min-width:44px">Fan</span>
    <div class="seg" id="fans"></div></div>
  <div class="row"><span class="muted" style="min-width:44px">Swing</span>
    <div class="seg"><button id="sw0" onclick="send({swing:false})">Off</button><button id="sw1" onclick="send({swing:true})">On</button></div>
    <button style="margin-left:auto" onclick="send({resend:true})" title="Send the current settings to the unit again">Resend</button>
  </div>
  <div id="msg" class="muted"></div>
</div>

<div class="card">
  <h2>Room trend</h2>
  <div class="row" style="margin-top:0">
    <div class="seg" id="ranges"></div>
    <div class="legend" style="margin-left:auto">
      <span><i style="background:var(--heat)"></i>room</span>
      <span><i style="background:var(--fg);opacity:.5"></i>set point</span>
      <span><i style="background:var(--hum)"></i>humidity</span>
    </div>
  </div>
  <canvas id="chart"></canvas>
  <div class="row"><span class="muted" id="trend-info"></span>
    <button class="danger" style="margin-left:auto" onclick="clearTrend()">Clear trend</button></div>
</div>

<div class="card">
  <h2>Event log</h2>
  <table><tbody id="log"><tr><td colspan="2">Loading...</td></tr></tbody></table>
  <div class="row"><button class="danger" style="margin-left:auto" onclick="clearLog()">Clear log</button></div>
</div>

<div class="card">
  <h2>Settings</h2>
  <div class="row"><label class="muted" style="min-width:90px" for="cfg-name">Device name</label>
    <input id="cfg-name" maxlength="40" placeholder="IR Heat Pump" autocomplete="off"></div>
  <div class="row"><span class="muted" style="min-width:90px">Connection</span><select id="cfg-link" onchange="linkChanged()">
    <option value="ir">Infrared</option><option value="s21">Daikin S21 (wired)</option></select></div>
  <div class="row"><span class="muted" style="min-width:90px">IR brand</span><select id="cfg-brand"></select></div>
  <div class="row"><span class="muted" style="min-width:90px">Timezone</span><select id="cfg-tz"></select></div>
  <div class="row"><button onclick="saveConfig()">Save</button><span id="cfg-msg" class="muted"></span></div>
</div>

<div class="card" id="s21-card" style="display:none">
  <h2>Daikin S21</h2>
  <div class="grid">
    <div>Status</div><div id="u-st">--</div>
    <div>Last reply</div><div id="u-seen">--</div>
    <div>Protocol</div><div id="u-ver">--</div>
    <div>Inside</div><div id="u-in">--</div>
    <div>Outside</div><div id="u-out">--</div>
    <div>Humidity</div><div id="u-hum">--</div>
    <div>Compressor</div><div id="u-comp">--</div>
    <div>Errors</div><div id="u-err">--</div>
    <div>Last G1 / G5</div><div><code id="u-raw">--</code></div>
  </div>
  <p class="muted" style="margin-bottom:0">The unit is polled every 2 s, so changes made with its own remote show
  up here and in HomeKit. &ldquo;No reply&rdquo; means check the S21 cable.</p>
</div>

<div class="card" id="ir-card">
  <h2>IR receiver</h2>
  <div class="grid">
    <div>Last capture</div><div id="rx-ts">none yet</div>
    <div>Result</div><div id="rx-res">--</div>
    <div>Frame bytes</div><div><code id="rx-hex">--</code></div>
  </div>
  <p class="muted" style="margin-bottom:0">Press a button on the original remote to sync settings. If the result says
  &ldquo;not recognised&rdquo;, check the brand setting above.</p>
</div>

<div class="card">
  <h2>Device</h2>
  <div class="grid">
    <div>Firmware</div><div id="d-ver">--</div>
    <div>IP / signal</div><div id="d-net">--</div>
    <div>HomeKit</div><div id="d-hk">--</div>
    <div>Uptime</div><div id="d-up">--</div>
    <div>Free memory</div><div id="d-heap">--</div>
  </div>
  <div class="row">
    <button onclick="act('reboot','Reboot the device?')">Reboot</button>
    <button class="danger" onclick="act('wifi_reset','Forget WiFi? The device restarts in WiFi setup mode.')">Reset WiFi</button>
    <button class="danger" onclick="act('pairing_reset','Remove all HomeKit pairings?')">Reset HomeKit</button>
    <button class="danger" onclick="act('factory_reset','Erase all settings, WiFi and HomeKit pairings?')">Factory reset</button>
  </div>
</div>

<script>
const MODES = ['auto','heat','cool','dry','fan'];
const MODE_LABEL = {auto:'Auto',heat:'Heat',cool:'Cool',dry:'Dry',fan:'Fan'};
const SRC = {0:'System',1:'HomeKit',2:'Web',3:'Remote',4:'Unit',255:'Device'};
const EVT = {1:'Sent',2:'Synced',3:'Brand set',4:'WiFi reset',5:'Factory reset',6:'HomeKit pairings reset',
             7:'S21: no reply from the unit',8:'S21: unit replying again',9:'Connection set',
             10:'Boot',11:'Crash',12:'Firmware updated'};
const RST = {1:'power on',2:'reset pin',3:'software',4:'panic',5:'interrupt watchdog',6:'task watchdog',
             7:'watchdog',8:'deep sleep',9:'brownout',10:'SDIO'};
let S = {}, spTimer = null, range = 24, trendData = [];

const $ = id => document.getElementById(id);
const pad = n => String(n).padStart(2,'0');
function fmtDate(ts) { const d = new Date(ts*1000);
  return d.getFullYear()+'-'+pad(d.getMonth()+1)+'-'+pad(d.getDate())+' '+pad(d.getHours())+':'+pad(d.getMinutes()); }
function flash(t) { $('msg').textContent = t; setTimeout(() => { if ($('msg').textContent === t) $('msg').textContent = ''; }, 3000); }

// Requests go one at a time, so a page needs a single connection to the device, and each has a time limit, so one lost
// request can't stop the page updating.
let queue = Promise.resolve();
function request(url, opt) {
  const run = async () => {
    const ac = new AbortController(), t = setTimeout(() => ac.abort(), 5000);
    try {
      const r = await fetch(url, Object.assign({cache:'no-store', signal:ac.signal}, opt));
      const text = await r.text();
      if (!r.ok) throw new Error(text || 'error ' + r.status);
      return text;
    } catch (e) {
      throw e.name === 'AbortError' || e instanceof TypeError ? new Error('no answer from the device') : e;
    } finally { clearTimeout(t); }
  };
  const p = queue.then(run);
  queue = p.catch(() => {});
  return p;
}
const getJson = url => request(url).then(JSON.parse);
const post = (url, body) =>
  request(url, {method:'POST', headers:{'Content-Type':'application/json'}, body: body ? JSON.stringify(body) : ''});

function buildButtons() {
  $('modes').innerHTML = MODES.map(m => '<button id="m-'+m+'" onclick="send({mode:\''+m+'\'})">'+MODE_LABEL[m]+'</button>').join('');
  let f = '<button id="f-0" onclick="send({fan:0})">Auto</button>';
  for (let i = 1; i <= 5; i++) f += '<button id="f-'+i+'" onclick="send({fan:'+i+'})">'+i+'</button>';
  $('fans').innerHTML = f;
  $('ranges').innerHTML = [[24,'24 h'],[72,'3 days'],[0,'All']].map(r =>
    '<button id="r-'+r[0]+'" onclick="setRange('+r[0]+')">'+r[1]+'</button>').join('');
}

function render() {
  const p = $('power');
  p.textContent = S.power ? 'ON' : 'OFF';
  p.className = 'power' + (S.power ? ' on' : '');
  if (!spTimer) $('sp').textContent = S.temp;
  MODES.forEach(m => $('m-'+m).className = S.mode === m ? 'sel' : '');
  for (let i = 0; i <= 5; i++) $('f-'+i).className = S.fan === i ? 'sel' : '';
  $('sw0').className = S.swing ? '' : 'sel';
  $('sw1').className = S.swing ? 'sel' : '';
  const s21 = S.link === 's21';
  $('brand').textContent = s21 ? 'Daikin S21' : S.brand;
  $('ir-card').style.display = s21 ? 'none' : '';
  $('s21-card').style.display = s21 ? '' : 'none';
  if (s21) {
    const u = S.unit || {}, deg = v => v !== undefined ? v.toFixed(1) + '°' : '--';
    $('u-st').textContent = u.online ? 'connected' : 'no reply';
    $('u-seen').textContent = u.seen ? fmtDate(u.seen) : 'never';
    $('u-ver').textContent = (u.ver >= 0 ? (u.ver / 100).toFixed(2) : 'unknown') + (u.model ? ', model code ' + u.model : '');
    $('u-in').textContent = deg(u.in);
    $('u-out').textContent = deg(u.out);
    $('u-hum').textContent = u.hum !== undefined ? u.hum + '%' : '--';
    $('u-comp').textContent = u.comp !== undefined ? u.comp + ' Hz' : '--';
    $('u-err').textContent = u.errors !== undefined ? u.errors : '--';
    $('u-raw').textContent = u.raw || '--';
  }
  $('rt').textContent = S.room_temp !== undefined ? S.room_temp.toFixed(1) : '--';
  $('rh').textContent = S.humidity !== undefined ? Math.round(S.humidity) : '--';
  $('rhw').style.display = S.humidity !== undefined ? '' : 'none';
  $('mock').style.display = S.sensor_mock ? '' : 'none';
  $('d-ver').textContent = S.version;
  $('d-net').textContent = (S.ip || 'not connected') + (S.rssi ? '  (' + S.rssi + ' dBm)' : '');
  $('d-hk').textContent = S.paired ? 'paired' : 'not paired';
  const u = S.uptime; $('d-up').textContent = Math.floor(u/86400)+'d '+Math.floor(u%86400/3600)+'h '+Math.floor(u%3600/60)+'m';
  $('d-heap').textContent = Math.round(S.heap/1024) + ' KB';
  const rx = S.rx || {};
  $('rx-ts').textContent = rx.ts ? fmtDate(rx.ts) + ' (' + rx.pulses + ' pulses)' : 'none yet';
  $('rx-res').textContent = rx.ts ? (rx.decoded ? 'decoded as ' + S.brand : 'not recognised as ' + S.brand) : '--';
  $('rx-hex').textContent = rx.hex || '--';
}

function refresh() {
  return getJson('/api/status').then(d => { S = d; render(); });
}

function send(body) {
  return post('/api/control', body).then(flash, e => flash('Not sent: ' + e.message)).then(() => kick(refresh));
}

function bump(dir) {
  let v = parseInt($('sp').textContent) || S.temp;
  v = Math.max(S.min, Math.min(S.max, v + dir));
  $('sp').textContent = v;
  clearTimeout(spTimer);
  spTimer = setTimeout(() => { spTimer = null; send({temp:v}); }, 700);
}

function stateText(v) {
  const p = (v>>15)&1, m = MODES[(v>>12)&7] || '?', t = (v>>6)&63, f = (v>>3)&7, s = v&1;
  if (!p) return 'off';
  return MODE_LABEL[m] + ' ' + t + '°, fan ' + (f ? f : 'auto') + (s ? ', swing' : '');
}

function refreshLog() {
  return getJson('/api/log').then(list => {
    const tb = $('log');
    if (!list.length) { tb.innerHTML = '<tr><td colspan="2">No events yet</td></tr>'; return; }
    tb.innerHTML = list.slice(0, 60).map(e => {
      let d = (EVT[e.type] || 'event ' + e.type);
      if (e.type === 1 || e.type === 2) d += ' (' + (SRC[e.ch] || e.ch) + '): ' + stateText(e.val);
      else if (e.type === 3) d += ': ' + (e.val ? 'Daikin' : 'Toshiba');
      else if (e.type === 9) d += ': ' + (e.val ? 'Daikin S21' : 'Infrared');
      else if (e.type === 10 || e.type === 11) d += ' (' + (RST[e.val] || 'reason ' + e.val) + ')';
      else if (e.type === 12 && e.val) d += ' to v' + Math.floor(e.val/10000) + '.' + Math.floor(e.val%10000/100) + '.' + (e.val%100);
      return '<tr><td>' + (e.ts > 1577836800 ? fmtDate(e.ts) : '--') + '</td><td>' + d + '</td></tr>';
    }).join('');
  });
}

const failed = e => flash('Failed: ' + e.message);
function clearLog() { if (confirm('Clear the event log?')) post('/api/log/clear').then(() => kick(refreshLog), failed); }

function setRange(h) { range = h; [24,72,0].forEach(r => $('r-'+r).className = r === h ? 'sel' : ''); drawChart(); }

function loadTrend() {
  return getJson('/api/trend').then(d => { trendData = d; drawChart(); });
}

function clearTrend() { if (confirm('Clear the trend history?')) post('/api/trend/clear').then(() => kick(loadTrend), failed); }

function drawChart() {
  const cv = $('chart'), css = getComputedStyle(document.documentElement);
  const col = n => css.getPropertyValue(n).trim();
  const dpr = window.devicePixelRatio || 1, W = cv.clientWidth, H = cv.clientHeight;
  cv.width = W * dpr; cv.height = H * dpr;
  const c = cv.getContext('2d'); c.scale(dpr, dpr); c.clearRect(0, 0, W, H);
  c.font = '11px system-ui,sans-serif';

  const now = Date.now() / 1000;
  const pts = trendData.filter(e => !range || e.ts >= now - range * 3600);
  $('trend-info').textContent = trendData.length + ' samples every 30 min' + (trendData.length ? ', since ' + fmtDate(trendData[0].ts) : '');
  if (pts.length < 2) {
    c.fillStyle = col('--muted'); c.textAlign = 'center';
    c.fillText(trendData.length ? 'Not enough data in this range' : 'No trend data yet (first sample after 30 min)', W/2, H/2);
    return;
  }
  const ml = 34, mr = 34, mt = 8, mb = 22, cw = W - ml - mr, ch = H - mt - mb;
  const t0 = pts[0].ts, t1 = pts[pts.length-1].ts, tr = (t1 - t0) || 1;
  const X = ts => ml + (ts - t0) / tr * cw;

  const temps = [];
  pts.forEach(e => { if (e.t !== undefined) temps.push(e.t/10); if (e.p) temps.push(e.sp); });
  let lo = Math.floor((Math.min(...temps) - 1) / 2) * 2, hi = Math.ceil((Math.max(...temps) + 1) / 2) * 2;
  if (hi - lo < 6) hi = lo + 6;
  const Y = t => mt + ch * (1 - (t - lo) / (hi - lo));
  const YH = h => mt + ch * (1 - h / 100);

  // Shade periods when the heat pump was on, tinted by mode
  for (let i = 0; i < pts.length - 1; i++) {
    const e = pts[i]; if (!e.p) continue;
    c.fillStyle = e.m === 1 ? col('--heat') : e.m === 2 ? col('--cool') : col('--muted');
    c.globalAlpha = 0.10; c.fillRect(X(e.ts), mt, X(pts[i+1].ts) - X(e.ts), ch); c.globalAlpha = 1;
  }
  // Grid and axes
  c.strokeStyle = col('--line'); c.lineWidth = 1; c.fillStyle = col('--muted');
  for (let i = 0; i <= 4; i++) {
    const y = mt + ch * i / 4; c.beginPath(); c.moveTo(ml, y); c.lineTo(ml + cw, y); c.stroke();
    c.textAlign = 'right'; c.fillText((hi - (hi - lo) * i / 4).toFixed(0) + '°', ml - 4, y + 4);
    c.textAlign = 'left'; c.fillText((100 - 25 * i) + '%', ml + cw + 4, y + 4);
  }
  c.textAlign = 'center';
  const nl = Math.max(2, Math.min(6, Math.floor(cw / 90)));
  for (let i = 0; i <= nl; i++) {
    const ts = t0 + tr * i / nl, d = new Date(ts * 1000);
    const lbl = tr > 2 * 86400 ? pad(d.getDate()) + '/' + pad(d.getMonth()+1) : pad(d.getHours()) + ':' + pad(d.getMinutes());
    c.fillText(lbl, X(ts), H - 6);
  }
  function line(sel, y, color, width, dash, step) {
    c.strokeStyle = color; c.lineWidth = width; c.setLineDash(dash); c.beginPath();
    let started = false, prevY = 0;
    pts.forEach(e => {
      const v = sel(e);
      if (v === undefined) { started = false; return; }
      const x = X(e.ts), yy = y(v);
      if (!started) { c.moveTo(x, yy); started = true; }
      else { if (step) c.lineTo(x, prevY); c.lineTo(x, yy); }
      prevY = yy;
    });
    c.stroke(); c.setLineDash([]);
  }
  line(e => e.h, YH, col('--hum'), 1.5, [], false);
  line(e => e.p ? e.sp : undefined, Y, col('--fg'), 1.5, [5, 4], true);
  line(e => e.t !== undefined ? e.t / 10 : undefined, Y, col('--heat'), 2.2, [], false);
}

function loadConfig() {
  return getJson('/api/config').then(d => {
    $('cfg-name').value = d.name;
    $('name').textContent = document.title = d.name || 'IR Heat Pump';
    $('cfg-brand').innerHTML = d.brands.map(b => '<option value="'+b+'">'+b[0].toUpperCase()+b.slice(1)+'</option>').join('');
    $('cfg-brand').value = d.brand;
    $('cfg-link').value = d.link;
    linkChanged();
    $('cfg-tz').innerHTML = d.tzs.map((n, i) => '<option value="'+i+'">'+n+'</option>').join('');
    $('cfg-tz').value = d.tz;
  });
}

function linkChanged() { $('cfg-brand').disabled = $('cfg-link').value === 's21'; }

function saveConfig() {
  post('/api/config', {name: $('cfg-name').value, link: $('cfg-link').value, brand: $('cfg-brand').value, tz: parseInt($('cfg-tz').value)})
    .then(JSON.parse)
    .then(d => {
      $('cfg-msg').textContent = d.reboot ? 'Saved. Reboot the device to apply it.' : 'Saved';
      kick(refresh);
      kick(loadConfig);
    })
    .catch(e => { $('cfg-msg').textContent = 'Not saved: ' + e.message; kick(loadConfig); });
}

function act(name, question) {
  if (question && !confirm(question)) return;
  post('/api/action/' + name).then(t => { flash(t); kick(loadPairing); }, failed);
}

let pairShown = '';
function loadPairing() {
  return getJson('/api/pairing').then(p => {
    $('hk-card').style.display = p.paired || !p.code ? 'none' : '';
    if (p.paired || !p.code) return;
    $('hk-code').textContent = p.code;
    $('hk-closed').style.display = p.open ? 'none' : '';
    if (pairShown === p.code || !p.qr) return;
    pairShown = p.code;
    const n = p.qr.length, q = 2;
    let d = '';
    p.qr.forEach((row, y) => { for (let x = 0; x < n; x++) if (row[x] === '1') d += 'M' + (x+q) + ' ' + (y+q) + 'h1v1h-1z'; });
    $('hk-qr').innerHTML = '<svg viewBox="0 0 ' + (n+2*q) + ' ' + (n+2*q) + '" shape-rendering="crispEdges">' +
      '<path fill="#000" d="' + d + '"/></svg>';
  });
}

// What to fetch and how often (seconds), most important first. A failed one is tried again after 2 s; while the status
// itself fails, nothing else is asked for.
const JOBS = [
  {f:refresh, every:3},
  {f:loadConfig, every:Infinity},
  {f:loadPairing, every:5, when:() => !S.paired || $('hk-card').style.display === ''},
  {f:refreshLog, every:15},
  {f:loadTrend, every:300},
];
JOBS.forEach(j => j.due = 0);
function kick(f) { JOBS.find(j => j.f === f).due = 0; }

let fails = 0, lastOk = 0;
function showOnline(ok) {
  if (ok) { fails = 0; lastOk = Date.now(); } else fails++;
  $('offline').style.display = fails > 1 ? 'block' : 'none';
  $('offline').textContent = 'No answer from the device' + (lastOk ? ' since ' + new Date(lastOk).toLocaleTimeString() : '') +
    '. Trying again...';
}

async function poll() {
  for (;;) {
    const j = document.hidden ? null : JOBS.find(j => Date.now() >= j.due && (!j.when || j.when()));
    if (!j) { await new Promise(r => setTimeout(r, 200)); continue; }
    j.due = Date.now() + j.every * 1000;
    let ok = true;
    try { await j.f(); } catch (e) { ok = false; console.warn(e); }
    const status = j.f === refresh;
    if (status) showOnline(ok);
    if (!ok) {
      j.due = Date.now() + 2000;
      if (status) await new Promise(r => setTimeout(r, 2000));
    }
  }
}

buildButtons();
setRange(24);
poll();
document.addEventListener('visibilitychange', () => { if (!document.hidden) kick(refresh); });
window.addEventListener('resize', drawChart);
</script>
</body>
</html>)html";

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static ControlServer *server_from_req(httpd_req_t *req)
{
    return reinterpret_cast<ControlServer *>(req->user_ctx);
}

static const char *const MODE_KEYS[] = {"auto", "heat", "cool", "dry", "fan"};

static bool parse_mode(const char *s, AcMode *out)
{
    for (int i = 0; i < 5; i++)
        if (!strcmp(s, MODE_KEYS[i]))
        {
            *out = (AcMode)i;
            return true;
        }
    return false;
}

static const char *brand_key(AcBrand b)
{
    return b == AcBrand::Daikin ? "daikin" : "toshiba";
}

static cJSON *read_json(httpd_req_t *req)
{
    char body[256];
    if (req->content_len <= 0 || req->content_len >= (int)sizeof(body))
        return nullptr;
    int len = httpd_req_recv(req, body, req->content_len);
    if (len <= 0)
        return nullptr;
    body[len] = '\0';
    return cJSON_Parse(body);
}

// Run an action shortly after replying so the response reaches the browser first
static std::function<void()> s_later_fn;
static esp_timer_handle_t    s_later_timer = nullptr;

static void run_later(std::function<void()> fn, int ms)
{
    if (!fn)
        return;
    s_later_fn = fn;
    if (!s_later_timer)
    {
        esp_timer_create_args_t args = {};
        args.callback                = [](void *) { if (s_later_fn) s_later_fn(); };
        args.dispatch_method         = ESP_TIMER_TASK;
        args.name                    = "web_action";
        esp_timer_create(&args, &s_later_timer);
    }
    esp_timer_stop(s_later_timer);
    esp_timer_start_once(s_later_timer, (uint64_t)ms * 1000);
}

// ---------------------------------------------------------------------------
// Server lifecycle
// ---------------------------------------------------------------------------

void ControlServer::start(httpd_handle_t server)
{
    m_server = server;

    httpd_uri_t uris[] = {
        {"/control", HTTP_GET, page_handler, this},
        {"/api/status", HTTP_GET, status_handler, this},
        {"/api/control", HTTP_POST, control_handler, this},
        {"/api/config", HTTP_GET, config_get_handler, this},
        {"/api/config", HTTP_POST, config_set_handler, this},
        {"/api/trend", HTTP_GET, trend_handler, this},
        {"/api/trend/clear", HTTP_POST, trend_clear_handler, this},
        {"/api/log", HTTP_GET, log_handler, this},
        {"/api/log/clear", HTTP_POST, log_clear_handler, this},
        {"/api/action/reboot", HTTP_POST, action_handler, this},
        {"/api/action/wifi_reset", HTTP_POST, action_handler, this},
        {"/api/action/pairing_reset", HTTP_POST, action_handler, this},
        {"/api/action/factory_reset", HTTP_POST, action_handler, this},
        {"/api/action/pairing_open", HTTP_POST, action_handler, this},
        {"/api/pairing", HTTP_GET, pairing_handler, this},
    };
    for (auto &u : uris)
        if (httpd_register_uri_handler(m_server, &u) != ESP_OK)
            ESP_LOGE(TAG, "Failed to register %s", u.uri);

    ESP_LOGI(TAG, "Control page registered at /control");
}

// ---------------------------------------------------------------------------
// Handlers
// ---------------------------------------------------------------------------

esp_err_t ControlServer::page_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store"); // a new firmware may bring a new page
    return httpd_resp_sendstr(req, CONTROL_HTML);
}

esp_err_t ControlServer::status_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    if (!s->heatpump)
        return httpd_resp_send_500(req);

    AcState           st    = s->heatpump->state();
    const AcProtocol &proto = s->heatpump->protocol();
    HeatPump::RxInfo  rx    = s->heatpump->lastRx();

    const bool s21 = s->heatpump->link() == HeatPump::Link::S21;

    char buf[1400];
    int  n = snprintf(buf, sizeof(buf),
                      "{\"power\":%s,\"mode\":\"%s\",\"temp\":%d,\"fan\":%d,\"swing\":%s,"
                      "\"link\":\"%s\",\"brand\":\"%s\",\"min\":%d,\"max\":%d",
                      st.power ? "true" : "false", MODE_KEYS[(int)st.mode % 5], st.temp, st.fan,
                      st.swing ? "true" : "false", s21 ? "s21" : "ir", acBrandName(s->heatpump->brand()),
                      proto.minTemp(), proto.maxTemp());

    if (s21)
    {
        HeatPump::UnitInfo u = s->heatpump->unitInfo();
        n += snprintf(buf + n, sizeof(buf) - n,
                      ",\"unit\":{\"online\":%s,\"seen\":%lu,\"ver\":%d,\"model\":\"%s\",\"errors\":%lu,"
                      "\"raw\":\"%.60s\"",
                      u.online ? "true" : "false", (unsigned long)u.last_seen, u.version, u.model,
                      (unsigned long)u.errors, u.raw.c_str());
        if (u.has_inside)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"in\":%.1f", u.inside);
        if (u.has_outside)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"out\":%.1f", u.outside);
        if (u.has_humidity)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"hum\":%u", u.humidity);
        if (u.has_compressor)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"comp\":%u", u.compressor);
        n += snprintf(buf + n, sizeof(buf) - n, "}");
    }

    if (s->room)
    {
        Room r = s->room();
        if (r.has_temp)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"room_temp\":%.1f", r.temp_c);
        if (r.has_hum)
            n += snprintf(buf + n, sizeof(buf) - n, ",\"humidity\":%.0f", r.rh_pct);
        n += snprintf(buf + n, sizeof(buf) - n, ",\"sensor_mock\":%s", r.mock ? "true" : "false");
    }

    char ip[16] = "";
    if (s->ip_addr)
        s->ip_addr(ip, sizeof(ip));
    wifi_ap_record_t ap;
    int              rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    n += snprintf(buf + n, sizeof(buf) - n,
                  ",\"ip\":\"%s\",\"rssi\":%d,\"paired\":%s,\"version\":\"%s\",\"uptime\":%lu,\"heap\":%lu", ip, rssi,
                  (s->hap_paired && s->hap_paired()) ? "true" : "false", esp_app_get_description()->version,
                  (unsigned long)(esp_timer_get_time() / 1000000), (unsigned long)esp_get_free_heap_size());

    n += snprintf(buf + n, sizeof(buf) - n, ",\"rx\":{\"ts\":%lu,\"decoded\":%s,\"pulses\":%u,\"hex\":\"%.200s\"}}",
                  (unsigned long)rx.ts, rx.decoded ? "true" : "false", (unsigned)rx.pulses, rx.hex.c_str());

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, n < (int)sizeof(buf) ? n : (int)sizeof(buf) - 1);
}

esp_err_t ControlServer::control_handler(httpd_req_t *req)
{
    ControlServer *s    = server_from_req(req);
    cJSON         *root = read_json(req);
    if (!root || !s->heatpump)
    {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "resend")))
    {
        cJSON_Delete(root);
        s->heatpump->resend();
        httpd_resp_sendstr(req, "Sending again");
        return ESP_OK;
    }

    const char *err = nullptr;
    s->heatpump->update(
        [&](AcState &st)
        {
            cJSON *v = cJSON_GetObjectItem(root, "power");
            if (cJSON_IsBool(v))
                st.power = cJSON_IsTrue(v);
            v = cJSON_GetObjectItem(root, "mode");
            if (cJSON_IsString(v))
            {
                AcMode m;
                if (parse_mode(v->valuestring, &m))
                {
                    st.mode  = m;
                    st.power = true; // picking a mode turns the unit on, like the remote
                }
                else
                    err = "Unknown mode";
            }
            v = cJSON_GetObjectItem(root, "temp");
            if (cJSON_IsNumber(v))
                st.temp = (uint8_t)v->valueint;
            v = cJSON_GetObjectItem(root, "fan");
            if (cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint <= AC_FAN_MAX)
                st.fan = (uint8_t)v->valueint;
            v = cJSON_GetObjectItem(root, "swing");
            if (cJSON_IsBool(v))
                st.swing = cJSON_IsTrue(v);
        },
        HeatPump::Source::Web);
    cJSON_Delete(root);

    if (err)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err);
        return ESP_FAIL;
    }
    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

esp_err_t ControlServer::config_get_handler(httpd_req_t *req)
{
    ControlServer *s    = server_from_req(req);
    cJSON         *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "name", devname::saved().c_str());
    cJSON_AddStringToObject(root, "link",
                            s->heatpump && s->heatpump->savedLink() == HeatPump::Link::S21 ? "s21" : "ir");
    cJSON_AddStringToObject(root, "brand", s->heatpump ? brand_key(s->heatpump->brand()) : "toshiba");
    cJSON *brands = cJSON_AddArrayToObject(root, "brands");
    cJSON_AddItemToArray(brands, cJSON_CreateString("toshiba"));
    cJSON_AddItemToArray(brands, cJSON_CreateString("daikin"));
    cJSON_AddNumberToObject(root, "tz", timezone_load());
    cJSON *tzs = cJSON_AddArrayToObject(root, "tzs");
    for (int i = 0; i < timezone_count(); i++)
        cJSON_AddItemToArray(tzs, cJSON_CreateString(timezone_name(i)));

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, out ? out : "{}");
    free(out);
    return ESP_OK;
}

esp_err_t ControlServer::config_set_handler(httpd_req_t *req)
{
    ControlServer *s    = server_from_req(req);
    cJSON         *root = read_json(req);
    if (!root)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    // Check every field before applying any: a bad value is rejected, never mapped to a default. A wrong
    // connection setting cuts the controller off from the unit after the next reboot.
    const char    *err   = nullptr;
    cJSON         *jname = cJSON_GetObjectItem(root, "name");
    cJSON         *jlink = cJSON_GetObjectItem(root, "link");
    cJSON         *jbr   = cJSON_GetObjectItem(root, "brand");
    cJSON         *jtz   = cJSON_GetObjectItem(root, "tz");
    HeatPump::Link link  = HeatPump::Link::Ir;
    AcBrand        brand = AcBrand::Toshiba;
    std::string    name;
    if (jname)
    {
        if (cJSON_IsString(jname))
        {
            name = jname->valuestring;
            err  = devname::check(name);
        }
        else
            err = "name must be text";
    }
    if (jlink && !err)
    {
        if (cJSON_IsString(jlink) && !strcmp(jlink->valuestring, "ir"))
            link = HeatPump::Link::Ir;
        else if (cJSON_IsString(jlink) && !strcmp(jlink->valuestring, "s21"))
            link = HeatPump::Link::S21;
        else
            err = "link must be \"ir\" or \"s21\"";
    }
    if (jbr && !err)
    {
        if (cJSON_IsString(jbr) && !strcmp(jbr->valuestring, brand_key(AcBrand::Toshiba)))
            brand = AcBrand::Toshiba;
        else if (cJSON_IsString(jbr) && !strcmp(jbr->valuestring, brand_key(AcBrand::Daikin)))
            brand = AcBrand::Daikin;
        else
            err = "brand must be \"toshiba\" or \"daikin\"";
    }
    if (jtz && !err && !(cJSON_IsNumber(jtz) && jtz->valueint >= 0 && jtz->valueint < timezone_count()))
        err = "tz out of range";
    if ((jlink || jbr) && !s->heatpump && !err)
        err = "heat pump not available";
    if (jname && !err && !devname::save(name))
        err = "the name could not be stored";
    if (err)
    {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err);
        return ESP_FAIL;
    }

    bool reboot = false;
    if (jlink)
        s->heatpump->setLink(link);
    if (jbr && s->heatpump->setBrand(brand))
        reboot = true; // HomeKit temperature limits are set at boot
    // A saved connection that differs from the running one needs a reboot, whether or not it changed just now
    if (s->heatpump && s->heatpump->savedLink() != s->heatpump->link())
        reboot = true;
    if (devname::saved() != devname::running())
        reboot = true; // HomeKit and the router get the name at boot
    if (jtz)
        timezone_apply(jtz->valueint);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, reboot ? "{\"reboot\":true}" : "{\"reboot\":false}");
    return ESP_OK;
}

esp_err_t ControlServer::trend_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    httpd_resp_set_type(req, "application/json");
    if (!s->trend)
    {
        httpd_resp_sendstr(req, "[]");
        return ESP_OK;
    }
    bool ok = s->trend->streamJson([req](const char *d, int n)
                                   { return httpd_resp_send_chunk(req, d, n) == ESP_OK; });
    if (!ok)
    {
        ESP_LOGW(TAG, "Trend send incomplete");
        return ESP_FAIL; // closes the connection
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t ControlServer::trend_clear_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    if (s->trend)
        s->trend->clear();
    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

esp_err_t ControlServer::log_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    httpd_resp_set_type(req, "application/json");
    const int buf_size = 6 * 1024; // newest ~110 entries
    char     *buf      = s->log ? (char *)malloc(buf_size) : nullptr;
    if (!buf)
    {
        httpd_resp_sendstr(req, "[]");
        return ESP_OK;
    }
    int       n   = s->log->toJson(buf, buf_size);
    esp_err_t ret = httpd_resp_send(req, buf, n);
    free(buf);
    return ret;
}

esp_err_t ControlServer::log_clear_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    if (s->log)
        s->log->clear();
    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

// The setup code and QR are only given out while the accessory is unpaired: once paired, a new controller can't
// be added without the owner's Home app anyway, and the page doesn't need to show it.
esp_err_t ControlServer::pairing_handler(httpd_req_t *req)
{
    ControlServer *s = server_from_req(req);
    Pairing        p = s->pairing ? s->pairing() : Pairing{};
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (p.paired || p.code.empty())
    {
        httpd_resp_sendstr(req, p.paired ? "{\"paired\":true}" : "{\"paired\":false,\"open\":false}");
        return ESP_OK;
    }

    std::string out = "{\"paired\":false,\"open\":";
    out += p.open ? "true" : "false";
    out += ",\"code\":\"" + p.code + "\"";
    // QR of the X-HM:// payload as rows of 0/1, drawn by the page
    static constexpr int QR_MAX_VERSION = 4;
    uint8_t              qr[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAX_VERSION)];
    uint8_t              tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAX_VERSION)];
    if (!p.uri.empty() && qrcodegen_encodeText(p.uri.c_str(), tmp, qr, qrcodegen_Ecc_QUARTILE, 1, QR_MAX_VERSION,
                                               qrcodegen_Mask_AUTO, true))
    {
        int n = qrcodegen_getSize(qr);
        out += ",\"qr\":[";
        for (int y = 0; y < n; y++)
        {
            out += y ? ",\"" : "\"";
            for (int x = 0; x < n; x++)
                out += qrcodegen_getModule(qr, x, y) ? '1' : '0';
            out += '"';
        }
        out += ']';
    }
    out += '}';
    httpd_resp_send(req, out.data(), out.size());
    return ESP_OK;
}

esp_err_t ControlServer::action_handler(httpd_req_t *req)
{
    ControlServer *s    = server_from_req(req);
    const char    *name = strrchr(req->uri, '/');
    name                = name ? name + 1 : "";

    if (!strcmp(name, "reboot"))
    {
        httpd_resp_sendstr(req, "Rebooting...");
        run_later(s->do_reboot, 1000);
    }
    else if (!strcmp(name, "wifi_reset"))
    {
        httpd_resp_sendstr(req, "WiFi settings erased, restarting in setup mode...");
        run_later(s->do_wifi_reset, 1000);
    }
    else if (!strcmp(name, "pairing_reset"))
    {
        httpd_resp_sendstr(req, "HomeKit pairings removed, restarting...");
        run_later(s->do_pairing_reset, 1000);
    }
    else if (!strcmp(name, "pairing_open"))
    {
        if (s->do_pairing_open)
            s->do_pairing_open();
        httpd_resp_sendstr(req, "Pairing window open");
    }
    else if (!strcmp(name, "factory_reset"))
    {
        httpd_resp_sendstr(req, "Factory reset, restarting...");
        run_later(s->do_factory_reset, 1000);
    }
    else
    {
        httpd_resp_send_404(req);
    }
    return ESP_OK;
}

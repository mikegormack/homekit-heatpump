#include "WebBase.h"

#include <stdio.h>
#include <stdlib.h>

#include <esp_log.h>

#include "WebLog.h"

static const char *TAG = "WebBase";

void WebBase::start()
{
    httpd_config_t config   = HTTPD_DEFAULT_CONFIG();
    config.server_port      = 8080; // HomeKit uses port 80
    // A browser opens up to 6 connections by itself, and when they run out the server drops one that may be in use.
    // CONFIG_LWIP_MAX_SOCKETS has to cover this + 3, HomeKit's 8 + 3, and a few for NTP and DNS.
    config.max_open_sockets = 10;
    config.stack_size       = 8192;
    // One task serves every client, so a client that stalls halfway through a request holds up all the others for
    // this long. The firmware upload sets a longer time on its own connection.
    config.recv_wait_timeout = 3;
    config.send_wait_timeout = 3;
    config.keep_alive_enable   = true; // notice clients that vanished (phone out of range) and free their connection
    config.keep_alive_idle     = 10;
    config.keep_alive_interval = 5;
    config.keep_alive_count    = 3;
    config.max_uri_handlers = 32;  // base 5 + OTA + control page, with headroom
    config.lru_purge_enable = true;

    if (httpd_start(&m_server, &config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to start HTTP server");
        return;
    }

    httpd_uri_t uris[] = {
        {"/", HTTP_GET, index_handler, nullptr},
        {"/logs", HTTP_GET, logs_page_handler, nullptr},
        {"/api/logs", HTTP_GET, logs_get_handler, nullptr},
        {"/api/logs/clear", HTTP_POST, logs_clear_handler, nullptr},
        {"/api/logs/crash", HTTP_GET, logs_crash_handler, nullptr},
    };
    for (auto &u : uris)
        httpd_register_uri_handler(m_server, &u);

    ESP_LOGI(TAG, "HTTP server started on port 8080");
}

void WebBase::stop()
{
    if (m_server)
    {
        httpd_stop(m_server);
        m_server = nullptr;
    }
}

esp_err_t WebBase::index_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/control");
    httpd_resp_send(req, nullptr, 0);
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// Device log: recent console output (see WebLog.h), live
// ---------------------------------------------------------------------------

static const char *LOGS_HTML = R"html(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Device log - IR Heat Pump</title>
<style>
  :root { --bg:#f6f7f9; --card:#fff; --fg:#1d2329; --muted:#6b7480; --line:#e2e5e9; --accent:#2f6fde; --danger:#c0392b; }
  @media (prefers-color-scheme: dark) {
    :root { --bg:#14171a; --card:#1e2226; --fg:#e7eaee; --muted:#9aa3ad; --line:#30363d; --accent:#5b8ff0; --danger:#e8675a; }
  }
  * { box-sizing:border-box; }
  body { font-family:system-ui,-apple-system,Segoe UI,sans-serif; background:var(--bg); color:var(--fg);
         max-width:1100px; margin:0 auto; padding:16px; }
  h1 { font-size:1.3em; margin:4px 0 12px; display:flex; justify-content:space-between; align-items:center; }
  h1 a { font-size:0.6em; font-weight:normal; color:var(--accent); text-decoration:none; }
  .row { display:flex; gap:12px; align-items:center; flex-wrap:wrap; margin:8px 0; }
  .muted { color:var(--muted); font-size:0.9em; }
  button { font:inherit; padding:6px 12px; border-radius:8px; border:1px solid var(--line); background:var(--card);
           color:var(--fg); cursor:pointer; }
  button:hover { border-color:var(--accent); }
  pre { background:#111; color:#ddd; padding:12px; border-radius:10px; height:72vh; overflow:auto; margin:0;
        font:12px/1.35 ui-monospace,Menlo,Consolas,monospace; white-space:pre-wrap; word-break:break-all; }
  #crash { display:none; border:1px solid var(--danger); color:var(--danger); border-radius:10px; padding:10px 12px;
           margin:8px 0; font-size:0.9em; }
  #crash code { font-size:0.95em; word-break:break-all; }
</style>
</head>
<body>
<h1>Device log <a href="/control">&larr; Control</a></h1>
<div id="crash"><b>Last restart was a crash:</b> <code id="crash-text"></code></div>
<div class="row">
  <label><input type="checkbox" id="follow" checked> follow</label>
  <label><input type="checkbox" id="pause"> pause</label>
  <button onclick="clearLog()">Clear</button>
  <button onclick="copyLog()">Copy</button>
  <button onclick="saveLog()">Save</button>
  <span class="muted">Last 16 KB of console output, updated every second. Kept across a crash or restart.</span>
</div>
<pre id="log"></pre>
<script>
let pos = 0, busy = false;
const el = document.getElementById('log');
function poll() {
  if (busy || document.hidden || document.getElementById('pause').checked) return;
  busy = true;
  const ac = new AbortController(), t = setTimeout(() => ac.abort(), 8000);
  fetch('/api/logs?since=' + pos, { signal: ac.signal }).then(r => {
    const next = parseInt(r.headers.get('X-Next') || pos);
    return r.text().then(t => {
      if (next < pos) el.textContent = '';          // device restarted or log cleared
      pos = next;
      if (t) {
        el.textContent += t;
        if (el.textContent.length > 300000) el.textContent = el.textContent.slice(-200000);
        if (document.getElementById('follow').checked) el.scrollTop = el.scrollHeight;
      }
    });
  }).catch(() => {}).then(() => { clearTimeout(t); busy = false; });
}
function clearLog() { fetch('/api/logs/clear', { method: 'POST' }).then(() => { el.textContent = ''; pos = 0; }); }
function copyLog() { navigator.clipboard && navigator.clipboard.writeText(el.textContent); }
function saveLog() {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([el.textContent], { type: 'text/plain' }));
  a.download = 'heatpump-log.txt'; a.click(); URL.revokeObjectURL(a.href);
}
fetch('/api/logs/crash').then(r => r.text()).then(t => {
  if (!t) return;
  document.getElementById('crash-text').textContent = t;
  document.getElementById('crash').style.display = 'block';
}).catch(() => {});
poll();
setInterval(poll, 1000);
</script>
</body>
</html>)html";

esp_err_t WebBase::logs_page_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, LOGS_HTML);
}

esp_err_t WebBase::logs_get_handler(httpd_req_t *req)
{
    uint32_t since = 0;
    char     q[32], v[16];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "since", v, sizeof(v)) == ESP_OK)
        since = (uint32_t)strtoul(v, nullptr, 10);

    char *buf = (char *)malloc(weblog::BUF_SIZE + 1);
    if (!buf)
        return httpd_resp_send_500(req);
    size_t   n    = 0;
    uint32_t next = weblog::read(since, buf, weblog::BUF_SIZE + 1, &n);

    char next_s[12];
    snprintf(next_s, sizeof(next_s), "%lu", (unsigned long)next);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Next", next_s);
    esp_err_t ret = httpd_resp_send(req, buf, (ssize_t)n);
    free(buf);
    return ret;
}

esp_err_t WebBase::logs_clear_handler(httpd_req_t *req)
{
    weblog::clear();
    return httpd_resp_sendstr(req, "OK");
}

esp_err_t WebBase::logs_crash_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, weblog::last_crash());
}

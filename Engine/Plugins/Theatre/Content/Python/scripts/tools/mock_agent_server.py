#!/usr/bin/env python3
"""
mock_agent_server.py — Local mock of the Theatre agent HTTP backend.

Usage:
    python mock_agent_server.py [port]   (default: 8765)

Then set TheatreAgentSettings.ChatBackendUrl = "http://localhost:8765/chat"
Open http://localhost:8765/control in a browser to drive responses.
"""

import http.server
import json
import threading
import time
import sys
from urllib.parse import urlparse

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8765

# ── Shared state ──────────────────────────────────────────────────────────────

_lock = threading.Lock()
_pending_prompt: dict | None = None
_response_event = threading.Event()
_response_payload: dict | None = None

# ── NDJSON streaming helpers ──────────────────────────────────────────────────

def _line(wfile, obj: dict):
    wfile.write((json.dumps(obj, ensure_ascii=False) + "\n").encode())
    wfile.flush()


def _stream_normal(wfile, text: str, delay: float):
    words = text.split()
    chunk = max(1, len(words) // 5)
    for i in range(0, len(words), chunk):
        _line(wfile, {"type": "assistant_text", "text": " ".join(words[i:i + chunk]) + " "})
        if delay > 0:
            time.sleep(delay)
    _line(wfile, {"type": "final", "status": "ok", "text": text})


def _stream_tool(wfile, text: str, delay: float):
    _line(wfile, {"type": "tool_call",   "agent": "Jeeves", "name": "get_scene_snapshot", "input": {}})
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "tool_result", "agent": "Jeeves", "name": "get_scene_snapshot", "result": '{"prims":12}', "is_error": False})
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "delegate",    "parent": "Jeeves", "child": "Niepce", "task": "Place camera"})
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "assistant_text", "text": text})
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "final", "status": "ok", "text": text})


def _stream_clarification(wfile, questions: list, delay: float):
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "final", "status": "clarification_needed",
                  "clarification": {"questions": questions}})


def _stream_long(wfile, text: str, every: float, duration: float):
    """Long-running turn: a heartbeat line every `every` s for `duration` s, then text + final.

    every <= 0 sends NOTHING for the whole duration - the way to test the panel's idle cutoff.
    Each line is flushed by _line, which is what resets the panel's idle timer.
    """
    start = time.monotonic()
    if every <= 0:
        time.sleep(duration)
    else:
        while time.monotonic() - start < duration:
            _line(wfile, {"type": "heartbeat"})
            time.sleep(min(every, max(0.0, duration - (time.monotonic() - start))))
    _line(wfile, {"type": "assistant_text", "text": text})
    _line(wfile, {"type": "final", "status": "ok", "text": text})


def _stream_error(wfile, message: str, delay: float):
    if delay > 0: time.sleep(delay)
    _line(wfile, {"type": "error", "text": message})

# ── Control panel HTML ────────────────────────────────────────────────────────

CONTROL_HTML = r"""<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>Theatre Mock Agent</title>
<style>
  body{font-family:system-ui,sans-serif;max-width:900px;margin:40px auto;padding:0 20px;background:#111;color:#ddd}
  h1{color:#fff;font-size:1.25rem;margin-bottom:4px}
  .sub{font-size:.8rem;color:#555;margin-bottom:20px}
  .prompt-box{background:#1a1a1a;border:1px solid #2a2a2a;border-radius:8px;padding:16px;margin:16px 0;min-height:40px}
  .label{font-size:.72rem;color:#666;letter-spacing:.06em;text-transform:uppercase;margin-bottom:6px}
  .prompt-text{font-size:.95rem;color:#e8e8e8;white-space:pre-wrap}
  .conv{font-size:.72rem;color:#555;margin-top:6px}
  .tabs{display:flex;gap:6px;margin:24px 0 0}
  .tab{padding:7px 16px;border-radius:6px 6px 0 0;cursor:pointer;background:#1e1e1e;border:1px solid #2e2e2e;border-bottom:none;font-size:.83rem;color:#888}
  .tab.active{background:#1a1a1a;color:#ddd;border-color:#3a3a3a}
  .panel{display:none;background:#1a1a1a;border:1px solid #3a3a3a;border-radius:0 8px 8px 8px;padding:20px}
  .panel.active{display:block}
  label{display:block;font-size:.78rem;color:#888;margin:14px 0 4px}
  textarea,input[type=text]{width:100%;box-sizing:border-box;background:#111;color:#ddd;border:1px solid #333;border-radius:6px;padding:8px;font-size:.88rem;resize:vertical}
  textarea:focus,input[type=text]:focus{outline:none;border-color:#555}
  .row{display:flex;align-items:center;gap:12px}
  input[type=range]{flex:1}
  .range-val{font-size:.78rem;color:#888;min-width:38px}
  .send-btn{margin-top:18px;padding:9px 26px;background:#1d4d38;border:none;border-radius:6px;color:#8de0b9;font-size:.9rem;cursor:pointer}
  .send-btn:hover{background:#266347}
  .send-btn:disabled{background:#222;color:#555;cursor:default}
  .status{font-size:.78rem;margin-top:10px;min-height:16px}
  .ok{color:#5a9}
  .err{color:#e55}
  .q-block{background:#151515;border:1px solid #282828;border-radius:6px;padding:14px;margin:10px 0;position:relative}
  .q-remove{position:absolute;top:10px;right:12px;cursor:pointer;color:#555;font-size:.9rem;line-height:1}
  .q-remove:hover{color:#e55}
  .add-btn{margin-top:8px;padding:6px 14px;background:#1e1e1e;border:1px solid #383838;border-radius:6px;color:#888;cursor:pointer;font-size:.8rem}
  .add-btn:hover{background:#252525;color:#ccc}
  .waiting{color:#555;font-style:italic}
  input[type=checkbox]{margin-right:5px;accent-color:#5a9}
</style>
</head>
<body>
<h1>Theatre Mock Agent — Control Panel</h1>
<div class="sub">Set <code>ChatBackendUrl = "http://localhost:PORT/chat"</code>, then send a prompt from the widget.</div>

<div class="prompt-box">
  <div class="label">Pending Prompt</div>
  <div class="prompt-text" id="prompt-text"><span class="waiting">Waiting for a prompt from the widget...</span></div>
  <div class="conv" id="conv-id"></div>
</div>

<div class="tabs">
  <div class="tab active"  onclick="tab('normal')">Normal Reply</div>
  <div class="tab"         onclick="tab('tool')">With Tool Calls</div>
  <div class="tab"         onclick="tab('clarify')">Clarification</div>
  <div class="tab"         onclick="tab('error')">Error</div>
  <div class="tab"         onclick="tab('long')">Long Run</div>
</div>

<!-- Normal Reply -->
<div class="panel active" id="panel-normal">
  <label>Response text</label>
  <textarea id="normal-text" rows="4">Done! I've placed the camera at the requested position.</textarea>
  <label>Chunk delay <span style="color:#555">(simulates streaming)</span></label>
  <div class="row">
    <input type="range" id="normal-delay" min="0" max="2" step="0.1" value="0.3"
           oninput="document.getElementById('ndv').textContent=this.value+'s'">
    <span class="range-val" id="ndv">0.3s</span>
  </div>
  <button class="send-btn" onclick="send('normal')">Send Reply</button>
  <div class="status" id="st-normal"></div>
</div>

<!-- With Tool Calls -->
<div class="panel" id="panel-tool">
  <label>Final reply text <span style="color:#555">(tool sequence is pre-scripted: get_scene_snapshot → delegate Niepce)</span></label>
  <textarea id="tool-text" rows="3">Camera placed successfully after analysing the scene.</textarea>
  <label>Delay between events</label>
  <div class="row">
    <input type="range" id="tool-delay" min="0" max="2" step="0.1" value="0.6"
           oninput="document.getElementById('tdv').textContent=this.value+'s'">
    <span class="range-val" id="tdv">0.6s</span>
  </div>
  <button class="send-btn" onclick="send('tool')">Send Tool Sequence</button>
  <div class="status" id="st-tool"></div>
</div>

<!-- Clarification -->
<div class="panel" id="panel-clarify">
  <div id="q-container"></div>
  <button class="add-btn" onclick="addQ()">+ Add Question</button>
  <label>Delay before response</label>
  <div class="row">
    <input type="range" id="clarify-delay" min="0" max="2" step="0.1" value="0.2"
           oninput="document.getElementById('cdv').textContent=this.value+'s'">
    <span class="range-val" id="cdv">0.2s</span>
  </div>
  <button class="send-btn" onclick="send('clarification')">Send Clarification</button>
  <div class="status" id="st-clarification"></div>
</div>

<!-- Error -->
<div class="panel" id="panel-error">
  <label>Error message</label>
  <textarea id="error-text" rows="3">Agent service unavailable. Please try again.</textarea>
  <button class="send-btn" onclick="send('error')">Send Error</button>
  <div class="status" id="st-error"></div>
</div>

<!-- Long Run -->
<div class="panel" id="panel-long">
  <label>Final reply text</label>
  <textarea id="long-text" rows="3">Finished the long run.</textarea>
  <label>Heartbeat every (s) <span style="color:#555">(0 = stay silent, to test the idle cutoff)</span></label>
  <input type="text" id="long-every" value="15">
  <label>Run duration (s)</label>
  <input type="text" id="long-duration" value="200">
  <button class="send-btn" onclick="send('long')">Send Long Run</button>
  <div class="status" id="st-long"></div>
</div>

<script>
let qi = 0;

function tab(name) {
  ['normal','tool','clarify','error','long'].forEach((n,i) => {
    document.querySelectorAll('.tab')[i].classList.toggle('active', n === name);
    document.getElementById('panel-'+n).classList.toggle('active', n === name);
  });
}

function addQ(key='', question='', options='Option A, Option B', optional=false) {
  const id = qi++;
  const d = document.createElement('div');
  d.className = 'q-block'; d.id = 'q'+id;
  d.innerHTML = `<span class="q-remove" onclick="document.getElementById('q${id}').remove()">✕</span>
    <label>Key</label><input type="text" id="qk${id}" value="${key}" placeholder="e.g. shot_style">
    <label>Question text</label><input type="text" id="qt${id}" value="${question}" placeholder="e.g. What shot style?">
    <label>Options (comma-separated)</label><input type="text" id="qo${id}" value="${options}">
    <label style="margin-top:10px"><input type="checkbox" id="qp${id}" ${optional?'checked':''}> Optional (skippable)</label>`;
  document.getElementById('q-container').appendChild(d);
}

function collectQ() {
  return [...document.querySelectorAll('.q-block')].map(b => {
    const id = b.id.slice(1);
    return {
      key:      document.getElementById('qk'+id).value.trim(),
      question: document.getElementById('qt'+id).value.trim(),
      options:  document.getElementById('qo'+id).value.split(',').map(s=>s.trim()).filter(Boolean),
      optional: document.getElementById('qp'+id).checked
    };
  }).filter(q => q.key && q.question && q.options.length);
}

function status(type, msg, ok) {
  const el = document.getElementById('st-'+type);
  el.textContent = msg;
  el.className = 'status ' + (ok ? 'ok' : 'err');
}

async function send(type) {
  const body = { type };
  if (type === 'normal') {
    body.text = document.getElementById('normal-text').value.trim();
    body.chunk_delay = parseFloat(document.getElementById('normal-delay').value);
    if (!body.text) { status(type, 'Enter reply text.', false); return; }
  } else if (type === 'tool') {
    body.text = document.getElementById('tool-text').value.trim();
    body.chunk_delay = parseFloat(document.getElementById('tool-delay').value);
    if (!body.text) { status(type, 'Enter reply text.', false); return; }
  } else if (type === 'clarification') {
    body.questions = collectQ();
    body.chunk_delay = parseFloat(document.getElementById('clarify-delay').value);
    if (!body.questions.length) { status(type, 'Add at least one valid question.', false); return; }
  } else if (type === 'error') {
    body.text = document.getElementById('error-text').value.trim();
    body.chunk_delay = 0;
  } else if (type === 'long') {
    body.text = document.getElementById('long-text').value.trim();
    body.every = parseFloat(document.getElementById('long-every').value);
    body.duration = parseFloat(document.getElementById('long-duration').value);
    if (!body.text || isNaN(body.every) || isNaN(body.duration)) { status(type, 'Fill in text, interval and duration.', false); return; }
  }

  const r = await fetch('/respond', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify(body)});
  status(type, r.ok ? 'Sent!' : 'No pending prompt — send a prompt from the widget first.', r.ok);
}

// Seed one default question
addQ('shot_style', 'What shot style do you want?', 'Wide, Medium, Close-up, OTS');

// Poll for pending prompt
async function poll() {
  try {
    const data = await (await fetch('/status')).json();
    const pt = document.getElementById('prompt-text');
    const cv = document.getElementById('conv-id');
    if (data.prompt) {
      pt.innerHTML = `<span style="color:#fff">${data.prompt.replace(/</g,'&lt;')}</span>`;
      cv.textContent = data.conversation_id ? 'conversation_id: ' + data.conversation_id : '';
    } else {
      pt.innerHTML = '<span class="waiting">Waiting for a prompt from the widget...</span>';
      cv.textContent = '';
    }
  } catch {}
  setTimeout(poll, 800);
}
poll();
</script>
</body>
</html>
""".replace("PORT", str(PORT))

# ── Request handler ───────────────────────────────────────────────────────────

class Handler(http.server.BaseHTTPRequestHandler):

    def log_message(self, fmt, *args):  # noqa: D401
        print(f"  {self.address_string()}  {fmt % args}")

    def do_GET(self):
        path = urlparse(self.path).path
        if path in ("/", "/control"):
            body = CONTROL_HTML.encode()
            self._respond(200, "text/html; charset=utf-8", body)
        elif path == "/status":
            with _lock:
                data = _pending_prompt or {}
            self._respond(200, "application/json", json.dumps(data).encode())
        else:
            self.send_response(404); self.end_headers()

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(length) if length else b"{}"
        try:
            payload = json.loads(raw)
        except json.JSONDecodeError:
            payload = {}

        path = urlparse(self.path).path
        if path == "/chat":
            self._handle_chat(payload)
        elif path == "/respond":
            self._handle_respond(payload)
        else:
            self.send_response(404); self.end_headers()

    def _respond(self, code, content_type, body):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _handle_chat(self, payload: dict):
        global _pending_prompt, _response_event, _response_payload

        prompt  = payload.get("prompt", "")
        conv_id = payload.get("conversation_id", "")
        print(f"\n>>> Prompt: {prompt!r}")
        if conv_id:
            print(f"    conversation_id: {conv_id}")
        print("    Waiting for control panel...")

        with _lock:
            _pending_prompt  = {"prompt": prompt, "conversation_id": conv_id}
            _response_payload = None
            _response_event.clear()

        self.send_response(200)
        self.send_header("Content-Type", "application/x-ndjson")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()

        # Heartbeat while waiting on the control panel: the panel's idle timeout (default 120 s) would
        # otherwise drop the request whenever you take longer than that to pick a response.
        waited = 0.0
        try:
            while not _response_event.wait(timeout=15):
                waited += 15
                if waited >= 300:
                    _line(self.wfile, {"type": "error", "text": "Mock timeout: no response chosen within 5 minutes."})
                    return
                _line(self.wfile, {"type": "heartbeat"})
        except (BrokenPipeError, ConnectionResetError):
            print("    Widget disconnected while waiting for the control panel.")
            return

        with _lock:
            resp = _response_payload
            _pending_prompt = None

        if resp is None:
            return

        rtype = resp.get("type", "normal")
        delay = float(resp.get("chunk_delay", 0.3))
        try:
            if   rtype == "normal":        _stream_normal(self.wfile, resp.get("text", "OK."), delay)
            elif rtype == "tool":          _stream_tool(self.wfile, resp.get("text", "OK."), delay)
            elif rtype == "clarification": _stream_clarification(self.wfile, resp.get("questions", []), delay)
            elif rtype == "error":         _stream_error(self.wfile, resp.get("text", "Error."), delay)
            elif rtype == "long":          _stream_long(self.wfile, resp.get("text", "OK."),
                                                        float(resp.get("every", 15)), float(resp.get("duration", 200)))
        except (BrokenPipeError, ConnectionResetError):
            print("    Widget disconnected before response completed.")

    def _handle_respond(self, payload: dict):
        global _response_payload
        with _lock:
            has_pending = _pending_prompt is not None

        if not has_pending:
            self._respond(409, "application/json", b'{"error":"no pending prompt"}')
            return

        with _lock:
            _response_payload = payload
        _response_event.set()

        print(f"    Dispatching: type={payload.get('type')!r}")
        self._respond(200, "application/json", b'{"ok":true}')


# ── Entry point ───────────────────────────────────────────────────────────────

if __name__ == "__main__":
    server = http.server.ThreadingHTTPServer(("localhost", PORT), Handler)
    print(f"Theatre Mock Agent Server")
    print(f"  Agent endpoint : http://localhost:{PORT}/chat")
    print(f"  Control panel  : http://localhost:{PORT}/control")
    print(f"")
    print(f"  Set ChatBackendUrl = \"http://localhost:{PORT}/chat\"")
    print(f"  Open the control panel in your browser.")
    print(f"  Press Ctrl+C to stop.")
    print()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down.")
        server.shutdown()
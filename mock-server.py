#!/usr/bin/env python3
"""Mock ollama-tui --api server for testing Camel.

Implements the endpoints Camel uses:
  GET  /status     -> backend, model, thinking/tools/writes, context, generating
                      + optional extensions: supports_thinking, supports_tools,
                        models (per backend), settings
  GET  /session    -> {"messages":[...], "pending_changes":[...]}
  POST /chat       -> NDJSON stream (thinking/token/pending_change/stats/done)
  POST /cancel     -> {"status":"ok"} (real api.go)
  POST /config     -> updated status object (also accepts settings fields)
  POST /new        -> {"status":"ok"} (real api.go)
  POST /approve    -> {"status":"ok"} (real api.go)
  POST /command    -> 404 like the real api.go, so Camel uses its local mapping

Chat behaviour depends on the prompt text so a test can drive each path:
  contains "SLOW"     -> stream forever (until cancel / disconnect)
  contains "PENDING"  -> emit a pending_change event, then wait for /approve,
                         then finish with a token + stats + done
  contains "ERROR"    -> emit an error event, then close (no done event)
  otherwise           -> thinking + tokens (one code fence) + stats + done

Special cases for robustness testing:
  contains "SPLIT"    -> a token JSON line is split across two TCP writes
  contains "NONL"     -> the final "done" line has no trailing newline

Logs every request to stderr as:  MOCK <method> <path> <body>
Writes a ready file at /tmp/mock-ready when listening.
"""
import json
import os
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = 11435
OLLAMA_VERSION = os.environ.get("OLLAMA_VERSION", "0.5.1")

models_by_backend = {
    "ollama": ["mock-model:7b", "notools:7b", "nothink:7b"],
    "openrouter": ["openai/gpt-4o-mini", "anthropic/claude-3.5-sonnet"],
    "openai": ["gpt-4o-mini", "gpt-4o"],
}

state = {
    "backend": "ollama",
    "model": "mock-model:7b",
    "thinking": False,
    "tools": True,
    "writes": False,
    "context_tokens": 42,
    "context_window": 8192,
    "context_limit": 8192,
    "generating": False,
}
settings = {
    "system": "",
    "temperature": 0.7,
    "top_p": 0.9,
    "top_k": 40,
    "context_tokens": 0,
}
messages = []
pending = []
approve_event = threading.Event()
approve_body = {}
cancel_event = threading.Event()
lock = threading.Lock()


def supports(model, kind):
    m = model.lower()
    if kind == "thinking":
        return "nothink" not in m
    return "notools" not in m


def status_obj():
    with lock:
        s = dict(state)
        model = s["model"]
        s["supports_thinking"] = supports(model, "thinking")
        s["supports_tools"] = supports(model, "tools")
        s["models"] = {k: list(v) for k, v in models_by_backend.items()}
        s["settings"] = dict(settings)
        if messages:
            chars = sum(len(m.get("content", "")) + len(m.get("thinking", ""))
                        + len(m.get("context", "")) for m in messages)
            s["context_tokens"] = chars // 4
        ctx = settings.get("context_tokens", 0)
        if ctx == -1:
            win = 0
        else:
            win = ctx if ctx and ctx >= 512 else 8192
        s["context_window"] = win
        s["context_limit"] = win
    return s


def send_json(handler, obj, code=200):
    body = json.dumps(obj).encode()
    handler.send_response(code)
    handler.send_header("Content-Type", "application/json")
    handler.send_header("Content-Length", str(len(body)))
    handler.end_headers()
    handler.wfile.write(body)


def ndjson(handler, obj):
    handler.wfile.write((json.dumps(obj) + "\n").encode())
    handler.wfile.flush()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, fmt, *args):  # keep stderr clean
        pass

    def _read_body(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""
        try:
            return json.loads(raw.decode() or "{}")
        except Exception:
            return {}

    def do_GET(self):
        with lock:
            msgs = list(messages)
            pend = list(pending)
        if self.path == "/status":
            print("MOCK GET /status", flush=True)
            send_json(self, status_obj())
        elif self.path == "/session":
            print("MOCK GET /session", flush=True)
            send_json(self, {"messages": msgs, "pending_changes": pend})
        elif self.path == "/api/version":
            print("MOCK GET /api/version", flush=True)
            send_json(self, {"version": OLLAMA_VERSION})
        else:
            send_json(self, {"error": "not found"}, 404)

    def do_POST(self):
        body = self._read_body()
        print(f"MOCK POST {self.path} {json.dumps(body)}", flush=True)
        if self.path == "/config":
            with lock:
                old_backend = state["backend"]
                for k in ("model", "backend", "thinking", "tools", "writes"):
                    if k in body:
                        state[k] = body[k]
                if "backend" in body and "model" not in body and state["backend"] != old_backend:
                    lst = models_by_backend.get(state["backend"], [])
                    if lst:
                        state["model"] = lst[0]
                for k in ("system", "temperature", "top_p", "top_k", "context_tokens"):
                    if k in body:
                        settings[k] = body[k]
            send_json(self, status_obj())
        elif self.path == "/new":
            with lock:
                messages.clear()
                pending.clear()
                state["context_tokens"] = 0
            send_json(self, {"status": "ok"})
        elif self.path == "/session/load":
            with lock:
                messages.clear()
                pending.clear()
                for m in body.get("messages", []) or []:
                    role = m.get("role", "System")
                    if role in ("user", "You"):
                        role = "You"
                    elif role in ("assistant", "AI"):
                        role = "AI"
                    elif role in ("tool", "Tool"):
                        role = "Tool"
                    elif role in ("system", "System", "Summary"):
                        role = "System"
                    messages.append({
                        "role": role,
                        "content": m.get("content", ""),
                        "thinking": m.get("thinking", ""),
                        "tool_calls": m.get("tool_calls", []),
                        "tool_name": m.get("tool_name", ""),
                        "tool_call_id": m.get("tool_call_id", ""),
                        "context": m.get("context", ""),
                        "images": m.get("images", []),
                        "attachments": m.get("attachments", []),
                        "usage": m.get("usage", ""),
                        "elapsed": m.get("elapsed", ""),
                    })
                settings_in = body.get("settings", {}) or {}
                for k in ("system", "temperature", "top_p", "top_k", "context_tokens"):
                    if k in settings_in:
                        settings[k] = settings_in[k]
                for k in ("model", "backend", "thinking", "tools", "writes"):
                    if k in settings_in:
                        state[k] = settings_in[k]
                chars = sum(len(m.get("content", "")) + len(m.get("thinking", ""))
                            + len(m.get("context", "")) for m in messages)
                state["context_tokens"] = chars // 4
            send_json(self, status_obj())
        elif self.path == "/truncate":
            keep = body.get("keep", body.get("count", 0))
            if "index" in body:
                keep = int(body.get("index", 0)) + 1
            with lock:
                if keep < 0:
                    keep = 0
                if keep > len(messages):
                    keep = len(messages)
                del messages[keep:]
                pending.clear()
                state["context_tokens"] = keep * 10
            send_json(self, {"status": "ok", "message_count": keep})
        elif self.path == "/cancel":
            cancel_event.set()
            send_json(self, {"status": "ok"})
        elif self.path == "/approve":
            approve_body.update(body)
            approve_event.set()
            send_json(self, {"status": "ok"})
        elif self.path == "/command":
            # The real api.go has no /command route: emulate the 404.
            self.send_response(404)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            self.wfile.write(b"404 page not found\n")
        elif self.path == "/chat":
            self.handle_chat(body)
        else:
            send_json(self, {"error": "not found"}, 404)

    def handle_chat(self, body):
        prompt = body.get("prompt", "")
        cancel_event.clear()
        approve_event.clear()
        approve_body.clear()
        with lock:
            state["generating"] = True
            messages.append({"role": "You", "content": prompt, "thinking": "",
                            "context": body.get("context", ""),
                            "images": body.get("images", []),
                            "attachments": body.get("attachments", [])})

        self.send_response(200)
        self.send_header("Content-Type", "application/x-ndjson")
        # No Content-Length and no chunked framing: HTTP/1.0 semantics.
        # The body ends when the handler returns, which is exactly how a
        # real ollama-tui --api NDJSON stream behaves.
        self.send_header("Connection", "close")
        self.end_headers()

        def reply(text, thinking=""):
            with lock:
                messages.append({"role": "AI", "content": text, "thinking": thinking})

        try:
            if "SLOW" in prompt:
                ndjson(self, {"type": "thinking", "text": "thinking slowly "})
                while not cancel_event.is_set():
                    if cancel_event.wait(0.2):
                        break
                    ndjson(self, {"type": "token", "text": "x"})
                reply("slow")
                ndjson(self, {"type": "done"})
            elif "CTXSTREAM" in prompt:
                chunks = ["alpha ", "beta ", "gamma ", "delta ", "epsilon ",
                          "zeta ", "eta ", "theta ", "iota ", "kappa ",
                          "lambda ", "mu "]
                for chunk in chunks:
                    ndjson(self, {"type": "token", "text": chunk})
                    time.sleep(0.16)
                reply("".join(chunks))
                ndjson(self, {"type": "stats", "in": 50, "out": 40,
                              "tok_s": 10.0, "elapsed_ms": 1900})
                ndjson(self, {"type": "done"})
            elif "CTXUNKNOWN" in prompt:
                with lock:
                    settings["context_tokens"] = -1
                ndjson(self, {"type": "token", "text": "context size unknown"})
                reply("context size unknown")
                ndjson(self, {"type": "done"})
            elif "PENDING" in prompt:
                ndjson(self, {"type": "token", "text": "I will change files."})
                files = [
                    {"path": "hello.txt", "action": "write", "valid": True},
                    {"path": "old.txt", "action": "trash", "valid": False},
                ]
                with lock:
                    pending.extend(files)
                ndjson(self, {"type": "pending_change", "files": files})
                # Hold the stream open until the client approves.
                approve_event.wait(timeout=30)
                with lock:
                    pending.clear()
                accepted = approve_body.get("accept")
                paths = approve_body.get("paths", [])
                text = f" Approved={accepted} paths={','.join(paths)}"
                ndjson(self, {"type": "token", "text": text})
                reply(("I will change files." + text).strip())
                ndjson(self, {"type": "stats", "in": 11, "out": 22,
                              "tok_s": 9.5, "elapsed_ms": 1234})
                ndjson(self, {"type": "done"})
            elif "MARKDOWN" in prompt:
                ndjson(self, {"type": "thinking", "text": "formatting "})
                md = ("# Title\n\n**bold** and *italic* and `inline`\n\n- one\n- two\n\n"
                      "> quote\n\n[link](https://example.com)\n\n"
                      "```js\nconsole.log(1)\n```\n\nDone.")
                ndjson(self, {"type": "token", "text": md})
                reply(md, "formatting ")
                ndjson(self, {"type": "stats", "in": 12, "out": 64,
                              "tok_s": 11.0, "elapsed_ms": 2000})
                ndjson(self, {"type": "done"})
            elif "TABLE" in prompt:
                md = "Here is a table.\n\n| Name | Value | Notes |\n| --- | --- | --- |\n"
                for r in range(1, 13):
                    md += f"| row {r} col A | row {r} col B | row {r} col C |\n"
                md += "\nDone after the table."
                # Stream in pieces so the table grows while rendering.
                step = max(1, len(md) // 8)
                for pos in range(0, len(md), step):
                    ndjson(self, {"type": "token", "text": md[pos:pos + step]})
                    time.sleep(0.03)
                reply(md)
                ndjson(self, {"type": "done"})
            elif "LONGCODE" in prompt:
                code = "\n".join(
                    f"line_{i} = compute({i})  # result {i}" for i in range(60))
                md = "Long code block:\n```python\n" + code + "\n```\nAfter long block."
                ndjson(self, {"type": "token", "text": md})
                reply(md)
                ndjson(self, {"type": "done"})
            elif "ERROR" in prompt:
                ndjson(self, {"type": "token", "text": "partial "})
                ndjson(self, {"type": "error", "message": "mock engine boom"})
                reply("partial")
                # No "done" event, like a broken stream.
            else:
                ndjson(self, {"type": "thinking", "text": "let me think "})
                ndjson(self, {"type": "thinking", "text": "done thinking. "})
                ndjson(self, {"type": "token", "text": "Hello "})
                if "SPLIT" in prompt:
                    line = (json.dumps({"type": "token", "text": "split-token "})
                            + "\n").encode()
                    half = len(line) // 2
                    self.wfile.write(line[:half])
                    self.wfile.flush()
                    time.sleep(0.3)
                    self.wfile.write(line[half:])
                    self.wfile.flush()
                text = ("world. Here is code:\n```python\nprint('hi')\n```\n"
                        "That is all.")
                ndjson(self, {"type": "token", "text": text})
                reply("Hello " + ("split-token " if "SPLIT" in prompt else "") + text,
                      "let me think done thinking. ")
                ndjson(self, {"type": "stats", "in": 9, "out": 128,
                              "tok_s": 13.6, "elapsed_ms": 7500})
                if "NONL" in prompt:
                    self.wfile.write(b'{"type":"done"}')  # no trailing newline
                    self.wfile.flush()
                else:
                    ndjson(self, {"type": "done"})
        except (BrokenPipeError, ConnectionResetError):
            print("MOCK client disconnected", flush=True)
        finally:
            with lock:
                state["generating"] = False


if __name__ == "__main__":
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    with open("/tmp/mock-ready", "w") as f:
        f.write("ready")
    print(f"MOCK listening on http://127.0.0.1:{PORT}", flush=True)
    server.serve_forever()

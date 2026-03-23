#!/usr/bin/env python3
"""
代理链路模拟测试
架构: [Anthropic SDK] -> [本代理 :8080] -> [Mock OpenAI Server :19999]
用法:
  1. 编译并启动代理，config.ini: api_base=http://localhost:19999, port=8080
  2. pip install anthropic
  3. python test_proxy.py
"""
import json, threading, time, sys, urllib.request, urllib.error
from http.server import HTTPServer, BaseHTTPRequestHandler

try:
    import anthropic
except ImportError:
    print("[ERROR] pip install anthropic")
    sys.exit(1)

PROXY_PORT = 8080
MOCK_PORT  = 19999
OK   = "\033[32mPASS\033[0m"
FAIL = "\033[31mFAIL\033[0m"

# ── Mock OpenAI server ───────────────────────────────────────────
class MockHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args): pass

    def _body(self):
        n = int(self.headers.get("Content-Length", 0))
        return json.loads(self.rfile.read(n)) if n else {}

    def _send(self, status, obj):
        data = json.dumps(obj).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/v1/models":
            self._send(200, {"object": "list", "data": [
                {"id": "qwen2.5:72b",  "object": "model", "created": 1700000000, "owned_by": "local"},
                {"id": "llama3.3:70b", "object": "model", "created": 1700000000, "owned_by": "local"},
            ]})
        elif self.path.startswith("/v1/models/"):
            mid = self.path[len("/v1/models/"):]
            self._send(200, {"id": mid, "object": "model", "created": 1700000000, "owned_by": "local"})
        else:
            self._send(404, {"error": {"message": "not found"}})
    def do_POST(self):
        req = self._body()
        if self.path == "/v1/chat/completions":
            if req.get("stream"):
                self._stream_chat(req)
            else:
                self._chat(req)
        elif self.path == "/v1/completions":
            self._completion(req)
        else:
            self._send(404, {"error": {"message": "not found"}})

    def _user_text(self, messages):
        for m in reversed(messages):
            if m.get("role") == "user" and isinstance(m.get("content"), str):
                return m["content"][:80]
        return "Hello"

    def _chat(self, req):
        text = "[Mock] Echo: " + self._user_text(req.get("messages", []))
        self._send(200, {
            "id": "chatcmpl-mock001", "object": "chat.completion",
            "created": 1700000000, "model": req.get("model", "mock"),
            "choices": [{"index": 0,
                         "message": {"role": "assistant", "content": text},
                         "finish_reason": "stop"}],
            "usage": {"prompt_tokens": 10, "completion_tokens": 8, "total_tokens": 18}
        })

    def _stream_chat(self, req):
        words = ("[Mock Stream] Echo: " + self._user_text(req.get("messages", []))).split()
        model = req.get("model", "mock")
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()

        def sse(obj):
            line = ("data: " + json.dumps(obj) + "\n\n").encode()
            self.wfile.write(("%x\r\n" % len(line)).encode() + line + b"\r\n")
            self.wfile.flush()

        for i, w in enumerate(words):
            sse({"id": "chatcmpl-mock002", "object": "chat.completion.chunk",
                 "created": 1700000000, "model": model,
                 "choices": [{"index": 0,
                              "delta": {"content": w + (" " if i < len(words)-1 else "")},
                              "finish_reason": None}]})
            time.sleep(0.005)

        sse({"id": "chatcmpl-mock002", "object": "chat.completion.chunk",
             "created": 1700000000, "model": model,
             "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
             "usage": {"prompt_tokens": 10, "completion_tokens": len(words), "total_tokens": 10+len(words)}})
        done = b"data: [DONE]\n\n"
        self.wfile.write(("%x\r\n" % len(done)).encode() + done + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")
        self.wfile.flush()

    def _completion(self, req):
        prompt = req.get("prompt", "")[:40]
        self._send(200, {
            "id": "cmpl-mock001", "object": "text_completion",
            "created": 1700000000, "model": req.get("model", "mock"),
            "choices": [{"text": "[Mock Legacy] " + prompt, "index": 0, "finish_reason": "stop"}],
            "usage": {"prompt_tokens": 5, "completion_tokens": 5, "total_tokens": 10}
        })

def start_mock():
    srv = HTTPServer(("127.0.0.1", MOCK_PORT), MockHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv
# ── Test helpers ────────────────────────────────────────────────
results = []

def test(name, fn):
    try:
        fn()
        print(f"  {OK}  {name}")
        results.append((name, True))
    except Exception as e:
        print(f"  {FAIL}  {name}")
        print(f"         {type(e).__name__}: {e}")
        results.append((name, False))

def client():
    return anthropic.Anthropic(api_key="test-key",
                               base_url=f"http://127.0.0.1:{PROXY_PORT}")

def raw_post(path, obj):
    data = json.dumps(obj).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{PROXY_PORT}{path}", data=data,
        headers={"Content-Type": "application/json",
                 "x-api-key": "test", "anthropic-version": "2023-06-01"},
        method="POST")
    return req

def raw_get(path):
    return urllib.request.Request(
        f"http://127.0.0.1:{PROXY_PORT}{path}",
        headers={"x-api-key": "test", "anthropic-version": "2023-06-01"})

# ── Tests ────────────────────────────────────────────────────────
def t_non_streaming():
    msg = client().messages.create(
        model="qwen2.5:72b", max_tokens=256,
        messages=[{"role": "user", "content": "Hello proxy!"}])
    assert msg.type == "message"
    assert msg.role == "assistant"
    assert msg.content and "Echo" in msg.content[0].text
    assert msg.usage.input_tokens > 0 and msg.usage.output_tokens > 0

def t_system_prompt():
    msg = client().messages.create(
        model="qwen2.5:72b", max_tokens=256,
        system="You are helpful.",
        messages=[{"role": "user", "content": "system test"}])
    assert msg.content[0].text != ""

def t_system_array():
    """system as content-block array (new Anthropic API)"""
    msg = client().messages.create(
        model="qwen2.5:72b", max_tokens=256,
        system=[{"type": "text", "text": "You are helpful."}],
        messages=[{"role": "user", "content": "array system test"}])
    assert msg.content[0].text != ""

def t_multi_turn():
    msg = client().messages.create(
        model="qwen2.5:72b", max_tokens=256,
        messages=[
            {"role": "user",      "content": "first"},
            {"role": "assistant", "content": "ok"},
            {"role": "user",      "content": "second turn"},
        ])
    assert msg.content[0].text != ""

def t_streaming():
    collected = []
    with client().messages.stream(
        model="qwen2.5:72b", max_tokens=256,
        messages=[{"role": "user", "content": "stream me"}]
    ) as s:
        for chunk in s.text_stream:
            collected.append(chunk)
    full = "".join(collected)
    assert len(full) > 0, "no content"
    assert "Mock" in full, f"unexpected: {full}"

def t_count_tokens():
    with urllib.request.urlopen(raw_post("/v1/messages/count_tokens", {
        "model": "qwen2.5:72b",
        "messages": [{"role": "user", "content": "Count these tokens"}]
    })) as r:
        data = json.loads(r.read())
    assert "input_tokens" in data and data["input_tokens"] > 0

def t_models_list():
    with urllib.request.urlopen(raw_get("/v1/models")) as r:
        data = json.loads(r.read())
    assert "data" in data and len(data["data"]) >= 2

def t_model_by_id():
    with urllib.request.urlopen(raw_get("/v1/models/qwen2.5:72b")) as r:
        data = json.loads(r.read())
    assert data["id"] == "qwen2.5:72b"

def t_batch_501():
    try:
        urllib.request.urlopen(raw_post("/v1/messages/batches", {"requests": []}))
        raise AssertionError("expected 501")
    except urllib.error.HTTPError as e:
        assert e.code == 501
        body = json.loads(e.read())
        assert body["error"]["type"] == "not_supported_error"

def t_not_found():
    try:
        urllib.request.urlopen(raw_get("/v1/nonexistent"))
        raise AssertionError("expected 404")
    except urllib.error.HTTPError as e:
        assert e.code == 404

def t_invalid_json():
    req = urllib.request.Request(
        f"http://127.0.0.1:{PROXY_PORT}/v1/messages",
        data=b"not{json",
        headers={"Content-Type": "application/json", "x-api-key": "test"},
        method="POST")
    try:
        urllib.request.urlopen(req)
        raise AssertionError("expected 400")
    except urllib.error.HTTPError as e:
        assert e.code == 400

# ── Main ─────────────────────────────────────────────────────────
if __name__ == "__main__":
    print("=" * 52)
    print(" Claude Proxy - 链路模拟测试")
    print("=" * 52)
    print(f" Mock OpenAI  : http://127.0.0.1:{MOCK_PORT}")
    print(f" Proxy        : http://127.0.0.1:{PROXY_PORT}")
    print()

    start_mock()
    time.sleep(0.1)
    print("[*] Mock server started")

    # Check proxy reachable
    try:
        urllib.request.urlopen(raw_get("/v1/models"), timeout=3)
    except urllib.error.HTTPError:
        pass
    except Exception as e:
        print(f"\n[ERROR] 代理未启动: {e}")
        print(f"  请先启动代理，配置:")
        print(f"    [listener] port={PROXY_PORT}")
        print(f"    [openai]   api_base=http://localhost:{MOCK_PORT}")
        sys.exit(1)
    print("[*] Proxy reachable\n")

    test("Non-streaming message",     t_non_streaming)
    test("System prompt (string)",    t_system_prompt)
    test("System prompt (array)",     t_system_array)
    test("Multi-turn conversation",   t_multi_turn)
    test("Streaming message",         t_streaming)
    test("count_tokens (local est.)", t_count_tokens)
    test("List models",               t_models_list)
    test("Get model by id",           t_model_by_id)
    test("Batch -> 501",              t_batch_501)
    test("Unknown endpoint -> 404",   t_not_found)
    test("Invalid JSON -> 400",       t_invalid_json)

    print()
    passed = sum(1 for _, ok in results if ok)
    total  = len(results)
    print(f"Results: {passed}/{total} passed")
    if passed < total:
        print("Failed:")
        for name, ok in results:
            if not ok:
                print(f"  - {name}")
    sys.exit(0 if passed == total else 1)



# tests/agent/server.py OUTDIR - the host side of tests/agent/run.sh: a
# fake OpenAI chat endpoint on 127.0.0.1 (the guest reaches it as
# 10.0.2.2) with a scripted model. Each POST /v1/chat/completions is
# answered by the number of tool results in its messages: a write of
# hello.c (quotes, a tab, Cyrillic), an edit of it, a sh that builds and
# runs it, then a closing answer; the second answer goes chunked. Usage
# counts a token for every 3 bytes of the request. The key "wrong" gets
# a 401. /big/v1 and /small/v1 have the model run three commands of
# long output instead; under /small/v1 the context is 2200 tokens, and a
# longer request gets a 400 that says so. Each request's last message is appended to
# OUTDIR/log, its system message to OUTDIR/system, and the tool results
# it carries to OUTDIR/tools. It writes its port to OUTDIR/port and runs
# until killed.
import http.server, json, os, select, socketserver, sys

out = sys.argv[1] if __name__ == "__main__" else ""
if out:
    os.makedirs(out, exist_ok=True)
SRC = 'int main(void)\n{\n\tprintf("hello, world: привет\\n");\n\treturn 0;\n}\n'
STEPS = [
    ("write", {"path": "src/hello.c", "content": "#include <stdio.h>\n" + SRC}),
    ("read", {"path": "src/hello.c", "offset": 3, "limit": 2}),
    ("edit", {"path": "src/hello.c", "old": "world", "new": "trinix"}),
    ("sh", {"command": "cc -o hello src/hello.c && ./hello"}),
]


# /big/v1 and /small/v1: three commands of some 1000 characters of output each
BIG = [("sh", {"command": 'i=0; while [ $i -lt 25 ]; do echo "line $i: output that fills the context"; i=$((i+1)); done'})] * 3


def call(i, name, args):
    return {"id": "call_%d" % i, "type": "function", "function": {"name": name, "arguments": json.dumps(args, ensure_ascii=False)}}


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a): pass

    def note(self, model):
        if out:
            with open(os.path.join(out, "requests"), "a") as f:
                f.write(self.path + " " + model + "\n")

    def do_GET(self):
        self.note("")
        if self.headers.get("Authorization") == "Bearer wrong":
            return self.send(401, {"error": {"message": "Incorrect API key provided"}})
        if self.path != "/v1/models":
            return self.send(404, {"error": {"message": "no such path " + self.path}})
        self.send(200, {"data": [{"id": name} for name in ("gpt-4.1-mini", "test", "tui")]})

    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"]))
        body = json.loads(raw)
        self.note(body.get("model", ""))
        self.is_responses = self.path.endswith("/responses")
        self.want_stream = bool(body.get("stream"))
        if self.is_responses:
            assert body.get("store") is False
            assert body.get("include") == ["reasoning.encrypted_content"]
            assert all(t["type"] == "function" and "name" in t and "function" not in t for t in body["tools"])
            assert "reasoning_effort" not in body
            items = body["input"]
            calls = [m for m in items if m.get("type") == "function_call"]
            results = [m for m in items if m.get("type") == "function_call_output"]
            reasoning = [m for m in items if m.get("type") == "reasoning"]
            assert len(calls) == len(results) == len(reasoning)
            for i, (c, r, reason) in enumerate(zip(calls, results, reasoning)):
                assert c["call_id"] == r["call_id"] == "call_%d" % i
                assert reason == {"type": "reasoning", "id": "rs_%d" % i, "summary": [], "encrypted_content": "opaque-%d" % i}
            msgs = [{"role": "system", "content": body["instructions"]}]
            for item in items:
                if item.get("type") == "function_call_output":
                    msgs.append({"role": "tool", "content": item["output"]})
                elif "role" in item:
                    msgs.append(item)
            if "reasoning" in body:
                body["reasoning_effort"] = body["reasoning"]["effort"]
        else:
            msgs = body["messages"]
        if not self.is_responses and body["model"] == "reasoner" and body.get("tools") and body.get("reasoning_effort", "none") != "none":
            return self.send(400, {"error": {"message": "Function tools with reasoning_effort are not supported for reasoner in /v1/chat/completions. To use function tools, use /v1/responses or set reasoning_effort to 'none'."}})
        if body["model"].startswith("effort-"):
            assert body.get("reasoning_effort", "unset") == body["model"][7:]
            return self.send(200, {"choices": [{"message": {"content": "effort checked"}}]})
        suffix = "-responses" if self.is_responses else ""
        with open(os.path.join(out, "log" + suffix), "a") as f:
            f.write(json.dumps(msgs[-1], ensure_ascii=False) + "\n")
        with open(os.path.join(out, "system" + suffix), "a") as f:
            f.write(json.dumps(msgs[0]["content"], ensure_ascii=False) + "\n")
        with open(os.path.join(out, "tools" + suffix), "a") as f:
            f.write(json.dumps([m["content"] for m in msgs if m["role"] == "tool"], ensure_ascii=False) + "\n")
        # Cancellation check: wait for the client to close this request.
        # A deadline bounds a failed test; no response races Ctrl-C.
        if body["model"] == "tui" and msgs[-1].get("content") in ("cancel", "plain-cancel"):
            marker = "plain-cancel-started" if msgs[-1]["content"] == "plain-cancel" else "cancel-started"
            with open(os.path.join(out, marker), "w") as f:
                f.write("ready")
            if select.select([self.connection], [], [], 30)[0]:
                self.connection.recv(1)
            self.close_connection = True
            return
        if body["model"] == "tui" and msgs[-1].get("content") == "stream-cancel":
            with open(os.path.join(out, "stream-cancel-started"), "w") as f:
                f.write("ready")
            head = (b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    b"Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n")
            event = json.dumps({"choices": [{"index": 0, "delta": {"content": "stream starts "}, "finish_reason": None}]}).encode()
            packet = b"data: " + event + b"\n\n"
            chunk = b"%x\r\n%s\r\n" % (len(packet), packet)
            self.connection.sendall(head + chunk)
            if select.select([self.connection], [], [], 30)[0]:
                self.connection.recv(1)
            self.close_connection = True
            return
        if body["model"] == "tui" and msgs[-1].get("content") == "sleep tool":
            msg = {"role": "assistant", "content": None,
                   "tool_calls": [call(0, "sh", {"command": "sleep 30 & sleep 30"})]}
            return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
        if body["model"] == "tui" and any(m.get("role") == "user" and m.get("content") == "exit tool" for m in msgs):
            if msgs[-1].get("role") == "user":
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "sh", {"command": "exit 7"})]}
                return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
            if msgs[-1].get("role") == "tool":
                assert "[exit status 7]" in msgs[-1].get("content", "")
                return self.send(200, {"choices": [{"index": 0, "message": {"content": "exit status kept"}, "finish_reason": "stop"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        if body["model"] == "tui" and msgs[-1].get("content") == "next task":
            return self.send(200, {"choices": [{"index": 0, "message": {"content": "queued reply"}, "finish_reason": "stop"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        tokens = len(raw) // 3
        route = self.path.replace("/responses", "/chat/completions")
        if route == "/small/v1/chat/completions" and tokens > 2200:
            return self.send(400, {"error": {"message": "This model's maximum context length is 2200 tokens. "
                                             "However, your messages resulted in %d tokens." % tokens,
                                             "code": "context_length_exceeded"}})
        if route not in ("/v1/chat/completions", "/small/v1/chat/completions", "/big/v1/chat/completions", "/echo/v1/chat/completions"):
            return self.send(404, {"error": {"message": "no such path " + self.path}})
        if self.headers.get("Authorization") == "Bearer wrong":
            return self.send(401, {"error": {"message": "Incorrect API key provided"}})
        if body["model"] == "badjson":
            return self.send(200, b"{")
        if body["model"] == "session":
            if msgs[-1].get("content") == "recall":
                assert any(m.get("role") == "user" and m.get("content") == "remember SESSION-MARKER" for m in msgs[:-1])
                assert any(m.get("role") == "assistant" and m.get("content") == "session saved" for m in msgs[:-1])
                return self.send(200, {"choices": [{"message": {"content": "session recalled"}}]})
            return self.send(200, {"choices": [{"message": {"content": "session saved"}}]})
        if body["model"] == "finish":
            return self.send(200, {"choices": [{"message": {"content": "finished with finish"}}]})
        if route == "/echo/v1/chat/completions":
            return self.send(200, {"choices": [{"message": {"content": "echoed"}}]})
        if body["model"] == "think":
            thinking = "first thought\nsecond thought\nthird thought\nfinal thought"
            msg = {"role": "assistant", "content": "thought through", "reasoning_content": thinking}
            return self.send(200, {"id": "x", "model": body["model"],
                                   "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}],
                                   "usage": {"prompt_tokens": tokens, "completion_tokens": 24, "total_tokens": tokens + 24}})
        if body["model"] == "loop":
            return self.send(200, {"choices": [{"message": {"tool_calls": [call(0, "sh", {"command": "true"})]}}]})
        n = sum(1 for m in msgs if m["role"] == "tool")
        steps = STEPS if route == "/v1/chat/completions" else BIG
        if n < len(steps):
            msg = {"role": "assistant", "content": None, "tool_calls": [call(n, *steps[n])]}
        else:
            msg = {"role": "assistant", "content": "Готово: hello.c prints a greeting."}
        self.send(200, {"id": "x", "object": "chat.completion", "model": body["model"],
                        "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}],
                        "usage": {"prompt_tokens": tokens, "completion_tokens": 20, "total_tokens": tokens + 20}}, n == 1)

    def response_object(self, obj):
        msg = obj["choices"][0]["message"]
        output = []
        if obj.get("model") == "think":
            thinking = msg.get("reasoning_content", "")
            output.append({"type": "reasoning", "id": "rs_think", "summary": [{"type": "summary_text", "text": thinking}],
                           "encrypted_content": "opaque-think"})
        for c in msg.get("tool_calls", []):
            i = c["id"][5:]
            output.extend([{"type": "reasoning", "id": "rs_" + i, "summary": [], "encrypted_content": "opaque-" + i},
                           {"type": "function_call", "id": "fc_" + i, "call_id": c["id"], **c["function"]}])
        if msg.get("content"):
            output.append({"type": "message", "role": "assistant", "content": [{"type": "output_text", "text": msg["content"]}]})
        usage = obj.get("usage", {})
        return {"id": "resp_x", "status": "completed", "output": output,
                "usage": {"input_tokens": usage.get("prompt_tokens", 0), "output_tokens": usage.get("completion_tokens", 0)}}

    def pieces(self, s, width=9):
        return [s[i:i + width] for i in range(0, len(s), width)] or [""]

    def sse(self, events):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for event in events:
            payload = b"[DONE]" if event is None else json.dumps(event, ensure_ascii=False).encode()
            packet = b"data: " + payload + b"\n\n"
            for i in range(0, len(packet), 23):
                part = packet[i:i + 23]
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
        self.wfile.write(b"0\r\n\r\n")
        self.close_connection = True

    def stream_chat(self, obj):
        msg = obj["choices"][0]["message"]
        events = []
        for piece in self.pieces(msg.get("reasoning_content") or msg.get("reasoning") or "", 13):
            if piece:
                events.append({"choices": [{"index": 0, "delta": {"reasoning_content": piece}, "finish_reason": None}]})
        for piece in self.pieces(msg.get("content") or ""):
            if piece:
                events.append({"choices": [{"index": 0, "delta": {"content": piece}, "finish_reason": None}]})
        for index, c in enumerate(msg.get("tool_calls", [])):
            args = c["function"]["arguments"]
            cuts = self.pieces(args, 17)
            for n, piece in enumerate(cuts):
                delta = {"index": index, "function": {"arguments": piece}}
                if n == 0:
                    delta.update({"id": c["id"], "type": "function"})
                    delta["function"]["name"] = c["function"]["name"]
                events.append({"choices": [{"index": 0, "delta": {"tool_calls": [delta]}, "finish_reason": None}]})
        reason = "tool_calls" if msg.get("tool_calls") else obj["choices"][0].get("finish_reason", "stop")
        events.append({"choices": [{"index": 0, "delta": {}, "finish_reason": reason}]})
        if obj.get("usage"):
            events.append({"choices": [], "usage": obj["usage"]})
        events.append(None)
        self.sse(events)

    def stream_responses(self, obj):
        events = []
        reasoning = ""
        for item in obj["output"]:
            if item.get("type") == "reasoning":
                reasoning += "".join(part.get("text", "") for part in item.get("summary", []))
        for piece in self.pieces(reasoning, 13):
            if piece:
                events.append({"type": "response.reasoning_summary_text.delta", "delta": piece})
        text = ""
        for item in obj["output"]:
            if item.get("type") == "message":
                text += "".join(part.get("text", "") for part in item.get("content", []))
        for piece in self.pieces(text):
            if piece:
                events.append({"type": "response.output_text.delta", "delta": piece})
        events.append({"type": "response.completed", "response": obj})
        self.sse(events)

    def send(self, code, obj, chunked=False):
        if getattr(self, "is_responses", False) and code == 200 and isinstance(obj, dict) and "choices" in obj:
            obj = self.response_object(obj)
            if getattr(self, "want_stream", False):
                return self.stream_responses(obj)
        elif getattr(self, "want_stream", False) and code == 200 and isinstance(obj, dict) and "choices" in obj:
            return self.stream_chat(obj)
        data = obj if isinstance(obj, bytes) else json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Connection", "close")
        if chunked:
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(0, len(data), 50):
                part = data[i:i + 50]
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        self.close_connection = True


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


if __name__ == "__main__":
    srv = S(("127.0.0.1", 0), H)
    with open(os.path.join(out, "port"), "w") as f:
        f.write(str(srv.server_address[1]))
    srv.serve_forever()

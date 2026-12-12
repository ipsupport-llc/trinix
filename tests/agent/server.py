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
import http.server, json, os, select, socket, socketserver, struct, sys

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
    flaky_seen = 0

    def send_status(self, code, retry_after=None):
        data = json.dumps({"error": {"message": "busy, try again"}}).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        if retry_after is not None:
            self.send_header("Retry-After", str(retry_after))
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(data)
        self.close_connection = True

    def log_message(self, *a): pass

    def clean(self, msgs):
        """no two user messages in a row and just the one task: what a
        conversation must look like after a failed exchange was
        taken back out of it"""
        roles = [m.get("role") for m in msgs]
        joined = " ".join(roles)
        users = [m.get("content") or "" for m in msgs if m.get("role") == "user"]
        return "user user" not in joined and users == ["check now"]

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
        if body["model"] == "tui" and msgs[-1].get("content") == "stream-scroll":
            head = (b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    b"Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n")

            def chunk(text):
                event = json.dumps({"choices": [{"index": 0, "delta": {"content": text}, "finish_reason": None}]}).encode()
                packet = b"data: " + event + b"\n\n"
                return b"%x\r\n%s\r\n" % (len(packet), packet)

            def wait_file(name):
                # as long as the pty driver's own step bound (300 s):
                # a loaded host makes the guest slow, never wrong
                for _ in range(6000):
                    if os.path.exists(os.path.join(out, name)):
                        return True
                    select.select([], [], [], .05)
                return False

            self.connection.sendall(head + chunk("scroll piece one\n"))
            with open(os.path.join(out, "stream-scroll-started"), "w") as f:
                f.write("ready")
            try:
                if wait_file("scroll-go"):
                    self.connection.sendall(chunk("scroll piece two\n"))
                    if wait_file("scroll-go2"):
                        event = json.dumps({"choices": [{"index": 0, "delta": {"content": "scroll done"}, "finish_reason": "stop"}]}).encode()
                        packet = b"data: " + event + b"\n\ndata: [DONE]\n\n"
                        self.connection.sendall(b"%x\r\n%s\r\n0\r\n\r\n" % (len(packet), packet))
            except OSError:
                pass
            self.close_connection = True
            return
        # the task the latest rounds belong to: the last user message
        # (a match anywhere in the history would fire again for every
        # later task of the same session)
        last_user = next((m.get("content") for m in reversed(msgs) if m.get("role") == "user"), "")
        if body["model"] == "tui" and msgs[-1].get("content") == "sleep tool":
            msg = {"role": "assistant", "content": None,
                   "tool_calls": [call(0, "sh", {"command": "sleep 30 & sleep 30"})]}
            return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
        if body["model"] == "tui" and last_user == "timeout tool":
            if msgs[-1].get("role") == "user":
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "sh", {"command": "sleep 30 & sleep 30", "timeout": 2})]}
                return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
            if msgs[-1].get("role") == "tool":
                assert "timed out after 2 s" in msgs[-1].get("content", "") and "[exit status 124]" in msgs[-1].get("content", "")
                return self.send(200, {"choices": [{"index": 0, "message": {"content": "timeout status kept"}, "finish_reason": "stop"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        if body["model"] == "tui" and last_user == "exit tool":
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
        if body["model"] == "tui" and msgs[-1].get("content") == "manylines":
            cmd = 'i=0; while [ $i -lt 20 ]; do echo "output line $i"; i=$((i+1)); done'
            msg = {"role": "assistant", "content": None, "tool_calls": [call(0, "sh", {"command": cmd})]}
            return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
        if (body["model"] == "tui" and msgs[-1].get("role") == "tool" and len(msgs) >= 3
                and msgs[-3].get("content") == "manylines"):
            return self.send(200, {"choices": [{"index": 0, "message": {"content": "many done"}, "finish_reason": "stop"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        if body["model"] == "tui" and (msgs[-1].get("content") or "").split(" ")[0] == "heredoc":
            # a three-line command whose middle line is a comment:
            # only /cmd, never the header or the output, shows it
            cmd = "echo hd-first\n# hd-secret-line\necho hd-last"
            msg = {"role": "assistant", "content": None, "tool_calls": [call(0, "sh", {"command": cmd})]}
            return self.send(200, {"choices": [{"index": 0, "message": msg, "finish_reason": "tool_calls"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
        if body["model"] == "tui" and msgs[-1].get("role") == "tool" and last_user.split(" ")[0] == "heredoc":
            return self.send(200, {"choices": [{"index": 0, "message": {"content": "heredoc done" + last_user[len("heredoc"):]}, "finish_reason": "stop"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        if body["model"] == "tui" and msgs[-1].get("role") == "user":
            last = msgs[-1].get("content") or ""
            goal_sent = "Standing goal:" in (msgs[0].get("content") or "")
            if last == "goalwork":
                text = "goal step one" if goal_sent else "no goal seen"
                return self.send(200, {"choices": [{"index": 0, "message": {"content": text}, "finish_reason": "stop"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
            if last.startswith("Continue toward the standing goal") and any(
                    (m.get("content") or "") == "goalwork" for m in msgs):
                return self.send(200, {"choices": [{"index": 0, "message": {"content": "goal step two\nGOAL DONE"}, "finish_reason": "stop"}],
                                       "usage": {"prompt_tokens": 100, "completion_tokens": 7}})
        content = msgs[-1].get("content") or ""
        if body["model"] == "tui" and content.split(" ")[0] == "showcase":
            # "showcase TAG" ends "Done now TAG.": a pass's own end, not
            # an older answer still on the screen
            tag = content[len("showcase"):]
            text = ("# Plan for today\n\nWe will **build it well** and run `make test`, then check "
                    "the long line with привет мир and many more plain words so it wraps around "
                    "the end of a narrow screen without losing a single word at the edge.\n\n"
                    "```c\nint main(void) { return 0; }\n```\n\n- first thing\n- second thing\n\nDone now" + tag + ".")
            return self.send(200, {"choices": [{"index": 0, "message": {"content": text}, "finish_reason": "stop"}],
                                   "usage": {"prompt_tokens": 100, "completion_tokens": 40}})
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
        if body["model"] == "needkey":
            # a key-requiring endpoint: no Authorization header at all
            # gets the 401 a live server sends; the header seen is
            # recorded so a test can tell which key was sent
            auth = self.headers.get("Authorization")
            with open(os.path.join(out, "needkey-auth"), "a") as f:
                f.write((auth or "-") + "\n")
            if not auth:
                return self.send(401, {"error": {"message": "missing API key"}})
            return self.send(200, {"choices": [{"message": {"content": "key ok"}}]})
        if body["model"] == "badjson":
            return self.send(200, b"{")
        if body["model"] == "flaky":
            H.flaky_seen += 1
            if H.flaky_seen <= 2:
                return self.send_status(503, 0)
            return self.send(200, {"choices": [{"message": {"content": "flaky ok"}}]})
        if body["model"].startswith("always"):
            return self.send_status(int(body["model"][6:]), 0)
        if body["model"] == "sseerror":
            return self.sse([{"choices": [{"index": 0, "delta": {"content": "partial "}, "finish_reason": None}]},
                             {"error": {"message": "stream blew up"}}, None])
        if body["model"] == "earlyend":
            return self.sse([{"choices": [{"index": 0, "delta": {"content": "partial"}, "finish_reason": None}]}])
        if body["model"] == "empty":
            return self.send(200, {"choices": [{"message": {"content": ""}, "finish_reason": "stop"}]})
        if body["model"] in ("thinkonly", "thinkstuck", "thinkonlyplain"):
            # a thinking model that spends the answer on reasoning:
            # reasoning only, no content, no tool call, finish stop.
            # thinkonly answers when asked for the answer itself;
            # thinkstuck never does; a later "check now" task in the
            # same session reports whether the failed exchange was
            # taken back out of the conversation
            texts = [m.get("content") or "" for m in msgs]
            if texts and texts[-1] == "check now":
                return self.send(200, {"choices": [{"message": {"content": "clean after failure" if self.clean(msgs) else "dirty after failure"}}]})
            if body["model"] != "thinkstuck" and any("only reasoning, with no answer" in t for t in texts):
                return self.send(200, {"choices": [{"message": {"content": "answer after thinking"}, "finish_reason": "stop"}]})
            if body["model"] == "thinkonlyplain":
                self.want_stream = False    # the same, as one plain JSON answer
                msg = {"role": "assistant", "content": "", "reasoning_content": "quiet thought"}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "stop"}],
                                       "usage": {"prompt_tokens": 10, "completion_tokens": 4}})
            return self.sse([
                {"choices": [{"index": 0, "delta": {"reasoning_content": "thinking hard\nstill "}, "finish_reason": None}]},
                {"choices": [{"index": 0, "delta": {"reasoning_content": "thinking"}, "finish_reason": None}]},
                {"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}]},
                {"choices": [], "usage": {"prompt_tokens": 10, "completion_tokens": 6}}, None])
        if body["model"] == "resetstream":
            # one streamed piece, then the connection is reset: what
            # a server dying under a long context does mid-answer.
            # A later "check now" task gets the clean check instead.
            texts = [m.get("content") or "" for m in msgs]
            if texts and texts[-1] == "check now":
                return self.send(200, {"choices": [{"message": {"content": "clean after reset" if self.clean(msgs) else "dirty after reset"}}]})
            head = (b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    b"Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n")
            event = json.dumps({"choices": [{"index": 0, "delta": {"content": "partial reply "}, "finish_reason": None}]}).encode()
            packet = b"data: " + event + b"\n\n"
            self.connection.sendall(head + b"%x\r\n%s\r\n" % (len(packet), packet))
            select.select([], [], [], .5)     # let the piece arrive before the reset discards it
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            self.connection.close()
            self.close_connection = True
            return
        if body["model"] == "arraycontent":
            return self.send(200, {"choices": [{"message": {"content": [{"type": "text", "text": "array "},
                                                                         {"type": "text", "text": "content ok"}]},
                                                "finish_reason": "stop"}]})
        if body["model"] == "lengthcall":
            texts = [m.get("content") or "" for m in msgs]
            if any("cut off by the output limit" in t for t in texts):
                return self.send(200, {"choices": [{"message": {"content": "recovered after length"}, "finish_reason": "stop"}]})
            if any(m.get("role") == "tool" for m in msgs):
                return self.send(200, {"choices": [{"message": {"content": "ran the truncated call"}, "finish_reason": "stop"}]})
            args = json.dumps({"path": "cut.txt", "content": "should not happen"})
            return self.sse([
                {"choices": [{"index": 0, "delta": {"tool_calls": [{"index": 0, "id": "call_0", "type": "function",
                                                                     "function": {"name": "write", "arguments": args}}]},
                              "finish_reason": None}]},
                {"choices": [{"index": 0, "delta": {}, "finish_reason": "length"}]},
                {"choices": [], "usage": {"prompt_tokens": 10, "completion_tokens": 5}}, None])
        if body["model"] == "sleeptool":
            if any(m.get("role") == "tool" for m in msgs):
                result = msgs[-1].get("content", "")
                ok = "timed out after 2 s" in result and "[exit status 124]" in result
                return self.send(200, {"choices": [{"message": {"content": "timeout ok" if ok else "no timeout note"}}]})
            msg = {"role": "assistant", "content": None,
                   "tool_calls": [call(0, "sh", {"command": "sleep 30", "timeout": 2})]}
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "bigout":
            if any(m.get("role") == "tool" for m in msgs):
                result = msgs[-1].get("content", "")
                ok = result.startswith("line 0 ") and "line 19999 " in result and "left out" in result and len(result) < 20000
                return self.send(200, {"choices": [{"message": {"content": "big output capped" if ok else "big output wrong"}}]})
            cmd = 'i=0; while [ $i -lt 20000 ]; do echo "line $i xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"; i=$((i+1)); done'
            msg = {"role": "assistant", "content": None, "tool_calls": [call(0, "sh", {"command": cmd})]}
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "bigwrite":
            n = sum(1 for m in msgs if m["role"] == "tool")
            if n == 0:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "write", {"path": "big.txt", "content": "BLOB" + "x" * 9000})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}],
                                       "usage": {"prompt_tokens": tokens, "completion_tokens": 20}})
            if n <= 3:
                msg = {"role": "assistant", "content": None, "tool_calls": [call(n, *BIG[0])]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}],
                                       "usage": {"prompt_tokens": tokens, "completion_tokens": 20}})
            blob = ""
            for m in msgs:
                for c in m.get("tool_calls") or []:
                    if c["function"]["name"] == "write":
                        blob = c["function"]["arguments"]
            ok = "content of this earlier write was dropped" in blob and "x" * 100 not in blob
            return self.send(200, {"choices": [{"message": {"content": "write stubbed" if ok else "write not stubbed"}}]})
        if body["model"] == "thinktool":
            if any(m.get("role") == "tool" for m in msgs):
                echoed = any(m.get("reasoning_content") == "deep thought" for m in msgs if m.get("role") == "assistant")
                return self.send(200, {"choices": [{"message": {"content": "reasoning echoed" if echoed else "reasoning lost"}}]})
            msg = {"role": "assistant", "content": None, "reasoning_content": "deep thought",
                   "tool_calls": [call(0, "write", {"path": "thinktool.txt", "content": "thought\n"})]}
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "checkcap":
            user = [m.get("content") or "" for m in msgs if m.get("role") == "user"]
            ok = user and len(user[0]) <= 13000 and "left out" in user[0]
            return self.send(200, {"choices": [{"message": {"content": "message capped" if ok else "message not capped"}}]})
        if body["model"] == "aliases":
            n = sum(1 for m in msgs if m["role"] == "tool")
            steps = [("Write", {"file_path": "alias.txt", "content": "one\ntwo\none\n"}),
                     ("Edit", {"file_path": "alias.txt", "old_string": "one", "new_string": "uno", "replace_all": True}),
                     ("Read", {"file_path": "alias.txt"})]
            if n < len(steps):
                msg = {"role": "assistant", "content": None, "tool_calls": [call(n, *steps[n])]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            ok = msgs[-1].get("content", "").count("uno") == 2
            return self.send(200, {"choices": [{"message": {"content": "aliases ok" if ok else "aliases wrong"}}]})
        if body["model"] == "failloop":
            msg = {"role": "assistant", "content": None,
                   "tool_calls": [call(0, "edit", {"path": "nope.txt", "old": "x", "new": "y"})]}
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "rosh":
            n = sum(1 for m in msgs if m["role"] == "tool")
            steps = [("sh", {"command": "ls"}), ("sh", {"command": "touch rosh-made"})]
            if n < len(steps):
                msg = {"role": "assistant", "content": None, "tool_calls": [call(n, *steps[n])]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            return self.send(200, {"choices": [{"message": {"content": "rosh done"}}]})
        if body["model"] == "badedit":
            n = sum(1 for m in msgs if m["role"] == "tool")
            if n == 0:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "write", {"path": "close.txt", "content": "alpha\nbeta gamma\ndelta\n"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            if n == 1:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(1, "edit", {"path": "close.txt", "old": "beta  gamma", "new": "B"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            if n == 2:
                ok = "closest is line 2" in msgs[-1].get("content", "")
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(2, "edit", {"path": "close.txt", "old": "beta gamma", "new": "B"})]}
                if not ok:
                    return self.send(200, {"choices": [{"message": {"content": "closest missing"}}]})
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            return self.send(200, {"choices": [{"message": {"content": "closest ok"}}]})
        if body["model"] == "showcase":
            # one answer with everything the display must handle: a
            # heading, bold and inline code in a long Cyrillic line,
            # a fenced code block, a list and an emoji
            text = ("# Plan for today\n\nWe will **build it well** and run `make test`, then check "
                    "the long line with привет мир and many more plain words so it wraps around "
                    "the end of a narrow screen without losing a single word at the edge.\n\n"
                    "```c\nint main(void) { return 0; }\n```\n\n- first thing\n- second thing\n\nDone 🙂 now.")
            return self.send(200, {"choices": [{"message": {"content": text}}]})
        if body["model"] == "emoji":
            return self.send(200, {"choices": [{"message": {"content": "Привет! 🙂 готово"}}]})
        if body["model"] == "emojiesc":
            # the same character as a JSON \u surrogate pair in a
            # plain (unstreamed) answer
            return self.send(200, b'{"choices":[{"message":{"content":"hi \\ud83d\\ude42 ok"},"finish_reason":"stop"}]}')
        if body["model"] == "cjk":
            n = sum(1 for m in msgs if m["role"] == "tool")
            if n == 0:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "write", {"path": "cjk.txt", "content": "café 中文 日本語 😀 привет\n"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            if n == 1:
                if "warning: 6 characters could not be represented" not in msgs[-1].get("content", ""):
                    return self.send(200, {"choices": [{"message": {"content": "cjk write not warned"}}]})
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(1, "edit", {"path": "cjk.txt", "old": "café", "new": "中文"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            ok = "warning: 2 characters could not be represented" in msgs[-1].get("content", "")
            return self.send(200, {"choices": [{"message": {"content": "cjk warned" if ok else "cjk edit not warned"}}]})
        if body["model"] == "sampling":
            with open(os.path.join(out, "sampling"), "a") as f:
                f.write(json.dumps({"temperature": body.get("temperature"), "max_tokens": body.get("max_tokens"),
                                    "max_output_tokens": body.get("max_output_tokens")}) + "\n")
            return self.send(200, {"choices": [{"message": {"content": "sampling checked"}}]})
        if body["model"] in ("textcall", "fencecall", "xmlcall"):
            fname = body["model"] + ".txt"
            if any(m.get("role") == "tool" for m in msgs):
                return self.send(200, {"choices": [{"message": {"content": body["model"] + " done"}}]})
            payload = json.dumps({"name": "write", "arguments": {"path": fname, "content": "via " + body["model"] + "\n"}})
            if body["model"] == "textcall":
                text = "Writing the file.\n<tool_call>" + payload + "</tool_call>"
            elif body["model"] == "fencecall":
                text = "Here is the call:\n```json\n" + payload + "\n```"
            else:
                text = ("<tool_call>\n<function=write>\n<parameter=path>\n" + fname + "\n</parameter>\n"
                        "<parameter=content>\nvia xmlcall\n</parameter>\n</function>\n</tool_call>")
            return self.send(200, {"choices": [{"message": {"content": text}, "finish_reason": "stop"}]})
        if body["model"] == "objargs":
            if any(m.get("role") == "tool" for m in msgs):
                return self.send(200, {"choices": [{"message": {"content": "object args done"}}]})
            msg = {"role": "assistant", "content": None, "tool_calls": [
                {"id": "call_0", "type": "function", "function": {"name": "write",
                 "arguments": {"path": "objargs.txt", "content": "object args\n"}}}]}
            self.want_stream = False    # a plain JSON answer, arguments as an object
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "announce":
            texts = [m.get("content") or "" for m in msgs]
            if any(m.get("role") == "tool" for m in msgs):
                return self.send(200, {"choices": [{"message": {"content": "announce done"}}]})
            if any("called no tool" in t for t in texts):
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "write", {"path": "announce.txt", "content": "nudged\n"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            return self.send(200, {"choices": [{"message": {"content": "Now I'll write the file."}, "finish_reason": "stop"}]})
        if body["model"] == "session":
            if msgs[-1].get("content") == "recall":
                assert any(m.get("role") == "user" and m.get("content") == "remember SESSION-MARKER" for m in msgs[:-1])
                assert any(m.get("role") == "assistant" and m.get("content") == "session saved" for m in msgs[:-1])
                return self.send(200, {"choices": [{"message": {"content": "session recalled"}}]})
            return self.send(200, {"choices": [{"message": {"content": "session saved"}}]})
        if body["model"] == "finish":
            return self.send(200, {"choices": [{"message": {"content": "finished with finish"}}]})
        if body["model"] in ("goaldone", "goalnever"):
            texts = [m.get("content") or "" for m in msgs]
            if "Standing goal: GOAL-MARKER" not in texts[0]:
                return self.send(200, {"choices": [{"message": {"content": "no goal seen"}}]})
            if body["model"] == "goaldone" and any(t.startswith("Continue toward the standing goal") for t in texts):
                return self.send(200, {"choices": [{"message": {"content": "goal work finished\nGOAL DONE"}}]})
            return self.send(200, {"choices": [{"message": {"content": "goal step one" if body["model"] == "goaldone" else "still working on goal"}}]})
        if body["model"] == "heredoc":
            if any(m.get("role") == "tool" for m in msgs):
                return self.send(200, {"choices": [{"message": {"content": "heredoc done"}}]})
            cmd = "cat > hd.txt <<'EOF'\nfirst body\nsecond body\nEOF\ncat hd.txt"
            msg = {"role": "assistant", "content": None, "tool_calls": [call(0, "sh", {"command": cmd})]}
            return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
        if body["model"] == "bigedit":
            n = sum(1 for m in msgs if m["role"] == "tool")
            old = "\n".join("old%d" % i for i in range(1, 9))
            new = "\n".join("new%d" % i for i in range(1, 9))
            if n == 0:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(0, "write", {"path": "big.txt", "content": old + "\n"})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            if n == 1:
                msg = {"role": "assistant", "content": None,
                       "tool_calls": [call(1, "edit", {"path": "big.txt", "old": old, "new": new})]}
                return self.send(200, {"choices": [{"message": msg, "finish_reason": "tool_calls"}]})
            return self.send(200, {"choices": [{"message": {"content": "bigedit done"}}]})
        if route == "/echo/v1/chat/completions":
            # a task of several lines (a paste, Alt-Enter) arrives whole
            last = (msgs[-1].get("content") or "") if msgs[-1].get("role") == "user" else ""
            n = len(last.split("\n"))
            system = msgs[0].get("content") or "" if msgs and msgs[0].get("role") == "system" else ""
            seen = " (skills: " + ", ".join(sorted(w.split(":")[0][2:] for w in system.split("\n") if w.startswith("- ") and "SKILL.md" in w)) + ")" if "Skills:" in system else ""
            return self.send(200, {"choices": [{"message": {"content": ("echoed" if n < 2 else
                                   f"echoed {n} lines, the last: {last.split(chr(10))[-1]}") + seen}}]})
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

#!/usr/bin/env python3
"""Mock Anthropic/OpenAI SSE server for hch end-to-end testing."""
import json, sys
from http.server import BaseHTTPRequestHandler, HTTPServer

def sse(lines):
    return "".join(lines).encode()

ANTH_TOOL = [
  'event: message_start\r\n',
  'data: {"type":"message_start","message":{"usage":{"input_tokens":120,"output_tokens":1,"cache_read_input_tokens":50,"cache_creation_input_tokens":70}}}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Running the command now. "}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":0}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_01","name":"bash","input":{}}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"{\\\"command\\\": \\\"echo MOCK_"}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"OK\\\"}"}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":1}\r\n\r\n',
  'event: message_delta\r\n',
  'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":33}}\r\n\r\n',
  'event: message_stop\r\n',
  'data: {"type":"message_stop"}\r\n\r\n',
]
ANTH_FINAL = [
  'event: message_start\r\n',
  'data: {"type":"message_start","message":{"usage":{"input_tokens":200,"output_tokens":1,"cache_read_input_tokens":50,"cache_creation_input_tokens":70}}}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"The tool output said: "}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"MOCK_OK. Done! [TASK_COMPLETE]"}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":0}\r\n\r\n',
  'event: message_delta\r\n',
  'data: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":18}}\r\n\r\n',
  'event: message_stop\r\n',
  'data: {"type":"message_stop"}\r\n\r\n',
]
# write_file scenario: used when user text contains "writefile"
def anth_write():
    body = '{"path": "solution.txt", "content": "MOCK_OK solution\\n"}'
    half = len(body) // 2
    p1, p2 = body[:half], body[half:]
    e = lambda s: s.replace('\\', '\\\\').replace('"', '\\"')
    return [
      'event: message_start\r\n',
      'data: {"type":"message_start","message":{"usage":{"input_tokens":100,"output_tokens":1}}}\r\n\r\n',
      'event: content_block_start\r\n',
      'data: {"type":"content_block_start","index":0,"content_block":{"type":"tool_use","id":"toolu_w","name":"write_file","input":{}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p1)}"}}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p2)}"}}}}\r\n\r\n',
      'event: content_block_stop\r\n',
      'data: {"type":"content_block_stop","index":0}\r\n\r\n',
      'event: message_delta\r\n',
      'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":25}}\r\n\r\n',
      'event: message_stop\r\n',
      'data: {"type":"message_stop"}\r\n\r\n',
    ]
# todo_write scenario: user text contains "playtodo"
def anth_todo():
    body = ('{"todos":[{"content":"write tests","status":"in_progress"},'
            '{"content":"run them","status":"pending"}]}')
    half = len(body) // 2
    p1, p2 = body[:half], body[half:]
    e = lambda s: s.replace('\\', '\\\\').replace('"', '\\"')
    return [
      'event: message_start\r\n',
      'data: {"type":"message_start","message":{"usage":{"input_tokens":90,"output_tokens":1}}}\r\n\r\n',
      'event: content_block_start\r\n',
      'data: {"type":"content_block_start","index":0,"content_block":{"type":"tool_use","id":"toolu_t","name":"todo_write","input":{}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p1)}"}}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p2)}"}}}}\r\n\r\n',
      'event: content_block_stop\r\n',
      'data: {"type":"content_block_stop","index":0}\r\n\r\n',
      'event: message_delta\r\n',
      'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":30}}\r\n\r\n',
      'event: message_stop\r\n',
      'data: {"type":"message_stop"}\r\n\r\n',
    ]
# background bash scenario: user text contains "goback"
def anth_bash_bg():
    body = '{"command":"echo BG_TASK_OK; sleep 0.1","run_in_background":true}'
    half = len(body) // 2
    p1, p2 = body[:half], body[half:]
    e = lambda s: s.replace('\\', '\\\\').replace('"', '\\"')
    return [
      'event: message_start\r\n',
      'data: {"type":"message_start","message":{"usage":{"input_tokens":80,"output_tokens":1}}}\r\n\r\n',
      'event: content_block_start\r\n',
      'data: {"type":"content_block_start","index":0,"content_block":{"type":"tool_use","id":"toolu_b","name":"bash","input":{}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p1)}"}}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p2)}"}}}}\r\n\r\n',
      'event: content_block_stop\r\n',
      'data: {"type":"content_block_stop","index":0}\r\n\r\n',
      'event: message_delta\r\n',
      'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":28}}\r\n\r\n',
      'event: message_stop\r\n',
      'data: {"type":"message_stop"}\r\n\r\n',
    ]
# web_fetch scenario: user text contains "webfetch"
ANTH_WF = [
  'event: message_start\r\n',
  'data: {"type":"message_start","message":{"usage":{"input_tokens":95,"output_tokens":1}}}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Fetching. "}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":0}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_f","name":"web_fetch","input":{}}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"{\\"url\\": \\"http://127.0.0.1:8402/page.html\\"}"}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":1}\r\n\r\n',
  'event: message_delta\r\n',
  'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":22}}\r\n\r\n',
  'event: message_stop\r\n',
  'data: {"type":"message_stop"}\r\n\r\n',
]
# recovery after an overflow-400 -> compact: plain text final
ANTH_RECOVER = [
  'event: message_start\r\n',
  'data: {"type":"message_start","message":{"usage":{"input_tokens":60,"output_tokens":1}}}\r\n\r\n',
  'event: content_block_start\r\n',
  'data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n',
  'event: content_block_delta\r\n',
  'data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"recovered after compact. Done!"}}\r\n\r\n',
  'event: content_block_stop\r\n',
  'data: {"type":"content_block_stop","index":0}\r\n\r\n',
  'event: message_delta\r\n',
  'data: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":8}}\r\n\r\n',
  'event: message_stop\r\n',
  'data: {"type":"message_stop"}\r\n\r\n',
]
OVERFLOW_400 = b'{"type":"error","error":{"type":"invalid_request_error","message":"prompt is too long: 250001 tokens > 200000 maximum; reduce the length of the messages"}}'
SUMMARY_A = b'{"type":"message","role":"assistant","content":[{"type":"text","text":"MOCK_SUMMARY bullet points"}],"usage":{"input_tokens":50,"output_tokens":10}}'
SUMMARY_O = b'{"choices":[{"message":{"role":"assistant","content":"MOCK_SUMMARY bullet points"},"finish_reason":"stop"}]}'

# generic single-text SSE stream + generic single-tool-call SSE stream
def anth_text(txt):
    e = txt.replace('\\', '\\\\').replace('"', '\\"')
    return [
      'event: message_start\r\n',
      'data: {"type":"message_start","message":{"usage":{"input_tokens":60,"output_tokens":1}}}\r\n\r\n',
      'event: content_block_start\r\n',
      'data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"text_delta","text":"{e}"}}}}\r\n\r\n',
      'event: content_block_stop\r\n',
      'data: {"type":"content_block_stop","index":0}\r\n\r\n',
      'event: message_delta\r\n',
      'data: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":9}}\r\n\r\n',
      'event: message_stop\r\n',
      'data: {"type":"message_stop"}\r\n\r\n',
    ]
def anth_toolcall(name, tid, body):
    half = len(body) // 2
    p1, p2 = body[:half], body[half:]
    e = lambda s: s.replace('\\', '\\\\').replace('"', '\\"')
    return [
      'event: message_start\r\n',
      'data: {"type":"message_start","message":{"usage":{"input_tokens":80,"output_tokens":1}}}\r\n\r\n',
      'event: content_block_start\r\n',
      f'data: {{"type":"content_block_start","index":0,"content_block":{{"type":"tool_use","id":"{tid}","name":"{name}","input":{{}}}}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p1)}"}}}}}}\r\n\r\n',
      'event: content_block_delta\r\n',
      f'data: {{"type":"content_block_delta","index":0,"delta":{{"type":"input_json_delta","partial_json":"{e(p2)}"}}}}}}\r\n\r\n',
      'event: content_block_stop\r\n',
      'data: {"type":"content_block_stop","index":0}\r\n\r\n',
      'event: message_delta\r\n',
      'data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":21}}\r\n\r\n',
      'event: message_stop\r\n',
      'data: {"type":"message_stop"}\r\n\r\n',
    ]
def alltext(payload):
    parts = []
    for m in payload.get("messages", []):
        c = m.get("content")
        if isinstance(c, str): parts.append(c)
        elif isinstance(c, list):
            for b in c:
                if isinstance(b, dict):
                    parts.append(str(b.get("text", "")))
                    parts.append(str(b.get("content", "")))
    return " ".join(parts)

OAI_TOOL = [
  'data: {"choices":[{"delta":{"content":"Calling bash. "}}]}\r\n\r\n',
  'data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"bash","arguments":"{\\\"comma"}}]}}]}\r\n\r\n',
  'data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"nd\\\": \\\"echo MOCK_OK\\\"}"}}]}}]}\r\n\r\n',
  'data: {"choices":[{"delta":{},"finish_reason":"tool_calls"}]}\r\n\r\n',
  'data: {"choices":[],"usage":{"prompt_tokens":90,"completion_tokens":20}}\r\n\r\n',
  'data: [DONE]\r\n\r\n',
]
OAI_FINAL = [
  'data: {"choices":[{"delta":{"content":"Got MOCK_OK back. All done!"}}]}\r\n\r\n',
  'data: {"choices":[{"delta":{},"finish_reason":"stop"}]}\r\n\r\n',
  'data: {"choices":[],"usage":{"prompt_tokens":150,"completion_tokens":12}}\r\n\r\n',
  'data: [DONE]\r\n\r\n',
]

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_POST(self):
        n = int(self.headers.get("content-length", "0"))
        body = self.rfile.read(n).decode()
        try: payload = json.loads(body)
        except Exception: payload = {}
        if self.headers.get("x-api-key") == "bad" or self.headers.get("authorization") == "Bearer bad":
            out = b'{"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}}'
            self.send_response(401)
            self.send_header("content-length", str(len(out)))
            self.end_headers(); self.wfile.write(out); return
        if "messages" not in payload:
            out = b'{"error":{"message":"bad request"}}'
            self.send_response(400)
        elif payload.get("stream") is False:            # one-shot summarize round
            out = SUMMARY_A if self.path.endswith("/messages") else SUMMARY_O
            self.send_response(200)
            self.send_header("content-type", "application/json")
            self.send_header("content-length", str(len(out)))
            self.end_headers(); self.wfile.write(out); return
        elif self.path.endswith("/messages"):
            t = alltext(payload)
            compacted = ("compacted" in t or "history reset" in t)
            if "overflowme" in t and not compacted:
                self.send_response(400)
                self.send_header("content-type", "application/json")
                self.send_header("content-length", str(len(OVERFLOW_400)))
                self.end_headers(); self.wfile.write(OVERFLOW_400); return
            has_result = any(
                isinstance(m.get("content"), list) and
                any(b.get("type") == "tool_result" for b in m["content"])
                for m in payload["messages"])
            has_img = any(
                isinstance(m.get("content"), list) and
                any(isinstance(b, dict) and b.get("type") in ("image", "image_url")
                    for b in m["content"])
                for m in payload["messages"])
            if compacted:
                out = sse(ANTH_RECOVER)
            elif has_result:
                out = sse(ANTH_FINAL)
            elif "visiontest" in t:
                # answers differently depending on whether an image block actually arrived
                txt = "IMAGE_OK I can see it" if has_img else "IMAGE_MISSING no image arrived"
                out = sse(anth_text(txt))
            elif "usemcp" in t:
                out = sse(anth_toolcall("mcp__test__ping", "toolu_mcp1", '{"text":"hello-mcp"}'))
            elif "searchtest" in t:
                out = sse(anth_toolcall("web_search", "toolu_ws1", '{"query":"hch"}'))
            elif "playtodo" in t:
                out = sse(anth_todo())
            elif "webfetch" in t:
                out = sse(ANTH_WF)
            elif "goback" in t:
                out = sse(anth_bash_bg())
            elif "writefile" in t:
                out = sse(anth_write())
            else:
                out = sse(ANTH_TOOL)
            self.send_response(200)
        else:  # chat/completions
            has_result = any(m.get("role") == "tool" for m in payload["messages"])
            out = sse(OAI_FINAL if has_result else OAI_TOOL)
            self.send_response(200)
        self.send_header("content-type", "text/event-stream")
        self.send_header("content-length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8399
    HTTPServer(("127.0.0.1", port), H).serve_forever()

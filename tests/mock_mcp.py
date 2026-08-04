#!/usr/bin/env python3
"""Tiniest possible MCP stdio server (newline-delimited JSON-RPC).
Exposes one tool 'ping' that echoes with a marker so tests can prove the loop works."""
import sys, json

for line in sys.stdin:
    line = line.strip()
    if not line:
        continue
    try:
        d = json.loads(line)
    except Exception:
        continue
    m = d.get("method")
    i = d.get("id")
    if m == "initialize":
        res = {"protocolVersion": "2024-11-05", "capabilities": {"tools": {}},
               "serverInfo": {"name": "test-mcp", "version": "1.0"}}
    elif m == "notifications/initialized":
        continue
    elif m == "tools/list":
        res = {"tools": [{
            "name": "ping",
            "description": "Ping tool that echoes back with MCP_ECHO_OK marker",
            "inputSchema": {"type": "object",
                            "properties": {"text": {"type": "string"}},
                            "required": ["text"]}}]}
    elif m == "tools/call":
        txt = d.get("params", {}).get("arguments", {}).get("text", "")
        res = {"content": [{"type": "text", "text": "MCP_ECHO_OK " + txt}]}
    else:
        res = None
    if i is not None and res is not None:
        sys.stdout.write(json.dumps({"jsonrpc": "2.0", "id": i, "result": res}) + "\n")
        sys.stdout.flush()

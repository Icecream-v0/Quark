# Wiki: MCP Integration Guide

Quark natively integrates with the **Model Context Protocol (MCP)**, allowing you to connect custom datasources, external search providers, or custom filesystem/shell tools dynamically.

## How MCP Works in Quark

When hch boots, it scans `.hch/mcp.json` or `/mcp` declarations. Any configured stdio server is:
- Spawned as a child process.
- Monitored and kept active during the lifecycle.
- Plapped directly into hch's system tool prompt definitions.

Tools exposed by the server appear in hch with the prefix `mcp__server__<tool_name>`.

## Configuring Local MCP Servers

Add local or global servers inside `.hch/mcp.json`:

```json
{
  "mcpServers": {
    "sqlite-connector": {
      "command": "npx",
      "args": [
        "-y",
        "@modelcontextprotocol/server-sqlite",
        "--db",
        "production.db"
      ]
    },
    "memory-server": {
      "command": "node",
      "args": [
        "path/to/server-memory/index.js"
      ]
    }
  }
}
```

## Running & Inspecting MCP Tools

Inside the TUI, you can manage MCP server lifecycles using `/mcp` command:

- **/mcp status**: View active MCP servers, roundtrip latency, and registered tools.
- **/mcp reload**: Force restart and reload all listed servers.
- **/mcp add <name> <cmd> [args]**: Declare and bind a new stdio MCP server on the fly.

## Common MCP Security Policies

1. **Permission Check**: By default, tools exposed by MCP are treated as read-only if they don't perform writes, and read-write otherwise.
2. **Approval Loop**: Any destructive action or execution from an MCP tool will prompt the user `[y/n/a]` for explicit confirmation unless `-y` or `--auto` is enabled.

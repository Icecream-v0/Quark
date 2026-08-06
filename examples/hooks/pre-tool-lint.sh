#!/bin/bash
# HCH Pre-Tool Use Hook Example
#
# Wires into hch settings via:
# {"hooks": {"PreToolUse": "bash examples/hooks/pre-tool-lint.sh"}}
#
# Environment variables set by hch:
# $HCH_TOOL    - Name of the tool being called (e.g. edit_file, write_file)
# $HCH_ARGS    - Tool arguments as JSON
# $HCH_RESULT  - (Empty during PreToolUse)
#
# To block a tool call, exit with code 2.

echo "[PreToolHook] Inspecting tool call: $HCH_TOOL"

# Example constraint: ensure the agent doesn't write directly into core static assets
if [ "$HCH_TOOL" = "write_file" ] || [ "$HCH_TOOL" = "edit_file" ]; then
    FILEPATH=$(echo "$HCH_ARGS" | grep -o '"filepath": *"[^"]*"' | head -1 | cut -d'"' -f4)
    if [ "$FILEPATH" = "hch.c" ]; then
         echo "[PreToolHook] WARNING: Core system file hch.c is protected. Non-destructive overrides active."
         # In a real environment, you could return 2 to block the write:
         exit 2
    fi
fi

exit 0

#!/bin/bash
# HCH Post-Tool Use Hook Example
#
# Wires into hch settings via:
# {"hooks": {"PostToolUse": "bash examples/hooks/post-tool-git.sh"}}
#
# Environment variables set by hch:
# $HCH_TOOL    - Name of the tool called
# $HCH_ARGS    - Tool arguments as JSON
# $HCH_RESULT  - Tool result output
#
# Exit code from PostToolUse is ignored by hch, but logging helps transparency.

echo "[PostToolHook] Tool called: $HCH_TOOL finished with result cap validation."

if [ "$HCH_TOOL" = "write_file" ] || [ "$HCH_TOOL" = "edit_file" ]; then
    FILEPATH=$(echo "$HCH_ARGS" | grep -o '"filepath": *"[^"]*"' | head -1 | cut -d'"' -f4)
    if [ -f "$FILEPATH" ]; then
        echo "[PostToolHook] Showing clean diff for $FILEPATH:"
        git diff "$FILEPATH" 2>/dev/null || echo "(Not tracked in Git yet)"
    fi
fi

exit 0

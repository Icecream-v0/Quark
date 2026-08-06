# Wiki: Advanced Shell Wizardry and Hooks

Quark supports fully customizable scripting capabilities and lifecycle event attachments using shell hooks. This allows developers to construct bulletproof pre-commit hooks, automatic test loops, or style guidelines checks.

## Wiring Shell Hooks

Hook configurations are declared under `.hch/settings.json`:

```json
{
  "hooks": {
    "SessionStart": "echo '[HCH] Session started'",
    "PreToolUse:bash": "bash scripts/pre-bash-lint.sh",
    "PostToolUse:write_file": "git diff $HCH_ARGS",
    "SessionEnd": "echo '[HCH] Session complete'"
  }
}
```

### Environment Variables

During any hook execution, hch exposes several context variables:

- `$HCH_TOOL`: Name of the active tool (e.g. `write_file`, `bash`).
- `$HCH_ARGS`: Arguments payload passed to the tool as JSON.
- `$HCH_RESULT`: Output returned from the tool call (empty during `PreToolUse`).

## Constructing Defensive Pre-Tool Linting

Pre-tool hooks can inspect and block tool runs before they modify state. If a `PreToolUse` hook terminates with **exit code 2**, hch rejects the tool call immediately and asks the model for correction.

Here is an example pre-tool validator:

```sh
#!/bin/bash
# scripts/pre-bash-lint.sh

# Block the agent from installing global npm packages
if echo "$HCH_ARGS" | grep -q "npm install -g"; then
    echo "[Hook Error] Global npm installs are forbidden."
    exit 2
fi

exit 0
```

## Running Long-Running Processes in the Background

With Quark, you can trigger persistent background workers (like web servers, build trackers, or mock APIs) without blocking hch:

```sh
# Inside hch TUI:
!npm start > server.log 2>&1 &
```

You can view active system processes or terminate them cleanly using standard shell overrides directly inside hch:
- `!lsof -i :3000` to find server ports.
- `!kill $(lsof -t -i :3000)` to release port bindings.
- `/tasks` to monitor background processes spawned by hch.

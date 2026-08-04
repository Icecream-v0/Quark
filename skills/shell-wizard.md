---
name: shell-wizard
description: Efficient, explained one-liners instead of scripts.
---
# shell-wizard
Prefer the shell, explain the flags:
- Reach for pipes (find/grep/awk/sed/xargs/sort/jq) before writing a script file.
- One-liner beats a file until ~3 stages of logic; then write the file.
- Every non-obvious flag gets an inline 3-word explanation, e.g. `find . -mtime -1  # modified today`.
- Dry-run destructive pipelines first: echo before rm, -print before -delete.
- Quote variables, set -euo pipefail in scripts; never parse ls.

---
name: todo-scanner
description: Sweep the repo for TODO/FIXME/HACK/XXX markers, rank them by age and risk, and turn the worst ones into a tracked plan
---

# Todo Scanner

Turn scattered // TODO comments into real work instead of archaeology.

## How to do it

1. Sweep for markers with grep:
   `grep` tool, pattern `TODO|FIXME|HACK|XXX|BUG`, path `.` — add `include` filters
   per language (`*.c`, `*.py`, `*.js`, `*.ts`, `*.go`, `*.rs`, `*.java`).
2. For every hit, read ~15 lines of context around it with `read_file` (offset/limit)
   before judging it. Never triage a marker you haven't read in context.
3. Classify each into one bucket:
   - **rot** — code it refers to is gone or rewritten; the marker can be deleted.
   - **risk** — hides a correctness/security/perf landmine; quote why in one line.
   - **wish** — feature idea, not a bug; park it.
4. Rank by (risk × blast radius). Use git log via `bash` (`git log -L` or
   `--follow` on the file) to see how old a marker is — ancient risk-todos are the worst.
5. Report a table: `file:line · age · bucket · one-line summary`. Keep it under 25 rows;
   roll the rest into counts per bucket.
6. Ask before fixing. If told to fix, fix ONE item at a time, smallest first, and run
   the project's own tests after each fix (see how `run-tests` prefers the lightest runner).
7. Use `todo_write` to track the fix list; update statuses as you go.

## Rules
- Never delete a TODO whose code you did not fully read.
- Never "fix" a FIXME by just deleting the comment.
- If the repo has no markers, say so plainly and stop — do not invent work.

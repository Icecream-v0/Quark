---
name: refactor-planner
description: Design a safe, step-by-step refactor plan before touching code — smallest reversible steps, tests green at every step
---

# Refactor Planner

A refactor that needs a heroic final merge is a rewrite wearing a trench coat. Plan in
small, reversible steps instead.

## How to do it

1. **Map before you move.** Use `glob` + `grep` to find every caller/definition related
   to the thing being refactored. Count call sites — the count decides the strategy.
2. **Pick the seam.** Choose the narrowest interface you can change behind:
   a function, a module, a file boundary. If there is no seam, step one is *creating one*
   (usually: extract a small function), not editing the world.
3. **Order the steps so every step is:**
   - small enough to review in one screen,
   - behaviour-preserving on its own,
   - verifiable with the project's own tests (identify the fastest test command first
     with `bash` — e.g. `make test`, `pytest -x`, `npm test` — and reuse it).
4. **Write the plan with `todo_write`:** one item per step, phrased as
   "verb + target + why", e.g. `extract parse_args() from main — decouples CLI from logic`.
5. Flag **risk steps** explicitly: anything touching auth, money, migrations, or
   public APIs. Risk steps get smaller and get their own verification note.
6. When told to execute: one todo at a time, `in_progress` → edit → run tests →
   `completed`. If a step breaks tests and can't be fixed in a couple of minutes,
   revert that step and report — never pile a second change on top of a red tree.

## Rules
- No renames + behaviour change in the same step. Rename first, change later.
- Keep diffs boring: same indentation style, same naming style as the code around you.
- If the total plan is over ~10 steps, split it into milestone batches and say so.

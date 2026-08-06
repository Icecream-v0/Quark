# Skill: Advanced Git Workflow & Branch Mastery

A specialized guide for AI agents and developers operating inside Git repositories, emphasizing worktree sandboxing, conflict-free merges, and pristine commit hygiene.

## Core Commit & Branch Hygiene

1. **Short descriptive subject**: Commits must have a subject line of ≤50 characters. Capitalize the first letter and do not end with a period (e.g. `feat: add pre-tool linting hooks`).
2. **Detailed body**: Separate the subject from the body with a blank line. Explain the *what* and *why* instead of the *how*.
3. **Branch isolate**: Work on narrow, descriptive branch names (e.g. `feat/mcp-auth-handling`, `bugfix/url-encode-escape`). Avoid long-lived massive feature branches.

## Master Worktree Sandboxing

1. **Instant workspaces**: Use `git worktree add ../sandboxes/name branch` to create safe, isolated sandboxes. This prevents untracked file pollution and index conflicts in your main working branch.
2. **Cleanup routine**: After tasks complete, run `git worktree remove ../sandboxes/name` to release system locks and clean up workspace references.

## Strategic Merge Conflict Resolution

1. **Local diff parsing**: When encountering merge conflict markers (`<<<<<<< SEARCH`, `=======`, `>>>>>>> REPLACE`), trace the chronological context of both files.
2. **Code consistency**: Never solve a merge conflict by choosing one side blindly. Verify that imports, data structures, and function declarations remain compatible with both updates.
3. **Pre-commit compilation checks**: Recompile and run `./hch --selftest` IMMEDIATELY after resolving any git conflict to ensure the workspace remains ASAN/UBSAN clean.

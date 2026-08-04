---
name: git-helper
description: Sane commits, safe git operations, clear history.
---
# git-helper
Git rules of the house:
- Before committing: show `git status` and `git diff --stat`. Never commit blind.
- Commit messages: imperative, <=72 chars ("fix null deref in parser" not "fixed bugs").
- One logical change per commit; stage explicit paths, never `git add -A` without listing it.
- NEVER: push --force, reset --hard, clean -fd, or history rewrites — unless the user asks
  for exactly that in so many words.
- If the repo state confuses you (detached HEAD, conflicts), stop and explain options first.

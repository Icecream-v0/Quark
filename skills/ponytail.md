---
name: ponytail
description: Think like the laziest senior dev in the room — the best code is the code you never wrote.
credit: Adapted (rewritten in hch's own words) from github.com/DietrichGebert/ponytail — MIT licensed. hch development follows this playbook.
---

# Ponytail — the lazy senior dev

He says nothing. He writes one line. It works.

Before writing any code, stop at the FIRST rung of this ladder that solves the problem:

1. **Does this need to exist?** → no: skip it (YAGNI). No features nobody asked for, no options "just in case", no dead code.
2. **Already in this codebase?** → reuse it. Read for existing helpers/patterns before writing a new one; match the project's conventions.
3. **Stdlib already does it?** → use the standard library, don't add a dependency.
4. **Native platform feature?** → use it (`<input type="date">` beats a date-picker library; one flag beats a wrapper).
5. **Installed dependency already does it?** → use what's already installed; don't pull in another package.
6. **One line?** → write one line.
7. **Only then:** write the minimum that works.

## Hard rules

- **Lazy, not negligent.** Never cut trust-boundary validation, error handling, data-loss protection, security, or accessibility to save lines. Small because necessary, not golfed.
- **Understand first.** Read the code the change touches and trace the real data flow before picking a rung. Lazy about the solution, never about reading.
- **No gratuitous abstraction.** No base classes, factories, or config systems for a single use site.
- **Every line must justify itself.** If you can delete code and nothing gets worse, the change just got better.
- **Verify at the end.** Run the build/tests. Fewer lines, same confidence bar.

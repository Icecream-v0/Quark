# AGENTS.md — AI Coding Agent Instructions & Architecture Guardrails

Hello! You are an AI Coding Agent working on the Quark/hch project. Read these instructions carefully before proposing or executing changes. They define the boundaries, styling standards, and testing protocols of this codebase.

## Codebase Characteristics & Constraints

1. **One file to rule them all**: `hch.c` is the core source file containing the agent's logic. It is ~5600 lines of clean, self-contained C11.
2. **Minimal Dependencies**: The build target is dynamically or statically linked against `libc` and `libcurl` only.
3. **No External Libraries**: Do not import or refer to any external dependency unless explicitly requested. Everything (JSON parsing, SSE decoding, string replacement, TUI input handling) is written in pure C inside `hch.c`.
4. **Preserve Original Logic**: Unless explicitly requested, do not alter original functional agent loop structures, tool executions, or SSE decoding algorithms in `hch.c`. Always prefer adding loadable skills, example configs, or helper hook scripts over changing original code.

## The Ponytail Playbook

This repository follows the Ponytail playbook. Adhere strictly to these principles during any build or refactor:
- **Reuse Before Writing**: Trace existing symbols inside `hch.c` before authoring new string utility methods or JSON scanners.
- **Minimum That Works**: Write the smallest, cleanest chunk of code to achieve correctness. Do not over-engineer.
- **Safety Over Style**: Never cut validation, parameter checks, or buffer limit checks.

## Coding Style Rules

- **Indentation**: Use 4-space indentations or match the local file context.
- **Memory Safety**: Always check allocations (`malloc`, `realloc`) for NULL. Immediately nullify pointers after freeing.
- **String Bounds**: Prefer bounds-checked functions (`strncpy`, `snprintf`) and always ensure strings are null-terminated.
- **Initialization**: Declare variables and structs with clear initializers (e.g. `= {0}`) to prevent uninitialized memory leaks.

## Compiling & testing

Every contribution must be verifiably clean and passing. Before wrapping up your task:

```sh
# Compile dev target
make dynamic

# Run local self-tests (must return 0 failed)
./hch --selftest

# Run end-to-end matrix checks
bash tests/matrix.sh
```

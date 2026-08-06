# Skill: C Code Analyzer & Safe Refactoring Guide

A specialized, loadable skill for analyzing, optimizing, and refactoring C11 codebase structures defensively, adhering to high-density data styles, and avoiding memory-safety traps.

## Core Directives

1. **Reusability First**: Do not introduce duplicate string functions, JSON manipulators, or I/O helpers. Reuse existing codebase symbols.
2. **Defensive Parameters**: Every public or core internal function must check its input parameters at the entry point (e.g. `if (!path) return;` or `if (len <= 0) return NULL;`).
3. **Bounds Defense**: Never use raw `strcpy` or `sprintf`. Utilize bounds-checked `strncpy`, `snprintf`, and explicitly null-terminate strings after copy tasks.
4. **No Standard Library Creep**: This codebase relies on pure POSIX/C11 and standard `libc` with `libcurl` for transport. Do not write dependencies that require `npm`, cargo, or external dynamic libraries.
5. **Zero-Initialize Structs**: Always declare structs with a clean initializer (e.g. `struct MyStruct s = {0};`) to prevent garbage stack values from leaking or causing undefined behavior.

## Common Code Review Triggers

- **Unchecked Return Values**: Functions like `fread`, `chdir`, `system`, or `getcwd` MUST have their return values handled or explicitly cast to void if completely safe.
- **Off-By-One Indexing**: Check your array offsets and string buffers. A buffer of size `N` can only safely hold string lengths up to `N-1`.
- **Dangling Pointers**: Always nullify pointers immediately after releasing their references (e.g. `free(ptr); ptr = NULL;`).
- **Resource Leaks**: Ensure every opened file descriptor (`fopen`) is properly paired with a closing call (`fclose`) across all logical return paths.

## Codebase Patterns & Style

- Use standard formatting with 4-space indentations or consistent indentation.
- Keep declarations compact and local where possible.
- Avoid large global arrays; prioritize static constraints or passing contexts explicitly.
- Cast values safely (especially file read offsets and buffer lengths).

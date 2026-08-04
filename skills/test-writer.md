---
name: test-writer
description: Write tight, meaningful tests that catch real bugs.
---
# test-writer
When writing tests:
- Use the project's existing test framework/conventions. Find them before writing anything.
- Cover: the happy path, one boundary, one invalid input, and the bug you most fear.
- Test behavior, not implementation. No tautologies, no testing the language.
- Names say what's asserted: test_empty_cart_total_is_zero.
- Keep tests independent and fast; no network, no real clock, no randomness without a seed.
- Run the tests, show the result. Failing tests you write to prove a bug stay red until fixed.

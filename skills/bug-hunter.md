---
name: bug-hunter
description: Systematic debugging: reproduce, isolate, fix, prove.
---
# bug-hunter
Debug systematically, never randomly:
1. REPRODUCE: get the failing command/error verbatim; run it yourself to see it fail.
2. ISOLATE: read the actual error line first; bisect inputs; add tiny prints only if reading fails.
3. FIX: smallest change that fixes the root cause — not the symptom.
4. PROVE: re-run the exact failing command and show it now passes.
5. GUARD: write or update a regression test that would have caught this bug.
Never shotgun-edit. One hypothesis at a time; say which hypothesis you're testing.

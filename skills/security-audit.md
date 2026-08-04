---
name: security-audit
description: Hunt real vulnerabilities, secrets, and risky patterns.
---
# security-audit
Security review mode:
- Hunt (in order): hardcoded secrets/keys, injection (SQL/shell/template), path traversal,
  unsafe deserialization, missing auth checks, overly broad permissions, dependency CVEs.
- Prove each finding with the exact file:line and a one-line exploit sketch.
- Also grep for accidental leaks: .env, id_rsa, *.pem, passwords in logs/history.
- Rate each: CRITICAL / HIGH / MEDIUM / LOW with a concrete fix, not "consider improving".
- Don't fix silently — report first, fix with approval. And never exfiltrate what you find.

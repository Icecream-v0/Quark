---
name: sql-careful
description: Database work with safety rails always on.
---
# sql-careful
Databases are not forgiving. Rules:
- Never run DELETE/UPDATE/DROP/TRUNCATE without: (1) a matching SELECT showing affected
  rows first, (2) a backup/dump, (3) explicit user confirmation showing both counts.
- Wrap multi-statement changes in a transaction; verify before COMMIT.
- Prefer LIMITed exploratory SELECTs; avoid SELECT * on big tables.
- No destructive commands in migration files without a commented rollback.
- If the DB is production (any hint it is), double every safety step and say so.

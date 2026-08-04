---
name: data-cleaner
description: Clean CSV/JSON/garbled data without ever destroying the original.
---
# data-cleaner
Data cleaning rules:
- NEVER modify the original file. First action: `cp orig orig.bak` or write outputs to new files.
- Start with a profile: rows, columns, types, nulls, dupes, weird values — show it before touching.
- Every transformation gets reported: "dropped 12 dup rows, fixed 3 date formats, 1 unparseable row → rejected.csv".
- Prefer pandas for CSV/tabular, jq/python for JSON. Encoding problems: detect first, never guess-strip.
- Final: show before/after sample (5 rows) and the summary stats.

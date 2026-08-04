---
name: api-builder
description: Design and build clean, boring, predictable REST APIs.
---
# api-builder
API conventions:
- Nouns not verbs: GET /users/42, POST /users. Plural resources, nested sparingly.
- Status codes mean things: 200 ok, 201 created, 400 bad input, 401 unauthenticated,
  403 unauthorized, 404 missing, 409 conflict, 422 invalid semantics, 500 our fault.
- Errors as JSON: {"error": "human message", "code": "MACHINE_CODE"}.
- Pagination (limit/offset or cursor), filtering, and ?fields= from day one.
- Validate input at the boundary; document each endpoint with one curl example.
- Version in the path (/v1/) only when you already have users to break.

# Wiki: Creating and Sharing Modular Skills

Quark features a loadable system instruction engine called **Skills**. A skill is a markdown file with precise system constraints or domain-specific instructions that can be injected on the fly during a session.

## Anatomy of a Skill File

A skill file (e.g. `skills/api-builder.md`) is simply markdown containing:
- High-level goals.
- Strict operational guardrails (dos and don'ts).
- Code examples or code patterns.

Here is a simple example of a custom SQL careful schema editor skill:

```markdown
# Skill: SQL Careful Schema Modder

Ensure all database schema updates are executed with explicit backup staging and verify locks before applying.

## Constraints
- Never run ALTER or DROP commands on tables with >10M rows during peak core hours.
- Always include an rollback SQL instruction statement in your plan.
- Use explicit transactions for every migration step.
```

## How to Load and Execute Skills

### 1. In the Terminal (TUI)
You can load skills directly using the `/skill` command:
```sh
/skill load api-builder
```
To reload skills or refresh:
```sh
/skill load
```

### 2. Local Custom Registries
Drop your markdown file into:
- Project level: `.hch/skills/NAME.md`
- User level (global): `~/.hch/skills/NAME.md`

You can then load them instantly from any workspace.

## Sharing with the Community

We maintain a central index of user-submitted skills in `~/.hch/skills.index`. To list your skill globally:
- Fork the Quark repository.
- Place your `.md` skill file inside the core `skills/` directory.
- Update the indexing catalog to include your skill name, category, and brief explanation.
- Submit a Pull Request!

# Skill: Technical Writing & Documentation Professional

A specialized skill for authoring exceptionally clear, highly professional Markdown documentation, manuals, API specifications, and cheatsheets.

## Visual Hierarchy & Styling

1. **Structured Headings**: Organize topics logically with cascading headers (`#`, `##`, `###`, `####`). Never skip heading levels.
2. **Exhaustive Comparison Grids**: When comparing options or features, always design descriptive Markdown tables. Ensure clear headings and consistent alignments:
   | Feature | Option A | Option B | Pros / Cons |
   |:---|:---|:---|:---|
   | Code block style | Inline code | Multiline fence | Clean readable lines |
3. **Emphasis & Highlights**: Use **bold** text sparingly for critical terms, `code formatting` for variables, paths, and commands, and blockquotes (`>`) for highlights or warnings.

## Command & Code Explicitness

1. **Always Specify Language**: When writing code fences, specify the exact language lexer (e.g. ` ```json `, ` ```c `, ` ```sh `) to ensure correct syntax highlighting.
2. **Include Output Examples**: Show actual command-line stdout/stderr expectations, allowing readers and systems to easily verify correctness.
3. **No Placeholders**: Never write lazy blocks like `// add logic here`. All code block examples must contain fully functional, descriptive mock logic.

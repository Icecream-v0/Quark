# hch TUI Cheat Sheet & Operations Guide

An exhaustive command reference and operations manual for utilizing the `hch` Terminal User Interface (TUI) effectively.

## Command Line Launch Flags

| Flag | Parameter / Variable | Usage |
|:---|:---|:---|
| `-p` | `anthropic` or `openai` | Selects the LLM provider. |
| `-m` | Model name / ID | Specifies the targeted model (e.g. `claude-3-5-sonnet`). |
| `-k` | API key string | Sets the authorization key. |
| `-a` | None | Enables automatic task loop completion (auto-mode). |
| `-c` | None | Resumes the most recently active session. |

## Interactive Slash Commands

Inside the active TUI terminal, prefix commands with a forward slash (`/`):

- **/mode [ask | plan | build]**: Switch active agent reasoning modes.
  - `ask`: No tools. pure strategy and reasoning (zero side effects).
  - `plan`: Read-only tools. Deep research and structured list of requirements.
  - `build`: Full writes and execute enabled. Modify codebase dynamically.
- **/compact**: Instantly summarize the historical message tree to reclaim context tokens.
- **/tokens**: Display context token allocations and remaining session budget.
- **/skill load <name>**: Load and compile local modular instruction markdown files from `.hch/skills/`.
- **/todos**: Inspect current active tasks and code implementation status checkboxes.
- **/undo [N]**: Roll back up to N file write/edit tool executions. All changes are backed up under `.hch/backups/`.
- **/clear**: Wipe active screen buffer stream.
- **/quit**: Cleanly terminate and save the active session.

## Custom Shortcuts & Keybindings

Line-editing capabilities are fully custom and built-in, removing dependencies on raw `readline`:

- **Ctrl + A** / **Home**: Move cursor to start of line.
- **Ctrl + E** / **End**: Move cursor to end of line.
- **Ctrl + K**: Delete from current cursor position to end of line.
- **Ctrl + U**: Wipe current line buffer completely.
- **Ctrl + R**: Search interactive slash command and prompt history recursively.
- **Arrow Up / Down**: Traverse prompt history.
- **Backslash (`\`) at end of line**: Trigger multiline input mode.
- **Prefix `!`**: Run any trailing text directly inside the local shell (e.g. `!ls -l` runs standard shell list).

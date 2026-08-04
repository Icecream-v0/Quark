# Beginner's path: from zero to a PowerPoint deck with hch

Goal: **you know nothing about git, APIs, or Python** — but you want
"a python script that builds a good-looking .pptx from content I list".
Here is every step a beginner takes, and what hch does behind the curtain.

> Example artifact included: `examples/ppt/make_ppt.py` → `deck.pptx` (6 slides).
> This doc tells you the 6 sentences you type to get there.

---

## Step 0 — install (once, 1 minute)

```sh
cd hch
sh install.sh     # builds the binary, puts it in ~/.local/bin
```

## Step 1 — start it (one word)

```sh
hch
```

First time ever, it asks **two questions** (asks once, never again):

```
hch — first-run setup (once only)
  [1] Anthropic (Claude) — api key from console.anthropic.com
  [2] OpenAI-compatible (OpenRouter/Groq/Ollama/LM Studio/…)
  choose [1/2]: 1
  paste ANTHROPIC_API_KEY (sk-ant-…): sk-ant-xxxxx
  saved to ~/.hch/config (chmod 600) — you won't be asked again
```

Then you see the TUI:

```
hch 0.5.0 · build mode · model claude-sonnet-5 · session 7f21ab · /help for commands
hch:build>
```

## Step 2 — type ONE plain-English sentence

```
hch:build> write me a python script that makes a powerpoint presentation from a
content list at the top — title slide, bullet slides, one table slide, closing,
dark modern theme. make it run and show me the result
```

Now hch works alone. On screen you watch this happen (this is a real, annotated session):

```
▸ It plans the job itself (todo_write):
╭ todo_write {…}
╶ todo_write
[>] research: how to build pptx in python
[ ] write make_ppt.py (theme slides + bullets + table)
[ ] install python-pptx, run script, verify deck opens
[ ] fix any errors, show result
(0/4 done)

● bash pip install python-pptx [y]es/[n]o/[a]lways? a     ← you answer 'a' ONCE
  (a = always. hch stores it, never asks again for that tool)

╭ write_file {"path":"make_ppt.py", "content":"…"}        ← writes the script
╶ write_file  wrote 4210 bytes to make_ppt.py

╭ bash {"command":"python3 make_ppt.py"}                   ← runs it
╶ bash
Traceback … IndexError: cell …
[x] research …
[>] write make_ppt.py …                                    ← list updates live

╭ edit_file {"path":"make_ppt.py", "old_string":"…", "new_string":"…"}
╶ edit_file  replaced 1 occurrence in make_ppt.py          ← fixes its own bug

╭ bash {"command":"python3 make_ppt.py"}
╶ bash
wrote deck.pptx (6 slides)

╭ bash {"command":"python3 - <<'EOF' … verify open EOF"}   ← verifies it opens
╴

Done — make_ppt.py creates deck.pptx (6 slides, 16:9 dark theme).
Edit the CONTENT list at the top and re-run to change it.
[tokens ↑8210 ↓2130 +cache r5400 w1240 · build mode]
```

Notice what you did **not** do: no slash commands, no flags, no modes, no file
operations. Those are all optional power features; the beginner path is *type → a*.

## Step 3 — walk away (optional power move #1)

Went to lunch? Laptop closed? Next day in the same project folder:

```sh
hch
hch:build> /resume            # shows your saved sessions; or: hch -c
resumed session 7f21ab (23 msgs)
hch:build> also add a pie-chart slide using my numbers
```

Everything auto-saves after every turn (`.hch/sessions/`). Beginners don't need
to know this — it just works.

## Step 4 — "make 3 different styles at once" (optional power move #2)

In the TUI:

```
hch:build> /swarm 3 make an alternative make_ppt.py style — light theme, serif, minimal
```

Three fully independent agents run in parallel sandbox copies, each writes its
own variant, hch scores them (clean run? script actually produces a deck? made
changes?) and applies the best one. You typed 12 words.

Headless one-liner variant: `hch -a "restyle make_ppt.py to a light theme"` —
`-a` = full autopilot, approved tools + runs until verifiably done.

## Step 5 — prefer clicking over typing? (GUI)

```sh
hch gui
```

Browser opens. Same agent: type the same sentences, watch it work. Mode buttons
(ask/plan/build) are clickable; 🗜 compacts long sessions; the session dropdown
resumes old sessions; swarm has a button. No commands at all.

## The file map of what the beginner ended with

```
my-project/
  make_ppt.py      ← the complex code (theme engine + 4 slide types)
  deck.pptx        ← the result, verified by hch
  .hch/
    sessions/      ← auto-saves (resume any time)
    permissions    ← what you answered 'a' to
    config→~/.hch/config  ← your API key (first-run wizard)
```

## Feature cheat sheet for curious beginners

| You… | behind the scenes |
|---|---|
| see a task list update | `todo_write` tool |
| answer `a` once | persisted `.hch/permissions` allow-rule |
| long session stays fast | prompt caching + auto-compact at 80% + microcompact of old tool outputs |
| Say "continue" forever yourself | `-a` / `/auto` works until `[TASK_COMPLETE]` |
| close the laptop | sessions auto-save, `hch -c` resumes |
| want 3 variants | `/swarm` (git worktrees if you're inside a repo) |
| just want to read/ask | `/mode ask` (or click plan/ask in the GUI) |

No command above is required to get the deck. The required list is: `hch`, then English.

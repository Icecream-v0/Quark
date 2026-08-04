# Run hch online — no laptop babysitting 🌐

hch is a single static binary with a browser GUI, so "running it online" is
literally: **put the binary on any always-on Linux box, open the GUI port to
your browser.** These are the five ways, laziest first.

---

## 1️⃣ GitHub Codespaces — recommended, free tier, 100% in your browser

No laptop tools at all — everything happens in browser tabs.

1. Put this repo in a GitHub repository (it's ready: there's a
   `.devcontainer/devcontainer.json`).
2. Repo page → **Code → Codespaces → Create codespace**. A full Linux box +
   editor opens *in your browser*.
3. In its terminal:
   ```sh
   sh install.sh          # ~1 min first time (vendors curl), instant after cache
   hch gui                # API key: paste once when asked
   ```
4. Codespaces auto-forwards port **8462** — click the 🌐 **"Open in Browser"**
   toast (or the Ports tab). The hch GUI just works: hch binds 127.0.0.1 and
   Codespaces' proxy carries it to you.

Free quota: 120 core-hours/month (≈60 h on the default 2-core machine).
Stop the codespace when done (it auto-stops after idle).

## 2️⃣ Gitpod — same idea, rival brand

Prefix any GitHub repo URL with `https://gitpod.io/#` → workspace starts → same
three commands (`sh install.sh; hch gui`) → port 8462 is offered as a preview
automatically.

## 3️⃣ Google Cloud Shell — free, no repo needed

1. <https://shell.cloud.google.com> → terminal in your browser (5 GB persistent home).
2. ```sh
   curl -L <your-zip-or-repo-url> -o hch.zip && unzip hch.zip && cd hch
   sh install.sh && hch gui -P 8080
   ```
3. Click **Web preview (👁) → Preview on port 8080**.

## 4️⃣ Any $5 VPS — the classic (Hetzner / DigitalOcean / OVH / Oracle free tier)

```sh
# on the server once
curl -LO <zip> && unzip hch*.zip && cd hch && sh install.sh
hch                                      # paste API key once
```

Then expose the GUI one of two ways:

**Easy + encrypted (SSH tunnel — best default):**
```powershell
# from your laptop/browser machine (Windows PowerShell works too)
ssh -N -L 8462:127.0.0.1:8462 user@your-vps
# then open http://127.0.0.1:8462/?t=<token hch prints>
```

**Public URL (for phones/tablets, no SSH):** run behind Caddy which does TLS +
keeps the token requirement:
```sh
hch gui --host 0.0.0.0 -P 8462 --no-open     # hch warns loudly — that's the point
```
`Caddyfile`:
```
agent.example.com
reverse_proxy 127.0.0.1:8462
```
The `?t=` random token is still the only auth — don't share the URL.

## 5️⃣ Docker / fly.io / Railway — ship it as an app

```sh
docker build -t hch .
docker run -p 8462:8462 -e ANTHROPIC_API_KEY=sk-… hch gui --host 0.0.0.0 --no-open
```
`fly.toml` one-liner apps work the same (`fly launch` → it detects the
Dockerfile). The image is ~15 MB because hch is static.

---

### Keeping work alive while you're away
- `hch in 30m "run the full test suite and fix what fails"` — detached scheduled
  run on the server; results wait in `.hch/tasks/`.
- Inside a session: **`/auto`** + `-y` for the "type once, come back later" loop.
- Sessions auto-save every turn — reconnect, `hch -c`, pick up where you left.

### Notes
- The GUI purposefully binds **127.0.0.1** by default. Only use `--host 0.0.0.0`
  behind a tunnel or TLS proxy; the token is random per start (32 hex chars).
- No key? Any provider works — Cloud Shell + free OpenRouter credits, or point
  hch at a friend's Ollama (`HCH_PROVIDER=openai OPENAI_BASE_URL=http://…/v1`).

#!/bin/sh
# hch installer — one command, no sudo needed by default.
#   sh install.sh            → builds + installs to ~/.local/bin (adds PATH hint if needed)
#   PREFIX=/usr/local sudo sh install.sh → system-wide
set -e
cd "$(dirname "$0")"
echo "▶ building hch (static binary; first build vendors a tiny libcurl+openssl)…"
make
DEST="${PREFIX:-$HOME/.local/bin}"
mkdir -p "$DEST"
install -m755 hch "$DEST/hch"
echo "✓ installed → $DEST/hch"
# pre-install the bundled skills so `/skill list` is useful on day one
if [ -d skills ]; then
  mkdir -p "$HOME/.hch/skills"
  n=0; for s in skills/*.md; do [ -f "$s" ] && cp "$s" "$HOME/.hch/skills/" && n=$((n+1)); done
  echo "✓ $n skills installed → $HOME/.hch/skills/  (browse: /skill list · load: /skill load NAME)"
  [ -f skills/skills.index ] && [ ! -f "$HOME/.hch/skills.index" ] && cp skills/skills.index "$HOME/.hch/skills.index" \
    && echo "✓ skills index sample → $HOME/.hch/skills.index  (add lines 'NAME  url', then /skill get NAME)"
fi
case ":$PATH:" in
  *":$DEST:"*) ;;
  *) echo "→ add it to your PATH once:"; echo "    echo 'export PATH=\"$DEST:\$PATH\"' >> ~/.bashrc && . ~/.bashrc" ;;
esac
echo ""
echo "done. now just run:  hch"
echo "(first run asks for your API key once; after that you only ever type plain English.)"

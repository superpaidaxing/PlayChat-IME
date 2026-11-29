#!/bin/bash
# Idempotent installer for a self-hosted PlayChat relay on a Linux server with systemd and Node 16+.
# Usage (as root):  MINIMAX_API_KEY=... PLAYCHAT_TOKENS=<token1,token2> bash install.sh
# Tokens are client bearer tokens you generate yourself (>= 24 chars, e.g. `openssl rand -hex 24`).
# Nginx/TLS is left to you: see nginx-playchat.snippet for a location block that proxies /playchat/.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
: "${MINIMAX_API_KEY:?set MINIMAX_API_KEY}"
: "${PLAYCHAT_TOKENS:?set PLAYCHAT_TOKENS}"
id playchat >/dev/null 2>&1 || useradd --system --no-create-home --shell /sbin/nologin playchat
install -d -m 755 /srv/playchat-relay/current
install -m 644 "$HERE/relay.mjs" "$HERE/minimax.mjs" /srv/playchat-relay/current/
# Optional fallback glossary for clients that send no hints.
for f in dota_terms.json dota_slang.tsv; do
  [ -f "$HERE/../translator/$f" ] && install -m 644 "$HERE/../translator/$f" /srv/playchat-relay/current/
done
install -d -m 700 /etc/playchat-relay
umask 077
printf 'MINIMAX_API_KEY=%s\nPLAYCHAT_TOKENS=%s\n' "$MINIMAX_API_KEY" "$PLAYCHAT_TOKENS" > /etc/playchat-relay/env
install -m 644 "$HERE/deploy/playchat-relay.service" /etc/systemd/system/playchat-relay.service
systemctl daemon-reload
systemctl enable --now playchat-relay.service >/dev/null
systemctl restart playchat-relay.service
sleep 1
systemctl is-active playchat-relay.service
curl -fsS http://127.0.0.1:8795/playchat/healthz; echo
echo "Relay running on 127.0.0.1:8795. Add nginx-playchat.snippet to your HTTPS server block."

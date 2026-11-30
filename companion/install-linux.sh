#!/bin/bash
# Installs QuotaTV as a systemd user service (runs quotatv_push.py --loop, restarts on failure).
# Usage: ./install-linux.sh [display-ip]   (without an argument the host from config.json is used)
# Logs: journalctl --user -u quotatv -f
set -euo pipefail
SCRIPT="$(cd "$(dirname "$0")" && pwd)/quotatv_push.py"
PY="$(command -v python3 || true)"
[ -z "$PY" ] && { echo "python3 not found – please install Python 3"; exit 1; }
HOST_ARGS=""
[ -n "${1:-}" ] && HOST_ARGS=" --host $1"
UNIT_DIR="$HOME/.config/systemd/user"
mkdir -p "$UNIT_DIR"
cat > "$UNIT_DIR/quotatv.service" <<UNIT
[Unit]
Description=QuotaTV companion – pushes Claude usage to the display
After=network-online.target

[Service]
ExecStart=$PY "$SCRIPT" --loop$HOST_ARGS
Restart=always
RestartSec=10

[Install]
WantedBy=default.target
UNIT
systemctl --user daemon-reload
systemctl --user enable --now quotatv.service
echo "Running. Logs: journalctl --user -u quotatv -f"
echo "Tip: to keep it running while you are logged out: loginctl enable-linger $USER"

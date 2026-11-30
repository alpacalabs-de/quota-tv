#!/bin/bash
# Installs a launchd agent that runs quotatv_push.py every 20 s (sessions; usage API about every 2 min).
# Usage: ./install-launchd.sh [display-ip]   (without an argument the host from config.json is used)
set -euo pipefail
LABEL="de.alpacalabs.quotatv"  # macOS: launchd agent, runs every 20 s
SCRIPT="$(cd "$(dirname "$0")" && pwd)/quotatv_push.py"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
HOST_ARGS=""
[ -n "${1:-}" ] && HOST_ARGS="<string>--host</string><string>$1</string>"
cat > "$PLIST" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key><array>
    <string>/usr/bin/python3</string><string>$SCRIPT</string>$HOST_ARGS
  </array>
  <key>StartInterval</key><integer>20</integer>
  <key>RunAtLoad</key><true/>
  <key>StandardErrorPath</key><string>/tmp/quotatv.log</string>
</dict></plist>
PLIST
launchctl bootout "gui/$(id -u)" "$PLIST" 2>/dev/null || true
launchctl bootstrap "gui/$(id -u)" "$PLIST"
echo "Running. Log: /tmp/quotatv.log"

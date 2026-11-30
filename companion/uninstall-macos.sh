#!/bin/bash
# Removes the QuotaTV launchd agent.
PLIST="$HOME/Library/LaunchAgents/de.alpacalabs.quotatv.plist"
launchctl bootout "gui/$(id -u)" "$PLIST" 2>/dev/null || true
rm -f "$PLIST"
echo "Removed."

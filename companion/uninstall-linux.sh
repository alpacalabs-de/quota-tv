#!/bin/bash
# Removes the QuotaTV systemd user service.
systemctl --user disable --now quotatv.service 2>/dev/null || true
rm -f "$HOME/.config/systemd/user/quotatv.service"
systemctl --user daemon-reload
echo "Removed."

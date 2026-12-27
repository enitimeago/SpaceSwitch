#!/bin/sh
# Removes LHSync from the Steam Frame. The driver stays loaded until SteamVR on the headset restarts.
DEST=$HOME/.local/share/lhsync
# systemctl --user reaches the user's systemd through /run/user/<uid>; Desktop Mode's terminal sets
# XDG_RUNTIME_DIR=/run/user/<uid>/nested_plasma.
export XDG_RUNTIME_DIR=/run/user/$(id -u)
systemctl --user disable --now lhsync.service 2>/dev/null
rm -f "$HOME/.config/systemd/user/lhsync.service"
systemctl --user daemon-reload
/opt/steamvr/bin/linuxarm64/vrpathreg removedriver "$DEST/lhsync_frame" >/dev/null 2>&1
rm -rf "$DEST"
echo "LHSync removed (restart SteamVR on the headset to unload its driver)"

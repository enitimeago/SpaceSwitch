#!/bin/sh
# LHSync for the Steam Frame.
#   --keep-steamvr     SteamVR on the headset is not restarted
#   --relay-key-file <file>  stores the relay key of a PC (a file of 64 hex digits) and deletes the file: the headset
#                            takes that PC's controllers
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
KEEP_STEAMVR=0
RELAY_KEY=
while [ $# -gt 0 ]; do
  case $1 in
    --keep-steamvr) KEEP_STEAMVR=1 ;;
    --relay-key-file)
      [ -f "${2:-}" ] && [ -r "$2" ] || { echo "--relay-key-file takes a readable file" >&2; exit 1; }
      RELAY_KEY=$(tr -d ' \t\r\n' < "$2")
      rm -f "$2"
      shift
      case $RELAY_KEY in
        *[!0-9a-fA-F]*) RELAY_KEY= ;;
      esac
      [ ${#RELAY_KEY} -eq 64 ] || { echo "the relay key file does not hold 64 hex digits" >&2; exit 1; }
      ;;
    *) echo "unknown option $1 (options: --keep-steamvr, --relay-key-file <file>)" >&2; exit 1 ;;
  esac
  shift
done
VERSION=$(cat "$HERE/VERSION")
DEST=$HOME/.local/share/lhsync
UNIT=$HOME/.config/systemd/user/lhsync.service
OLD_DEST=$HOME/.local/share/questlhsync
OLD_UNIT=$HOME/.config/systemd/user/questlhsync.service
VRPATHREG=/opt/steamvr/bin/linuxarm64/vrpathreg
# systemctl --user reaches the user's systemd through /run/user/<uid>; Desktop Mode's terminal sets
# XDG_RUNTIME_DIR=/run/user/<uid>/nested_plasma.
export XDG_RUNTIME_DIR=/run/user/$(id -u)
[ -x "$VRPATHREG" ] || { echo "SteamVR not found in /opt/steamvr: this is not a Steam Frame" >&2; exit 1; }

# QuestLHSync
systemctl --user disable --now questlhsync.service 2>/dev/null || true
if [ -f "$OLD_UNIT" ]; then
  rm -f "$OLD_UNIT"
  echo "QuestLHSync service removed"
fi
"$VRPATHREG" removedriver "$OLD_DEST/questlhsync_frame" >/dev/null 2>&1 || true
if [ -d "$OLD_DEST" ]; then
  rm -rf "$OLD_DEST"
  echo "QuestLHSync files removed from $OLD_DEST"
fi

systemctl --user stop lhsync.service 2>/dev/null || true
# A failure below leaves the part that was installed running.
trap 'systemctl --user start lhsync.service 2>/dev/null || true' EXIT
mkdir -p "$DEST/lhsync_frame/bin/linuxarm64" "$DEST/lhsync_frame/resources/input" "$(dirname "$UNIT")"
# Each file is copied next to the old one, then renamed over it; a loaded old driver keeps its file.
put() { cp "$HERE/$1" "$DEST/$1.new" && chmod "$2" "$DEST/$1.new" && mv -f "$DEST/$1.new" "$DEST/$1"; }
put lhsyncd 755
put lhsync_frame/driver.vrdrivermanifest 644
put lhsync_frame/bin/linuxarm64/driver_lhsync_frame.so 755
put lhsync_frame/resources/input/lhsync_controller_profile.json 644
put lhsync_frame/resources/input/lhsync_controller_bindings.json 644
put update.sh 755
put uninstall.sh 755
put VERSION 644
cp "$HERE/lhsync.service" "$UNIT"
if [ -n "$RELAY_KEY" ]; then
  (umask 077 && echo "$RELAY_KEY" > "$DEST/relay.key.new")
  mv -f "$DEST/relay.key.new" "$DEST/relay.key"
  echo "relay key stored in $DEST/relay.key"
fi

"$VRPATHREG" adddriver "$DEST/lhsync_frame" >/dev/null 2>&1 || { echo "vrpathreg adddriver failed" >&2; exit 1; }
systemctl --user daemon-reload
systemctl --user enable --now lhsync.service
echo "lhsyncd $VERSION installed in $DEST and running"
if systemctl --user is-active --quiet steamvr.service; then
  if [ "$KEEP_STEAMVR" -eq 1 ]; then
    echo "SteamVR on the headset loads the new lhsync_frame driver when it restarts"
  else
    echo "restarting SteamVR on the headset to load the lhsync_frame driver"
    systemctl --user restart steamvr.service
  fi
fi
echo "done: start SteamVR on the PC"

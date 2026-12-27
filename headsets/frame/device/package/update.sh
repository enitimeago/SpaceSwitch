#!/bin/sh
# Installs or updates LHSync on the Steam Frame from the latest GitHub release, checked against its SHA256SUMS.
#   --force   install also when the installed version is the latest release or newer
#   --detach  install in the systemd user unit lhsync-update; SteamVR on the headset is not restarted
# LHSYNC_REPOSITORY=<owner>/<name>: the releases of another repository.
set -eu
REPOSITORY=${LHSYNC_REPOSITORY:-LHSync/LHSync}
PART=LHSync-frame.tar.gz
DEST=$HOME/.local/share/lhsync
VRPATHREG=/opt/steamvr/bin/linuxarm64/vrpathreg
UNIT=lhsync-update
# systemctl --user and systemd-run --user reach the user's systemd through /run/user/<uid>; Desktop Mode's terminal sets
# XDG_RUNTIME_DIR=/run/user/<uid>/nested_plasma.
XDG_RUNTIME_DIR=/run/user/$(id -u)
export XDG_RUNTIME_DIR

fail() {
  echo "$*" >&2
  exit 1
}

force=0
detach=0
for arg; do
  case $arg in
    --force) force=1 ;;
    --detach) detach=1 ;;
    *) fail "unknown option $arg (options: --force, --detach)" ;;
  esac
done

[ "$(id -u)" -ne 0 ] || fail "run this as the headset's user, not as root"
[ -x "$VRPATHREG" ] || fail "SteamVR not found in /opt/steamvr: this is not a Steam Frame"
for tool in curl tar sha256sum; do
  command -v "$tool" >/dev/null 2>&1 || fail "$tool not found"
done

# 0 when the dotted version $1 is $2 or newer.
at_least() {
  a=$1
  b=$2
  while [ -n "$a$b" ]; do
    x=${a%%.*}
    y=${b%%.*}
    [ "${x:-0}" -gt "${y:-0}" ] && return 0
    [ "${x:-0}" -lt "${y:-0}" ] && return 1
    case $a in *.*) a=${a#*.} ;; *) a= ;; esac
    case $b in *.*) b=${b#*.} ;; *) b= ;; esac
  done
  return 0
}

is_version() {
  case $1 in '' | .* | *. | *..* | *[!0-9.]*) return 1 ;; *) return 0 ;; esac
}

# github.com/<repository>/releases/latest redirects to .../releases/tag/<tag>.
echo "looking for the latest release of github.com/$REPOSITORY"
url=$(curl -fsSLI -o /dev/null -w '%{url_effective}' "https://github.com/$REPOSITORY/releases/latest") ||
  fail "github.com/$REPOSITORY has no release, or GitHub is not reachable"
tag=${url##*/}
latest=${tag#v}
[ "$tag" != "$latest" ] && is_version "$latest" || fail "github.com/$REPOSITORY has no release"

installed=$(cat "$DEST/VERSION" 2>/dev/null || true)
if [ "$force" -eq 0 ] && is_version "$installed" && at_least "$installed" "$latest"; then
  hint=
  if [ "$installed" = "$latest" ]; then
    [ "$detach" -eq 1 ] || hint=" (--force installs it again)"
    echo "LHSync $installed is up to date$hint"
  else
    [ "$detach" -eq 1 ] || hint=" (--force installs $latest)"
    echo "LHSync $installed is newer than the latest release $latest$hint"
  fi
  exit 0
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/lhsync-update.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
base=https://github.com/$REPOSITORY/releases/download/$tag
echo "downloading LHSync $latest${installed:+ (installed: $installed)}"
curl -fsSL -o "$tmp/$PART" "$base/$PART" || fail "download of $base/$PART failed"
curl -fsSL -o "$tmp/SHA256SUMS" "$base/SHA256SUMS" || fail "download of $base/SHA256SUMS failed"
want=$(awk -v f="$PART" '$2 == f { print $1 }' "$tmp/SHA256SUMS")
[ -n "$want" ] || fail "SHA256SUMS of $tag lists no $PART"
got=$(sha256sum "$tmp/$PART" | cut -d ' ' -f 1)
[ "$got" = "$want" ] || fail "$PART: SHA-256 $got, SHA256SUMS lists $want"
tar -xzf "$tmp/$PART" -C "$tmp" || fail "$PART does not unpack"
[ -f "$tmp/LHSync-frame/install.sh" ] || fail "$PART holds no LHSync-frame/install.sh"

if [ "$detach" -eq 0 ]; then
  sh "$tmp/LHSync-frame/install.sh"
  exit
fi
# install.sh runs in a unit of its own: it stops lhsync.service, which runs this script.
echo "installing LHSync $latest"
trap - EXIT
if ! systemd-run --user --quiet --collect --unit="$UNIT" --description="LHSync update to $latest" \
  sh -c 'sh "$1/LHSync-frame/install.sh" --keep-steamvr; s=$?; rm -rf "$1"; exit $s' sh "$tmp"; then
  rm -rf "$tmp"
  fail "systemd-run --user --unit=$UNIT failed"
fi

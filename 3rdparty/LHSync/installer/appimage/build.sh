#!/bin/sh
# Builds LHSync-x86_64.AppImage from an AppDir with appimagetool 1.9.1 and the type2 runtime of release 20251108.
set -eu

if [ "$#" -ne 3 ]; then
    echo "usage: build.sh <AppDir> <output file> <tool folder>" >&2
    exit 2
fi
appdir=$1
output=$2
tools=$3

tool_url=https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage
tool_sha=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
runtime_url=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
runtime_sha=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

fetch() {
    # fetch <url> <file> <sha256>
    if [ ! -f "$2" ] || [ "$(sha256sum "$2" | cut -d' ' -f1)" != "$3" ]; then
        curl -fsSL --retry 5 --retry-all-errors --connect-timeout 20 --speed-limit 1024 --speed-time 30 \
            -o "$2.part" "$1"
        mv "$2.part" "$2"
    fi
    got=$(sha256sum "$2" | cut -d' ' -f1)
    if [ "$got" != "$3" ]; then
        echo "$2: SHA-256 $got, pinned $3" >&2
        exit 1
    fi
}

mkdir -p "$tools" "$(dirname "$output")"
fetch "$tool_url" "$tools/appimagetool-x86_64.AppImage" "$tool_sha"
fetch "$runtime_url" "$tools/runtime-x86_64" "$runtime_sha"
chmod 755 "$tools/appimagetool-x86_64.AppImage"

export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1767225600}"
export ARCH=x86_64
export APPIMAGE_EXTRACT_AND_RUN=1
"$tools/appimagetool-x86_64.AppImage" --no-appstream --runtime-file "$tools/runtime-x86_64" "$appdir" "$output"
echo "$(sha256sum "$output" | cut -d' ' -f1)  $output"

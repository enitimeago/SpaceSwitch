#!/usr/bin/env python3
"""Packs the LHSync release files.

Subcommands:
  stage         lays out the Windows install folder from a build directory, a headset-parts folder and an adb folder
  fetch-adb     downloads Google's platform-tools for Windows and extracts adb (pinned in installer/adb.json)
  fetch-fonts   downloads Liberation fonts and extracts the faces of the Linux app (pinned in installer/fonts.json)
  zip           writes LHSync-windows.zip from a stage folder
  sums          writes SHA256SUMS over the release files in a folder
  check         checks that every headset part is in the stage, the installer, the AppImage and SHA256SUMS, that the
                license files are in the first three, and that the AppImage holds the app, SDL2 and the fonts
  appimage-dir  lays out the AppDir of LHSync-x86_64.AppImage from a Linux build directory

Run `python tools/package.py <subcommand> --help` for the options of each.

Install layout (stage folder and LHSync-windows.zip):
  lhsync/                 SteamVR driver folder: driver.vrdrivermanifest, resources/, bin/win64/driver_lhsync.dll,
                          bin/win64/LHSync.exe, bin/win64/openvr_api.dll
  headset-parts/          the build.output file of every headsets/*/headset.json
  adb/                    adb.exe, AdbWinApi.dll, AdbWinUsbApi.dll, NOTICE.txt
  LICENSE, THIRD_PARTY_NOTICES.md, third_party/ (the license files the notices name)

AppDir of LHSync-x86_64.AppImage:
  AppRun, lhsync.desktop, lhsync.svg
  usr/share/lhsync/        payload, which the Modules tab installs: lhsync/ (driver folder, bin/linux64/driver_lhsync.so,
                           bin/linux64/lhsync, bin/lib/ with SDL2, SDL3 when that SDL2 needs it, and their licenses;
                           these libraries need only glibc),
                           lhsync-monado, driver_lighthouse.so, headset-parts/, fonts/ (Liberation Sans Regular and Bold, LICENSE),
                           lhsync.svg, VERSION, LICENSE, THIRD_PARTY_NOTICES.md, third_party/

Timestamps in archives and on laid-out files: the environment variable SOURCE_DATE_EPOCH (seconds since 1970-01-01
UTC), default 1767225600. Python 3 standard library only. Exit code 0 on success, 1 on a failed check or a refused
input, 2 on a usage error.
"""

import argparse
import fnmatch
import glob
import hashlib
import http.client
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INSTALLER_DIR = os.path.join(ROOT, "installer")
DEFAULT_EPOCH = 1767225600

SETUP_NAME = "LHSync-Setup.exe"
WINDOWS_ZIP = "LHSync-windows.zip"
APPIMAGE_NAME = "LHSync-x86_64.AppImage"
SUMS_NAME = "SHA256SUMS"
ZIP_TOP = "LHSync"
ADB_FILES = ("adb.exe", "AdbWinApi.dll", "AdbWinUsbApi.dll", "NOTICE.txt")
ROOT_FILES = ("LICENSE", "THIRD_PARTY_NOTICES.md", "third_party/openvr/LICENSE", "third_party/openhouse/LICENSE",
              "third_party/openxr/LICENSE", "third_party/monado/LICENSE", "third_party/plutovg/LICENSE",
              "third_party/plutovg/source/FTL.TXT")
APP_LIB = "usr/share/lhsync/lhsync/bin/lib/"
SDL2_SONAME = "libSDL2-2.0.so.0"
SDL2_LICENSE = "SDL2-LICENSE.txt"
SDL3_SONAME = "libSDL3.so.0"
SDL3_LICENSE = "SDL3-LICENSE.txt"
# License text of SDL2: the first file of these that exists. {lib} is the folder of the library's real path.
SDL2_LICENSE_CANDIDATES = ("{lib}/../share/licenses/SDL2/LICENSE.txt", "{lib}/../../share/licenses/SDL2/LICENSE.txt",
                           "/usr/share/doc/libsdl2-2.0-0/copyright", "/usr/share/licenses/sdl2/LICENSE.txt",
                           "/usr/share/licenses/SDL2/LICENSE.txt", "/usr/share/licenses/sdl2-compat/LICENSE.txt")
SDL3_LICENSE_CANDIDATES = ("{lib}/../share/licenses/SDL3/LICENSE.txt", "/usr/share/doc/libsdl3-0/copyright",
                           "/usr/share/licenses/sdl3/LICENSE.txt", "/usr/share/licenses/sdl3/LICENSE")
# The libraries a library in bin/lib may need: those of glibc, which every PC has. sdl2-compat aborts the app when its
# SDL3 needs another one that the PC lacks.
GLIBC_LIBRARIES = ("libc.so.6", "libm.so.6", "libdl.so.2", "libpthread.so.0", "librt.so.1", "ld-linux-x86-64.so.2")
FONT_NAMES = ("LiberationSans-Regular.ttf", "LiberationSans-Bold.ttf", "LICENSE")

# Path prefixes (relative to the repository root, "/" separated) of the tracked files each binary is built from.
BUILD_SOURCES = ("VERSION", "CMakeLists.txt", "cmake/")
APP_SOURCES = BUILD_SOURCES + ("core/util/", "core/rig/registry.h", "platform/", "app/", "ui/")
HOST_SOURCES = BUILD_SOURCES + ("core/", "platform/", "service/", "headsets/")
BINARY_SOURCES = {
    "LHSync.exe": APP_SOURCES,
    "driver_lhsync.dll": HOST_SOURCES + ("hosts/steamvr/",),
    "lhsync": APP_SOURCES,
    "driver_lhsync.so": HOST_SOURCES + ("hosts/steamvr/",),
    "lhsync-monado": HOST_SOURCES + ("hosts/monado/",),
    "driver_lighthouse.so": BUILD_SOURCES + ("hosts/lighthouse_shim/",),
}
MANIFEST_RE = re.compile(r"^headsets/[^/]+/headset\.json$")  # a source of every binary
NOT_SOURCE_RE = re.compile(r"^headsets/[^/]+/device/|(^|/)tests/|\.md$")


class Refused(Exception):
    """An input the packaging does not accept. The message is printed as is."""


# ---------------------------------------------------------------------------------------------------------------------
# Common

def source_date_epoch():
    value = os.environ.get("SOURCE_DATE_EPOCH", "")
    if value.strip():
        try:
            return int(value.strip())
        except ValueError:
            raise Refused("SOURCE_DATE_EPOCH is not an integer: %r" % value)
    return DEFAULT_EPOCH


def read_version():
    with open(os.path.join(ROOT, "VERSION"), "r", encoding="utf-8") as f:
        return f.readline().strip()


def manifests():
    """(id, manifest) of every headsets/<id>/headset.json, sorted by id."""
    out = []
    for path in sorted(glob.glob(os.path.join(ROOT, "headsets", "*", "headset.json"))):
        with open(path, "r", encoding="utf-8") as f:
            out.append((os.path.basename(os.path.dirname(path)), json.load(f)))
    return out


def headset_outputs():
    """build.output of every manifest that has a build key, sorted."""
    return sorted({m["build"]["output"] for _, m in manifests() if "build" in m and m["build"].get("output")})


def release_files():
    """Names of the release files: the installer, the zip, the AppImage, every headset part and every on-headset
    installer (install.on_headset: a name or a list of names), sorted."""
    names = {SETUP_NAME, WINDOWS_ZIP, APPIMAGE_NAME}
    for _, m in manifests():
        if "build" in m and m["build"].get("output"):
            names.add(m["build"]["output"])
        on_headset = m.get("install", {}).get("on_headset")
        if isinstance(on_headset, str):
            on_headset = [on_headset]
        names.update(n for n in on_headset or [] if n)
    return sorted(names)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def find_binary(build_dir, name):
    """Path of `name` in a build directory: bin/Release/<name>, bin/<name>, else the one file of that name under the
    directory. None when absent; Refused when several files match."""
    for rel in (("bin", "Release", name), ("bin", name)):
        path = os.path.join(build_dir, *rel)
        if os.path.isfile(path):
            return path
    found = []
    for dirpath, dirnames, filenames in os.walk(build_dir):
        dirnames[:] = sorted(d for d in dirnames if d not in ("CMakeFiles", ".git"))
        if name in filenames:
            found.append(os.path.join(dirpath, name))
    if len(found) > 1:
        raise Refused("%s: %d files named %s under %s: %s" % (name, len(found), name, build_dir, ", ".join(found)))
    return found[0] if found else None


def set_times(path, epoch):
    os.utime(path, (epoch, epoch))


def copy_file(src, dst, epoch, mode=0o644):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
    os.chmod(dst, mode)
    set_times(dst, epoch)


def files_under(folder):
    """Relative paths ("/" separated) of every file under folder, sorted."""
    out = []
    for dirpath, dirnames, filenames in os.walk(folder):
        dirnames.sort()
        for name in filenames:
            out.append(os.path.relpath(os.path.join(dirpath, name), folder).replace(os.sep, "/"))
    return sorted(out)


# ---------------------------------------------------------------------------------------------------------------------
# Stale binaries

def pe_file_version(data):
    """(a, b, c, d) of the VS_FIXEDFILEINFO file version of a PE image, None when the image has no RT_VERSION
    resource. Refused when data is no PE image."""
    if len(data) < 0x40 or data[:2] != b"MZ":
        raise Refused("not a PE file (no MZ header)")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise Refused("not a PE file (no PE signature)")
    nsections, = struct.unpack_from("<H", data, pe + 6)
    opt_size, = struct.unpack_from("<H", data, pe + 20)
    opt = pe + 24
    magic, = struct.unpack_from("<H", data, opt)
    if magic == 0x20B:
        dirs = opt + 112
    elif magic == 0x10B:
        dirs = opt + 96
    else:
        raise Refused("not a PE file (optional header magic 0x%x)" % magic)
    ndirs, = struct.unpack_from("<I", data, dirs - 4)
    if ndirs < 3:
        return None
    rsrc_rva, rsrc_size = struct.unpack_from("<II", data, dirs + 2 * 8)
    if rsrc_rva == 0 or rsrc_size == 0:
        return None
    sections = []
    for i in range(nsections):
        s = opt + opt_size + 40 * i
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, s + 8)
        sections.append((va, max(vsize, rawsize), rawptr))

    def offset(rva):
        for va, size, rawptr in sections:
            if va <= rva < va + size:
                return rawptr + rva - va
        raise Refused("PE resource address 0x%x is outside every section" % rva)

    base = offset(rsrc_rva)

    def entries(dir_off):
        named, ids = struct.unpack_from("<HH", data, base + dir_off + 12)
        for i in range(named + ids):
            name, target = struct.unpack_from("<II", data, base + dir_off + 16 + 8 * i)
            yield name, target

    level1 = [t for n, t in entries(0) if n == 16]
    if not level1 or not level1[0] & 0x80000000:
        return None
    level2 = list(entries(level1[0] & 0x7FFFFFFF))
    if not level2 or not level2[0][1] & 0x80000000:
        return None
    level3 = list(entries(level2[0][1] & 0x7FFFFFFF))
    if not level3 or level3[0][1] & 0x80000000:
        return None
    data_rva, data_size = struct.unpack_from("<II", data, base + level3[0][1])
    start = offset(data_rva)
    block = data[start:start + data_size]
    sig = block.find(b"\xbd\x04\xef\xfe")
    if sig < 0 or sig + 16 > len(block):
        return None
    ms, ls = struct.unpack_from("<II", block, sig + 8)
    return (ms >> 16, ms & 0xFFFF, ls >> 16, ls & 0xFFFF)


def tracked_files():
    r = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True)
    if r.returncode != 0:
        raise Refused("git ls-files failed: %s" % r.stderr.decode("utf-8", "replace").strip())
    return sorted(p for p in r.stdout.decode("utf-8").split("\0") if p)


def newest_source(name, tracked):
    """(mtime, path) of the newest tracked source file of binary `name`; (0, None) when there is none."""
    prefixes = BINARY_SOURCES[name]
    best = (0.0, None)
    for rel in tracked:
        if NOT_SOURCE_RE.search(rel):
            continue
        if not (rel in prefixes or rel.startswith(tuple(p for p in prefixes if p.endswith("/")))
                or MANIFEST_RE.match(rel)):
            continue
        path = os.path.join(ROOT, rel)
        if os.path.isfile(path):
            t = os.path.getmtime(path)
            if t > best[0]:
                best = (t, rel)
    return best


def stale_errors(path, name, version, tracked, pe=True, allow_unversioned=False):
    """Error lines for a binary: version resource (PE only) and age against its sources."""
    errors = []
    if pe:
        with open(path, "rb") as f:
            data = f.read()
        try:
            got = pe_file_version(data)
        except Refused as e:
            got = None
            errors.append("%s: %s" % (path, e))
        else:
            if got is None:
                if allow_unversioned:
                    sys.stderr.write("warning: %s: no version resource (accepted by --allow-unversioned)\n" % path)
                else:
                    errors.append("%s: no version resource" % path)
            else:
                want = tuple(int(x) for x in version.split("."))[:3]
                if got[:3] != want:
                    errors.append("%s: version resource %s, VERSION is %s"
                                  % (path, ".".join(str(x) for x in got), version))
    t_src, rel = newest_source(name, tracked)
    t_bin = os.path.getmtime(path)
    if rel is not None and t_bin < t_src:
        errors.append("%s: older than its source %s (%s < %s UTC)" % (
            path, rel, time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(t_bin)),
            time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(t_src))))
    return errors


# ---------------------------------------------------------------------------------------------------------------------
# stage

def cmd_stage(a):
    epoch = source_date_epoch()
    version = read_version()
    build_dir = os.path.abspath(a.build_dir)
    errors = []
    binaries = {}
    for name in ("driver_lhsync.dll", "LHSync.exe"):
        path = find_binary(build_dir, name)
        if path is None:
            errors.append("%s: not found under %s" % (name, build_dir))
        else:
            binaries[name] = path
    tracked = tracked_files() if binaries else []
    for name, path in binaries.items():
        errors += stale_errors(path, name, version, tracked, pe=True, allow_unversioned=a.allow_unversioned)
    openvr = os.path.abspath(a.openvr_dll)
    if not os.path.isfile(openvr):
        errors.append("openvr_api.dll: %s does not exist" % openvr)
    parts_dir = os.path.abspath(a.headset_parts)
    outputs = headset_outputs()
    for out in outputs:
        if not os.path.isfile(os.path.join(parts_dir, out)):
            errors.append("headset part %s: not in %s" % (out, parts_dir))
    adb_dir = os.path.abspath(a.adb)
    for f in ADB_FILES:
        if not os.path.isfile(os.path.join(adb_dir, f)):
            errors.append("adb: %s is not in %s" % (f, adb_dir))
    driver_static = os.path.join(INSTALLER_DIR, "driver")
    if not os.path.isfile(os.path.join(driver_static, "driver.vrdrivermanifest")):
        errors.append("installer/driver/driver.vrdrivermanifest does not exist")
    if errors:
        raise Refused("\n".join(errors))

    stage = os.path.abspath(a.out)
    if os.path.exists(stage):
        shutil.rmtree(stage)
    os.makedirs(stage)
    for rel in files_under(driver_static):
        copy_file(os.path.join(driver_static, rel), os.path.join(stage, "lhsync", *rel.split("/")), epoch)
    win64 = os.path.join(stage, "lhsync", "bin", "win64")
    copy_file(binaries["driver_lhsync.dll"], os.path.join(win64, "driver_lhsync.dll"), epoch, 0o755)
    copy_file(binaries["LHSync.exe"], os.path.join(win64, "LHSync.exe"), epoch, 0o755)
    copy_file(openvr, os.path.join(win64, "openvr_api.dll"), epoch, 0o755)
    for out in outputs:
        copy_file(os.path.join(parts_dir, out), os.path.join(stage, "headset-parts", out), epoch)
    for f in ADB_FILES:
        copy_file(os.path.join(adb_dir, f), os.path.join(stage, "adb", f), epoch, 0o755 if f != "NOTICE.txt" else 0o644)
    for f in ROOT_FILES:
        copy_file(os.path.join(ROOT, f), os.path.join(stage, f), epoch)
    for rel in files_under(stage):
        print("%s  %s" % (sha256_file(os.path.join(stage, *rel.split("/"))), rel))
    print("staged %s" % stage)
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# fetch-adb

def load_adb_pin(path):
    with open(path, "r", encoding="utf-8") as f:
        pin = json.load(f)
    for key in ("version", "url", "sha256", "files"):
        if key not in pin:
            raise Refused("%s: key %s is missing" % (path, key))
    return pin


def extract_adb(archive, pin, out_dir, epoch):
    got = sha256_file(archive)
    if got != pin["sha256"].lower():
        raise Refused("%s: SHA-256 %s, installer/adb.json pins %s (platform-tools %s)"
                      % (archive, got, pin["sha256"], pin["version"]))
    os.makedirs(out_dir, exist_ok=True)
    with zipfile.ZipFile(archive) as z:
        names = set(z.namelist())
        for member, dest in sorted(pin["files"].items()):
            if member not in names:
                raise Refused("%s: %s is not in the archive" % (archive, member))
            target = os.path.join(out_dir, os.path.basename(dest))
            with z.open(member) as src, open(target, "wb") as dst:
                shutil.copyfileobj(src, dst)
            set_times(target, epoch)
            print("%s  %s" % (sha256_file(target), os.path.basename(dest)))


DOWNLOAD_TRIES = 5


def download_and_extract(url, out_dir, prefix, suffix, extract):
    """Downloads url in up to DOWNLOAD_TRIES tries into a temporary file in out_dir, calls extract(path) and removes
    the file."""
    os.makedirs(out_dir, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=prefix, suffix=suffix, dir=out_dir)
    os.close(fd)
    try:
        print("download %s" % url)
        for left in range(DOWNLOAD_TRIES - 1, -1, -1):
            try:
                with urllib.request.urlopen(url, timeout=120) as r, open(tmp, "wb") as f:
                    shutil.copyfileobj(r, f)
                break
            except (OSError, http.client.HTTPException) as e:
                if not left:
                    raise
                print("download failed: %s; %d more tries" % (e, left))
                time.sleep(5)
        extract(tmp)
    finally:
        os.remove(tmp)


def cmd_fetch_adb(a):
    epoch = source_date_epoch()
    pin = load_adb_pin(a.pin)
    out_dir = os.path.abspath(a.out)
    if a.archive:
        extract_adb(os.path.abspath(a.archive), pin, out_dir, epoch)
        return 0
    download_and_extract(pin["url"], out_dir, "platform-tools-", ".zip",
                         lambda path: extract_adb(path, pin, out_dir, epoch))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# fetch-fonts

def load_font_pin(path):
    with open(path, "r", encoding="utf-8") as f:
        pin = json.load(f)
    for key in ("version", "url", "sha256", "files"):
        if key not in pin:
            raise Refused("%s: key %s is missing" % (path, key))
    names = []
    for member, entry in sorted(pin["files"].items()):
        if not isinstance(entry, dict) or "name" not in entry or "sha256" not in entry:
            raise Refused("%s: files[%s] needs name and sha256" % (path, member))
        names.append(entry["name"])
    if sorted(names) != sorted(FONT_NAMES):
        raise Refused("%s: files give %s, the AppImage takes %s" % (path, ", ".join(sorted(names)),
                                                                     ", ".join(sorted(FONT_NAMES))))
    return pin


def font_errors(fonts_dir, pin):
    """Error lines for a font folder: every file of the pin present with its pinned SHA-256."""
    errors = []
    for _, entry in sorted(pin["files"].items()):
        path = os.path.join(fonts_dir, entry["name"])
        if not os.path.isfile(path):
            errors.append("font file %s: not in %s" % (entry["name"], fonts_dir))
        elif sha256_file(path) != entry["sha256"].lower():
            errors.append("font file %s: SHA-256 %s, installer/fonts.json pins %s"
                          % (path, sha256_file(path), entry["sha256"]))
    return errors


def extract_fonts(archive, pin, out_dir, epoch):
    got = sha256_file(archive)
    if got != pin["sha256"].lower():
        raise Refused("%s: SHA-256 %s, installer/fonts.json pins %s (Liberation fonts %s)"
                      % (archive, got, pin["sha256"], pin["version"]))
    os.makedirs(out_dir, exist_ok=True)
    with tarfile.open(archive, "r:*") as t:
        members = {m.name: m for m in t.getmembers()}
        for member, entry in sorted(pin["files"].items()):
            m = members.get(member)
            if m is None or not m.isfile():
                raise Refused("%s: %s is not in the archive" % (archive, member))
            data = t.extractfile(m).read()
            sha = hashlib.sha256(data).hexdigest()
            if sha != entry["sha256"].lower():
                raise Refused("%s: %s has SHA-256 %s, installer/fonts.json pins %s"
                              % (archive, member, sha, entry["sha256"]))
            target = os.path.join(out_dir, os.path.basename(entry["name"]))
            with open(target, "wb") as f:
                f.write(data)
            os.chmod(target, 0o644)
            set_times(target, epoch)
            print("%s  %s" % (sha, os.path.basename(entry["name"])))


def cmd_fetch_fonts(a):
    epoch = source_date_epoch()
    pin = load_font_pin(a.pin)
    out_dir = os.path.abspath(a.out)
    if a.archive:
        extract_fonts(os.path.abspath(a.archive), pin, out_dir, epoch)
        return 0
    download_and_extract(pin["url"], out_dir, "fonts-", ".tar.gz",
                         lambda path: extract_fonts(path, pin, out_dir, epoch))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# zip

def write_zip(stage, out, epoch, top=ZIP_TOP):
    """Zip of every file under stage, below the folder `top`. Entries sorted by name, time SOURCE_DATE_EPOCH (UTC,
    at least 1980-01-01), mode 0644, Unix attributes, deflate level 9."""
    t = time.gmtime(max(epoch, 315532800))
    date_time = (t.tm_year, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec - t.tm_sec % 2)
    rels = files_under(stage)
    if not rels:
        raise Refused("%s holds no file" % stage)
    tmp = out + ".tmp"
    with zipfile.ZipFile(tmp, "w") as z:
        for rel in rels:
            info = zipfile.ZipInfo(top + "/" + rel, date_time)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 3
            info.external_attr = (0o100644 << 16)
            with open(os.path.join(stage, *rel.split("/")), "rb") as f:
                z.writestr(info, f.read(), compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    os.replace(tmp, out)


def cmd_zip(a):
    out = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_zip(os.path.abspath(a.stage), out, source_date_epoch())
    print("%s  %s" % (sha256_file(out), out))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# sums

def sums_text(folder):
    lines = []
    for name in release_files():
        path = os.path.join(folder, name)
        if os.path.isfile(path):
            lines.append("%s  %s\n" % (sha256_file(path), name))
    return "".join(lines)


def cmd_sums(a):
    folder = os.path.abspath(a.dir)
    text = sums_text(folder)
    if not text:
        raise Refused("%s holds no release file (%s)" % (folder, ", ".join(release_files())))
    with open(os.path.join(folder, SUMS_NAME), "w", encoding="ascii", newline="\n") as f:
        f.write(text)
    sys.stdout.write(text)
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# check

def iss_files_entries(text, defines):
    """(source pattern, dest dir, recursive) of every line of the [Files] section of an Inno Setup script, with
    {#Name} replaced by defines[Name]."""
    out = []
    section = None
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith(";") or line.startswith("#") or line.startswith("//"):
            continue
        m = re.match(r"^\[([A-Za-z]+)\]$", line)
        if m:
            section = m.group(1).lower()
            continue
        if section != "files":
            continue
        params = {}
        for part in re.finditer(r'(\w+)\s*:\s*("([^"]*)"|[^;]*)', line):
            params[part.group(1).lower()] = part.group(3) if part.group(3) is not None else part.group(2).strip()
        if "source" not in params:
            continue
        src = re.sub(r"\{#(\w+)\}", lambda mm: defines.get(mm.group(1), mm.group(0)), params["source"])
        flags = params.get("flags", "").lower().split()
        out.append((src, params.get("destdir", ""), "recursesubdirs" in flags))
    return out


def iss_installs(text, stage, rel_dest):
    """True when an entry of the [Files] section of the script installs stage/<rel_dest> to {app}/<rel_dest>."""
    target = os.path.normcase(os.path.abspath(os.path.join(stage, *rel_dest.split("/"))))
    want_dest = ("{app}\\" + rel_dest.rpartition("/")[0].replace("/", "\\")).rstrip("\\").lower()
    if not os.path.isfile(target):
        return False
    for src, dest, recursive in iss_files_entries(text, {"StageDir": stage.rstrip("\\/")}):
        folder, _, pattern = src.replace("\\", "/").rpartition("/")
        folder = os.path.abspath(folder)
        rel = os.path.relpath(target, os.path.normcase(folder)).replace(os.sep, "/")
        if rel.startswith("../") or not fnmatch.fnmatch(rel.rpartition("/")[2], pattern):
            continue
        sub = rel.rpartition("/")[0]
        if sub and not recursive:
            continue
        got_dest = (dest.rstrip("\\") + ("\\" + sub.replace("/", "\\") if sub else "")).lower()
        if got_dest == want_dest:
            return True
    return False


def cmd_check(a):
    outputs = headset_outputs()
    missing = []
    checked = []
    if a.stage:
        checked.append("stage")
        for rel in ["headset-parts/" + out for out in outputs] + list(ROOT_FILES):
            if not os.path.isfile(os.path.join(a.stage, *rel.split("/"))):
                missing.append("stage: %s" % rel)
    if a.iss:
        checked.append("installer")
        if not a.stage:
            raise Refused("--iss needs --stage: the script's [Files] patterns are resolved against the stage")
        with open(a.iss, "r", encoding="utf-8-sig") as f:
            text = f.read()
        for rel in ["headset-parts/" + out for out in outputs] + list(ROOT_FILES):
            if not iss_installs(text, os.path.abspath(a.stage), rel):
                missing.append("installer: %s" % rel)
    if a.appdir or a.appimage_list:
        checked.append("AppImage")
        if a.appimage_list:
            with open(a.appimage_list, "r", encoding="utf-8") as f:
                listed = {line.strip().lstrip("./") for line in f if line.strip()}
        else:
            listed = set(files_under(a.appdir))
        for rel in appimage_fixed_entries():
            if rel not in listed:
                missing.append("AppImage: %s" % rel)
        for out in outputs:
            if "usr/share/lhsync/headset-parts/" + out not in listed:
                missing.append("AppImage: usr/share/lhsync/headset-parts/%s" % out)
    if a.sums:
        checked.append("SHA256SUMS")
        names = set()
        with open(a.sums, "r", encoding="ascii") as f:
            for line in f:
                m = re.match(r"^[0-9a-f]{64}  (\S+)$", line.rstrip("\n"))
                if m:
                    names.add(m.group(1))
        for out in outputs:
            if out not in names:
                missing.append("SHA256SUMS: %s" % out)
    if not checked:
        sys.stderr.write("check: give at least one of --stage, --iss, --appdir, --appimage-list, --sums\n")
        return 2
    for line in missing:
        print(line)
    if missing:
        return 1
    if "AppImage" in checked:
        print("check: AppImage holds the %d fixed entries (app, SDL2 and its license, payload, fonts and their "
              "license)" % len(appimage_fixed_entries()))
    print("check: %d headset parts in %s" % (len(outputs), ", ".join(checked)))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# appimage-dir

def sdl2_from_ldd(text):
    """Path that an `ldd` output resolves libSDL2-2.0.so.0 to; None when absent or not found."""
    for line in text.splitlines():
        m = re.match(r"^\s*" + re.escape(SDL2_SONAME) + r"\s+=>\s+(\S+)", line)
        if m and m.group(1) != "not":
            return m.group(1)
    return None


def find_sdl2(app):
    """The SDL2 library the app resolves (ldd); Refused when ldd fails or does not resolve it."""
    try:
        r = subprocess.run(["ldd", app], capture_output=True, text=True)
    except OSError as e:
        raise Refused("ldd %s: %s; give --sdl2 <file>" % (app, e))
    path = sdl2_from_ldd(r.stdout)
    if r.returncode != 0 or path is None:
        raise Refused("ldd %s does not resolve %s; give --sdl2 <file>\n%s" % (app, SDL2_SONAME, r.stdout + r.stderr))
    return path


def needs_sdl3(sdl2):
    """True for sdl2-compat: a libSDL2 that opens libSDL3 when it is loaded, which ldd does not show."""
    with open(sdl2, "rb") as f:
        return SDL3_SONAME.encode() in f.read()


def elf_needed(data):
    """The DT_NEEDED entries of a 64-bit little-endian ELF image, in order. Refused when data is no such image."""
    if data[:4] != b"\x7fELF" or data[4:6] != b"\x02\x01":
        raise Refused("not a 64-bit little-endian ELF file")
    phoff, = struct.unpack_from("<Q", data, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", data, 0x36)
    loads = []
    dynamic = None
    for i in range(phnum):
        p_type, _, p_offset, p_vaddr, _, p_filesz = struct.unpack_from("<IIQQQQ", data, phoff + i * phentsize)
        if p_type == 1:  # PT_LOAD
            loads.append((p_vaddr, p_filesz, p_offset))
        elif p_type == 2:  # PT_DYNAMIC
            dynamic = (p_offset, p_filesz)
    if dynamic is None:
        return []
    tags = []
    for off in range(dynamic[0], dynamic[0] + dynamic[1], 16):
        tag, value = struct.unpack_from("<qQ", data, off)
        if tag == 0:  # DT_NULL
            break
        tags.append((tag, value))
    strtab = [value for tag, value in tags if tag == 5]  # DT_STRTAB
    if not strtab:
        raise Refused("ELF dynamic section without DT_STRTAB")
    for vaddr, size, offset in loads:
        if vaddr <= strtab[0] < vaddr + size:
            base = offset + strtab[0] - vaddr
            break
    else:
        raise Refused("ELF string table address 0x%x is outside every segment" % strtab[0])
    return [data[base + value:data.index(b"\0", base + value)].decode() for tag, value in tags if tag == 1]


def find_license(library, candidates):
    """The first file of candidates that exists for the library; None when none does."""
    lib = os.path.dirname(os.path.realpath(library))
    for pattern in candidates:
        path = os.path.normpath(pattern.replace("{lib}", lib))
        if os.path.isfile(path):
            return path
    return None


def appimage_fixed_entries():
    """AppDir paths that every AppImage holds besides the headset parts, sorted."""
    entries = ["AppRun", "lhsync.desktop", "lhsync.svg", APP_LIB + SDL2_SONAME, APP_LIB + SDL2_LICENSE,
               "usr/share/lhsync/lhsync.svg", "usr/share/lhsync/VERSION",
               "usr/share/lhsync/lhsync/driver.vrdrivermanifest",
               "usr/share/lhsync/lhsync/bin/linux64/driver_lhsync.so", "usr/share/lhsync/lhsync/bin/linux64/lhsync",
               "usr/share/lhsync/lhsync-monado", "usr/share/lhsync/driver_lighthouse.so"]
    entries += ["usr/share/lhsync/fonts/" + n for n in FONT_NAMES]
    entries += ["usr/share/lhsync/" + f for f in ROOT_FILES]
    return sorted(entries)


def cmd_appimage_dir(a):
    epoch = source_date_epoch()
    version = read_version()
    build_dir = os.path.abspath(a.build_dir)
    errors = []
    binaries = {}
    for name in ("lhsync", "driver_lhsync.so", "lhsync-monado", "driver_lighthouse.so"):
        path = find_binary(build_dir, name)
        if path is None:
            errors.append("%s: not found under %s" % (name, build_dir))
        else:
            binaries[name] = path
    tracked = tracked_files() if binaries and not a.no_source_check else []
    for name, path in binaries.items():
        if tracked:
            errors += stale_errors(path, name, version, tracked, pe=False)
    parts_dir = os.path.abspath(a.headset_parts)
    outputs = headset_outputs()
    for out in outputs:
        if not os.path.isfile(os.path.join(parts_dir, out)):
            errors.append("headset part %s: not in %s" % (out, parts_dir))
    recipe = os.path.join(INSTALLER_DIR, "appimage")
    for f in ("AppRun", "lhsync.desktop", "lhsync.svg"):
        if not os.path.isfile(os.path.join(recipe, f)):
            errors.append("installer/appimage/%s does not exist" % f)
    fonts_dir = os.path.abspath(a.fonts)
    errors += font_errors(fonts_dir, load_font_pin(a.font_pin))
    sdl2 = None
    if a.sdl2:
        sdl2 = os.path.abspath(a.sdl2)
        if not os.path.isfile(sdl2):
            errors.append("SDL2: %s does not exist" % sdl2)
            sdl2 = None
    elif "lhsync" in binaries:
        try:
            sdl2 = find_sdl2(binaries["lhsync"])
        except Refused as e:
            errors.append(str(e))
    sdl2_license = None
    if a.sdl2_license:
        sdl2_license = os.path.abspath(a.sdl2_license)
        if not os.path.isfile(sdl2_license):
            errors.append("SDL2 license: %s does not exist" % sdl2_license)
    elif sdl2:
        sdl2_license = find_license(sdl2, SDL2_LICENSE_CANDIDATES)
        if sdl2_license is None:
            errors.append("SDL2 license: none of %s exists; give --sdl2-license <file>"
                          % ", ".join(SDL2_LICENSE_CANDIDATES))
    libraries = [(sdl2, SDL2_SONAME, 0o755), (sdl2_license, SDL2_LICENSE, 0o644)]
    sdl3 = None
    if a.sdl3:
        sdl3 = os.path.abspath(a.sdl3)
        if not os.path.isfile(sdl3):
            errors.append("SDL3: %s does not exist" % sdl3)
            sdl3 = None
    elif sdl2 and needs_sdl3(sdl2):
        sdl3 = os.path.join(os.path.dirname(sdl2), SDL3_SONAME)
        if not os.path.isfile(sdl3):
            errors.append("SDL3: %s is sdl2-compat, and %s does not exist; give --sdl3 <file>" % (sdl2, sdl3))
            sdl3 = None
    if sdl3:
        sdl3_license = find_license(sdl3, SDL3_LICENSE_CANDIDATES)
        if sdl3_license is None:
            errors.append("SDL3 license: none of %s exists" % ", ".join(SDL3_LICENSE_CANDIDATES))
        libraries += [(sdl3, SDL3_SONAME, 0o755), (sdl3_license, SDL3_LICENSE, 0o644)]
    for library in (sdl2, sdl3):
        if library is None:
            continue
        with open(library, "rb") as f:
            data = f.read()
        try:
            other = [n for n in elf_needed(data) if n not in GLIBC_LIBRARIES]
        except Refused as e:
            errors.append("%s: %s" % (library, e))
            continue
        if other:
            errors.append("%s needs %s and does not load on a PC without them; a library in bin/lib may need only %s%s"
                          % (library, ", ".join(other), ", ".join(GLIBC_LIBRARIES),
                             "; installer/appimage/build-sdl3.sh builds an SDL3 that opens them at run time, give it "
                             "with --sdl3" if library == sdl3 else ""))
    if errors:
        raise Refused("\n".join(errors))

    appdir = os.path.abspath(a.out)
    if os.path.exists(appdir):
        shutil.rmtree(appdir)
    os.makedirs(appdir)
    copy_file(os.path.join(recipe, "AppRun"), os.path.join(appdir, "AppRun"), epoch, 0o755)
    copy_file(os.path.join(recipe, "lhsync.desktop"), os.path.join(appdir, "lhsync.desktop"), epoch)
    copy_file(os.path.join(recipe, "lhsync.desktop"),
              os.path.join(appdir, "usr", "share", "applications", "lhsync.desktop"), epoch)
    copy_file(os.path.join(recipe, "lhsync.svg"), os.path.join(appdir, "lhsync.svg"), epoch)
    copy_file(os.path.join(recipe, "lhsync.svg"),
              os.path.join(appdir, "usr", "share", "icons", "hicolor", "scalable", "apps", "lhsync.svg"), epoch)
    for source, name, mode in libraries:
        copy_file(source, os.path.join(appdir, *APP_LIB.split("/"), name), epoch, mode)
    share = os.path.join(appdir, "usr", "share", "lhsync")
    copy_file(os.path.join(recipe, "lhsync.svg"), os.path.join(share, "lhsync.svg"), epoch)
    copy_file(os.path.join(ROOT, "VERSION"), os.path.join(share, "VERSION"), epoch)
    for name in FONT_NAMES:
        copy_file(os.path.join(fonts_dir, name), os.path.join(share, "fonts", name), epoch)
    driver_static = os.path.join(INSTALLER_DIR, "driver")
    for rel in files_under(driver_static):
        copy_file(os.path.join(driver_static, rel), os.path.join(share, "lhsync", *rel.split("/")), epoch)
    linux64 = os.path.join(share, "lhsync", "bin", "linux64")
    copy_file(binaries["driver_lhsync.so"], os.path.join(linux64, "driver_lhsync.so"), epoch, 0o755)
    copy_file(binaries["lhsync"], os.path.join(linux64, "lhsync"), epoch, 0o755)
    copy_file(binaries["lhsync-monado"], os.path.join(share, "lhsync-monado"), epoch, 0o755)
    copy_file(binaries["driver_lighthouse.so"], os.path.join(share, "driver_lighthouse.so"), epoch, 0o755)
    for out in outputs:
        copy_file(os.path.join(parts_dir, out), os.path.join(share, "headset-parts", out), epoch)
    for f in ROOT_FILES:
        copy_file(os.path.join(ROOT, f), os.path.join(share, f), epoch)
    listing = files_under(appdir)
    if a.list_out:
        os.makedirs(os.path.dirname(os.path.abspath(a.list_out)), exist_ok=True)
        with open(a.list_out, "w", encoding="utf-8", newline="\n") as f:
            f.write("".join(rel + "\n" for rel in listing))
    for rel in listing:
        print(rel)
    print("AppDir %s" % appdir)
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# Command line

STAGE_HELP = """Stale binary: driver_lhsync.dll or LHSync.exe is refused when
  (1) its VS_FIXEDFILEINFO file version (first three parts) differs from the version in VERSION, or
  (2) it has no version resource (own error text; --allow-unversioned turns it into a warning), or
  (3) its modification time is earlier than that of the newest file `git ls-files` lists among the files it is built
      from: VERSION, CMakeLists.txt, cmake/, platform/ and headsets/<id>/headset.json for both; core/util/, app/ and
      ui/ for LHSync.exe; core/, service/, headsets/ and hosts/steamvr/ for driver_lhsync.dll. Files under
      headsets/<id>/device/, under a tests/ folder and *.md files are not counted."""


def parser():
    p = argparse.ArgumentParser(prog="package.py", description=__doc__.split("\n\n")[0],
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="command", required=True)
    default_out = os.path.join(ROOT, "build", "packaging")

    s = sub.add_parser("stage", help="lay out the Windows install folder", epilog=STAGE_HELP,
                       formatter_class=argparse.RawDescriptionHelpFormatter)
    s.add_argument("--build-dir", required=True, help="CMake build directory (bin/Release/LHSync.exe, ...)")
    s.add_argument("--headset-parts", default=os.path.join(ROOT, "build", "headsets", "out"),
                   help="folder with every manifest's build.output (default: build/headsets/out)")
    s.add_argument("--adb", default=os.path.join(default_out, "adb"), help="folder from fetch-adb")
    s.add_argument("--openvr-dll", default=os.path.join(ROOT, "third_party", "openvr", "bin", "win64",
                                                        "openvr_api.dll"))
    s.add_argument("--out", default=os.path.join(default_out, "stage"), help="stage folder (replaced)")
    s.add_argument("--allow-unversioned", action="store_true",
                   help="accept a PE file without version resource (warning); not for release files")
    s.set_defaults(func=cmd_stage)

    s = sub.add_parser("fetch-adb", help="download and extract adb (installer/adb.json)")
    s.add_argument("--pin", default=os.path.join(INSTALLER_DIR, "adb.json"))
    s.add_argument("--out", default=os.path.join(default_out, "adb"))
    s.add_argument("--archive", help="local platform-tools archive in place of the download")
    s.set_defaults(func=cmd_fetch_adb)

    s = sub.add_parser("fetch-fonts", help="download and extract the Linux app's fonts (installer/fonts.json)",
                       epilog="Every file taken from the archive is checked against its SHA-256 in the pin file.")
    s.add_argument("--pin", default=os.path.join(INSTALLER_DIR, "fonts.json"))
    s.add_argument("--out", default=os.path.join(default_out, "fonts"))
    s.add_argument("--archive", help="local font archive in place of the download")
    s.set_defaults(func=cmd_fetch_fonts)

    s = sub.add_parser("zip", help="write LHSync-windows.zip from a stage folder")
    s.add_argument("--stage", default=os.path.join(default_out, "stage"))
    s.add_argument("--out", default=os.path.join(default_out, "out", WINDOWS_ZIP))
    s.set_defaults(func=cmd_zip)

    s = sub.add_parser("sums", help="write SHA256SUMS in a folder of release files")
    s.add_argument("--dir", default=os.path.join(default_out, "out"))
    s.set_defaults(func=cmd_sums)

    s = sub.add_parser("check", help="every headset part is in the stage, installer, AppImage and SHA256SUMS",
                       epilog="The AppImage check also needs: " + ", ".join(appimage_fixed_entries()))
    s.add_argument("--stage", help="stage folder")
    s.add_argument("--iss", help="Inno Setup script (needs --stage)")
    s.add_argument("--appdir", help="AppDir folder")
    s.add_argument("--appimage-list", help="file list of the AppImage (appimage-dir --list-out)")
    s.add_argument("--sums", help="SHA256SUMS file")
    s.set_defaults(func=cmd_check)

    s = sub.add_parser("appimage-dir", help="lay out the AppDir of LHSync-x86_64.AppImage",
                       epilog="Stale binary: rule (3) of `stage --help` with hosts/monado/ for lhsync-monado.",
                       formatter_class=argparse.RawDescriptionHelpFormatter)
    s.add_argument("--build-dir", required=True, help="Linux CMake build directory")
    s.add_argument("--headset-parts", default=os.path.join(ROOT, "build", "headsets", "out"))
    s.add_argument("--out", default=os.path.join(default_out, "AppDir"), help="AppDir folder (replaced)")
    s.add_argument("--list-out", help="file that receives the AppDir's file list")
    s.add_argument("--fonts", default=os.path.join(default_out, "fonts"),
                   help="folder from fetch-fonts (default: build/packaging/fonts); files checked against the pin")
    s.add_argument("--font-pin", default=os.path.join(INSTALLER_DIR, "fonts.json"))
    s.add_argument("--sdl2", help="libSDL2-2.0.so.0 to bundle (default: the library `ldd` resolves for lhsync)")
    s.add_argument("--sdl2-license", help="SDL2 license text (default: the first that exists of: %s)"
                   % ", ".join(SDL2_LICENSE_CANDIDATES))
    s.add_argument("--sdl3", help="libSDL3.so.0 to bundle (default: for an sdl2-compat SDL2, the libSDL3.so.0 beside "
                   "it); license: the first that exists of: %s" % ", ".join(SDL3_LICENSE_CANDIDATES))
    s.add_argument("--no-source-check", action="store_true",
                   help="skip the age check against tracked sources (for a checkout without git)")
    s.set_defaults(func=cmd_appimage_dir)
    return p


def main(argv):
    a = parser().parse_args(argv[1:])
    try:
        return a.func(a)
    except Refused as e:
        sys.stderr.write("package.py %s: refused:\n%s\n" % (a.command, e))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

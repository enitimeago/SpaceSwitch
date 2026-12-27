#!/usr/bin/env python3
"""Build steps of the headset device parts (called by headsets/common/device.cmake).

  inline  --js <template> --c <source> --headers <dir> --out <file>
          Replaces each line `#include "<name>"` of the C source with the file <dir>/<name>, then puts the C source
          in place of @CSRC@ in the JavaScript template and 0 in place of @DUR@.
  subst   --in <file> --out <file> KEY=VALUE...
          Replaces each @KEY@ with VALUE.
  fetch   --url <url> --sha256 <hex> --out <file> [--xz]
          Downloads url in up to 5 tries (unpacks it with xz when --xz is given) to out. The SHA-256 of the result
          must equal hex.
          An existing out with that SHA-256 is kept.
  pack    --out <file.zip | file.tar.gz> [--prefix <dir/>] ENTRY...
          ENTRY: <t|b>,<octal mode>,<archive name>=<source path>. t: text, written with LF line ends; b: binary.
          Entries get the mode given and the time FIXED_TIME.
"""
import argparse
import gzip
import hashlib
import http.client
import io
import lzma
import os
import re
import sys
import tarfile
import time
import urllib.request
import zipfile

FETCH_TRIES = 5
FIXED_TIME = (2026, 1, 1, 0, 0, 0)
FIXED_EPOCH = 1767225600  # 2026-01-01 00:00:00 UTC
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"\s*$')


def read_text(path):
    with open(path, "r", encoding="utf-8", newline="") as f:
        return f.read().replace("\r\n", "\n")


def write_bytes(path, data):
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def cmd_inline(a):
    out = []
    for line in read_text(a.c).split("\n"):
        m = INCLUDE_RE.match(line)
        header = os.path.join(a.headers, m.group(1)) if m else None
        if header and os.path.isfile(header):
            out.append(read_text(header).rstrip("\n"))
        else:
            out.append(line)
    csrc = "\n".join(out)
    for bad in ("`", "${"):
        if bad in csrc:
            sys.exit(f"inline: the C source holds {bad!r}, which a JavaScript template literal changes")
    js = read_text(a.js)
    if "@CSRC@" not in js:
        sys.exit("inline: the template holds no @CSRC@")
    js = js.replace("@CSRC@", csrc).replace("@DUR@", "0")
    write_bytes(a.out, js.encode("utf-8"))


def cmd_subst(a):
    text = read_text(a.input)
    for kv in a.pairs:
        k, _, v = kv.partition("=")
        text = text.replace(f"@{k}@", v)
    write_bytes(a.out, text.encode("utf-8"))


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def cmd_fetch(a):
    if os.path.isfile(a.out):
        with open(a.out, "rb") as f:
            if sha256(f.read()) == a.sha256:
                return
    print(f"fetch: {a.url}")
    for left in range(FETCH_TRIES - 1, -1, -1):
        try:
            with urllib.request.urlopen(a.url, timeout=120) as r:
                data = r.read()
            break
        except (OSError, http.client.HTTPException) as e:
            if not left:
                raise
            print(f"fetch: {e}; {left} more tries")
            time.sleep(5)
    if a.xz:
        data = lzma.decompress(data)
    got = sha256(data)
    if got != a.sha256:
        sys.exit(f"fetch: SHA-256 of {a.url} is {got}, expected {a.sha256}")
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    write_bytes(a.out, data)


def entries(specs):
    for spec in specs:
        kind, mode, rest = spec.split(",", 2)
        name, _, src = rest.partition("=")
        if kind not in ("t", "b") or not name or not src:
            sys.exit(f"pack: bad entry {spec!r}")
        with open(src, "rb") as f:
            data = f.read()
        if kind == "t":
            data = data.replace(b"\r\n", b"\n")
        yield name, int(mode, 8), data


def cmd_pack(a):
    prefix = a.prefix or ""
    buf = io.BytesIO()
    if a.out.endswith(".zip"):
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            for name, mode, data in entries(a.entries):
                info = zipfile.ZipInfo(prefix + name, date_time=FIXED_TIME)
                info.external_attr = (0o100000 | mode) << 16
                info.create_system = 3
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
    elif a.out.endswith(".tar.gz"):
        raw = io.BytesIO()
        with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as t:
            dirs = set()
            for name, mode, data in entries(a.entries):
                parts = (prefix + name).split("/")[:-1]
                for i in range(1, len(parts) + 1):
                    d = "/".join(parts[:i])
                    if d and d not in dirs:
                        dirs.add(d)
                        info = tarfile.TarInfo(d + "/")
                        info.type, info.mode, info.mtime = tarfile.DIRTYPE, 0o755, FIXED_EPOCH
                        t.addfile(info)
                info = tarfile.TarInfo(prefix + name)
                info.size, info.mode, info.mtime = len(data), mode, FIXED_EPOCH
                t.addfile(info, io.BytesIO(data))
        with gzip.GzipFile(fileobj=buf, mode="wb", mtime=FIXED_EPOCH, filename="") as g:
            g.write(raw.getvalue())
    else:
        sys.exit(f"pack: {a.out}: the name ends neither in .zip nor in .tar.gz")
    write_bytes(a.out, buf.getvalue())
    print(f"pack: {a.out} ({len(buf.getvalue())} bytes)")


def main(argv):
    p = argparse.ArgumentParser(description="Build steps of the headset device parts.")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("inline")
    s.add_argument("--js", required=True)
    s.add_argument("--c", required=True)
    s.add_argument("--headers", required=True)
    s.add_argument("--out", required=True)
    s = sub.add_parser("subst")
    s.add_argument("--in", dest="input", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("pairs", nargs="*")
    s = sub.add_parser("fetch")
    s.add_argument("--url", required=True)
    s.add_argument("--sha256", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("--xz", action="store_true")
    s = sub.add_parser("pack")
    s.add_argument("--out", required=True)
    s.add_argument("--prefix")
    s.add_argument("entries", nargs="+")
    a = p.parse_args(argv[1:])
    {"inline": cmd_inline, "subst": cmd_subst, "fetch": cmd_fetch, "pack": cmd_pack}[a.cmd](a)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

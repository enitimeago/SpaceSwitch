"""Tests of tools/package.py. Run: python -m unittest discover -s tests/tools"""

import contextlib
import hashlib
import io
import json
import os
import re
import struct
import sys
import tarfile
import tempfile
import unittest
import zipfile
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import package  # noqa: E402

VERSION = package.read_version()


def make_pe(version=None):
    """Bytes of a PE32+ image with one .rsrc section; with an RT_VERSION resource when version is (a, b, c, d)."""
    dos = bytearray(64)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 64)
    coff = struct.pack("<HHIIIHH", 0x8664, 1, 0, 0, 0, 240, 0x2022)
    opt = bytearray(240)
    struct.pack_into("<H", opt, 0, 0x20B)
    struct.pack_into("<I", opt, 108, 16)
    rsrc = bytearray()
    if version is not None:
        a, b, c, d = version
        fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, (a << 16) | b, (c << 16) | d, (a << 16) | b, (c << 16) | d,
                            0x3F, 0, 0x40004, 2, 0, 0, 0)
        key = "VS_VERSION_INFO\0".encode("utf-16-le")
        head = struct.pack("<HHH", 0, len(fixed), 0) + key
        head += b"\0" * ((4 - len(head) % 4) % 4)
        vinfo = bytearray(head + fixed)
        struct.pack_into("<H", vinfo, 0, len(vinfo))

        def directory(entry_id, target):
            return struct.pack("<IIHHHH", 0, 0, 0, 0, 0, 1) + struct.pack("<II", entry_id, target)

        rsrc += directory(16, 0x80000000 | 24)
        rsrc += directory(1, 0x80000000 | 48)
        rsrc += directory(0x409, 72)
        rsrc += struct.pack("<IIII", 0x1000 + 88, len(vinfo), 0, 0)
        rsrc += vinfo
    else:
        rsrc += struct.pack("<IIHHHH", 0, 0, 0, 0, 0, 0)
    rsrc += b"\0" * ((512 - len(rsrc) % 512) % 512)
    if version is not None:
        struct.pack_into("<II", opt, 112 + 16, 0x1000, len(rsrc))
    section = struct.pack("<8sIIIIIIHHI", b".rsrc", len(rsrc), 0x1000, len(rsrc), 0x200, 0, 0, 0, 0, 0x40000040)
    headers = bytes(dos) + b"PE\0\0" + coff + bytes(opt) + section
    headers += b"\0" * (0x200 - len(headers))
    return headers + bytes(rsrc)


def make_elf(*needed, tail=b""):
    """Bytes of a 64-bit x86-64 shared library whose dynamic section needs the libraries named, followed by tail."""
    base = 0x400000
    strtab = b"\0"
    offsets = []
    for name in needed:
        offsets.append(len(strtab))
        strtab += name.encode() + b"\0"
    str_off = 64 + 2 * 56
    dyn_off = str_off + len(strtab)
    dynamic = b"".join(struct.pack("<qQ", 1, o) for o in offsets)
    dynamic += struct.pack("<qQ", 5, base + str_off) + struct.pack("<qQ", 10, len(strtab)) + struct.pack("<qQ", 0, 0)
    size = dyn_off + len(dynamic)
    header = b"\x7fELF\x02\x01\x01" + bytes(9)
    header += struct.pack("<HHIQQQIHHHHHH", 3, 62, 1, 0, 64, 0, 0, 64, 56, 2, 64, 0, 0)
    load = struct.pack("<IIQQQQQQ", 1, 4, 0, base, base, size, size, 0x1000)
    dyn = struct.pack("<IIQQQQQQ", 2, 6, dyn_off, base + dyn_off, base + dyn_off, len(dynamic), len(dynamic), 8)
    return header + load + dyn + strtab + dynamic + tail


def write(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def run(*argv):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = package.main(["package.py", *argv])
    return code, out.getvalue(), err.getvalue()


def make_fonts(folder):
    """Writes the font files and a pin file that pins them; returns the pin path."""
    files = {}
    for name in package.FONT_NAMES:
        data = ("font " + name).encode()
        write(os.path.join(folder, name), data)
        files["liberation-fonts-ttf-9.9.9/" + name] = {"name": name, "sha256": hashlib.sha256(data).hexdigest()}
    pin = os.path.join(folder, "..", "fonts-pin.json")
    with open(pin, "w", encoding="utf-8") as f:
        json.dump({"version": "9.9.9", "url": "https://example.invalid/f.tar.gz", "sha256": "0" * 64,
                   "files": files}, f)
    return pin


def write_appimage_list(path, skip=()):
    entries = package.appimage_fixed_entries() + ["usr/share/lhsync/headset-parts/" + o
                                                  for o in package.headset_outputs()]
    with open(path, "w", encoding="utf-8") as f:
        f.write("".join(e + "\n" for e in entries if e not in skip))


def version_tuple(text):
    return tuple(int(x) for x in text.split(".")) + (0,)


class PeVersion(unittest.TestCase):
    def test_reads_fixed_file_version(self):
        self.assertEqual(package.pe_file_version(make_pe((2, 0, 7, 0))), (2, 0, 7, 0))

    def test_no_resource(self):
        self.assertIsNone(package.pe_file_version(make_pe(None)))

    def test_not_pe(self):
        with self.assertRaises(package.Refused):
            package.pe_file_version(b"\x7fELF" + b"\0" * 100)


class Stage(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = self.tmp.name
        self.build = os.path.join(t, "build")
        self.parts = os.path.join(t, "parts")
        self.adb = os.path.join(t, "adb")
        self.stage = os.path.join(t, "stage")
        for out in package.headset_outputs():
            write(os.path.join(self.parts, out), out.encode())
        for f in package.ADB_FILES:
            write(os.path.join(self.adb, f))

    def tearDown(self):
        self.tmp.cleanup()

    def stage_args(self):
        return ("stage", "--build-dir", self.build, "--headset-parts", self.parts, "--adb", self.adb, "--out",
                self.stage)

    def put_binaries(self, dll_version, exe_version):
        write(os.path.join(self.build, "bin", "Release", "driver_lhsync.dll"), make_pe(dll_version))
        write(os.path.join(self.build, "bin", "Release", "LHSync.exe"), make_pe(exe_version))

    def test_layout(self):
        v = version_tuple(VERSION)
        self.put_binaries(v, v)
        with mock.patch.object(package, "tracked_files", return_value=[]):
            code, out, err = run(*self.stage_args())
        self.assertEqual(code, 0, err)
        files = package.files_under(self.stage)
        for rel in ("lhsync/driver.vrdrivermanifest", "lhsync/bin/win64/driver_lhsync.dll",
                    "lhsync/bin/win64/LHSync.exe", "lhsync/bin/win64/openvr_api.dll", "adb/adb.exe",
                    "adb/AdbWinApi.dll", "adb/AdbWinUsbApi.dll", "adb/NOTICE.txt", "LICENSE",
                    "THIRD_PARTY_NOTICES.md"):
            self.assertIn(rel, files)
        for part in package.headset_outputs():
            self.assertIn("headset-parts/" + part, files)
        self.assertEqual(os.path.getmtime(os.path.join(self.stage, "LICENSE")), package.DEFAULT_EPOCH)

    def test_refuses_missing_version_resource(self):
        self.put_binaries(version_tuple(VERSION), None)
        with mock.patch.object(package, "tracked_files", return_value=[]):
            code, out, err = run(*self.stage_args())
        self.assertEqual(code, 1)
        self.assertRegex(err, r"LHSync\.exe: no version resource")
        self.assertFalse(os.path.exists(self.stage))

    def test_allow_unversioned_warns(self):
        self.put_binaries(version_tuple(VERSION), None)
        with mock.patch.object(package, "tracked_files", return_value=[]):
            code, out, err = run(*self.stage_args(), "--allow-unversioned")
        self.assertEqual(code, 0, err)
        self.assertIn("warning:", err)

    def test_refuses_other_version(self):
        self.put_binaries((1, 28, 0, 0), version_tuple(VERSION))
        with mock.patch.object(package, "tracked_files", return_value=[]):
            code, out, err = run(*self.stage_args())
        self.assertEqual(code, 1)
        self.assertRegex(err, r"driver_lhsync\.dll: version resource 1\.28\.0\.0, VERSION is " + re.escape(VERSION))

    def test_refuses_binary_older_than_source(self):
        v = version_tuple(VERSION)
        self.put_binaries(v, v)
        newer = os.path.getmtime(os.path.join(self.build, "bin", "Release", "LHSync.exe")) + 60
        with mock.patch.object(package, "tracked_files", return_value=["core/x.cpp"]), \
                mock.patch.object(package, "newest_source", return_value=(newer, "core/x.cpp")):
            code, out, err = run(*self.stage_args())
        self.assertEqual(code, 1)
        self.assertRegex(err, r"LHSync\.exe: older than its source core/x\.cpp")
        self.assertRegex(err, r"driver_lhsync\.dll: older than its source core/x\.cpp")

    def test_refuses_missing_headset_part(self):
        v = version_tuple(VERSION)
        self.put_binaries(v, v)
        missing = package.headset_outputs()[0]
        os.remove(os.path.join(self.parts, missing))
        with mock.patch.object(package, "tracked_files", return_value=[]):
            code, out, err = run(*self.stage_args())
        self.assertEqual(code, 1)
        self.assertIn("headset part %s: not in" % missing, err)

    def test_source_sets(self):
        tracked = ["app/main.cpp", "hosts/steamvr/driver_main.cpp", "headsets/quest/device/quest.c",
                   "headsets/quest/rig.cpp", "core/README.md", "tests/unit/x.cpp", "tools/package.py"]
        times = {"app/main.cpp": 10, "hosts/steamvr/driver_main.cpp": 20, "headsets/quest/device/quest.c": 99,
                 "headsets/quest/rig.cpp": 5, "core/README.md": 98, "tests/unit/x.cpp": 97, "tools/package.py": 96}
        with mock.patch.object(package.os.path, "isfile", return_value=True), \
                mock.patch.object(package.os.path, "getmtime",
                                  side_effect=lambda p: times[os.path.relpath(p, ROOT).replace(os.sep, "/")]):
            self.assertEqual(package.newest_source("LHSync.exe", tracked), (10, "app/main.cpp"))
            self.assertEqual(package.newest_source("driver_lhsync.dll", tracked),
                             (20, "hosts/steamvr/driver_main.cpp"))
            # The app is not built from the service, the solver or a rig parser; the driver is.
            for rel, t in (("service/service.cpp", 30), ("core/solve/solver.cpp", 31), ("headsets/quest/rig.cpp", 32)):
                times[rel] = t
                self.assertEqual(package.newest_source("LHSync.exe", tracked + [rel]), (10, "app/main.cpp"))
                self.assertEqual(package.newest_source("driver_lhsync.dll", tracked + [rel]), (t, rel))
            for rel, t in (("core/util/modules.cpp", 40), ("headsets/quest/headset.json", 41)):
                times[rel] = t
                self.assertEqual(package.newest_source("LHSync.exe", tracked + [rel]), (t, rel))
                self.assertEqual(package.newest_source("driver_lhsync.dll", tracked + [rel]), (t, rel))


class Zip(unittest.TestCase):
    def test_two_runs_identical(self):
        with tempfile.TemporaryDirectory() as t:
            stage = os.path.join(t, "stage")
            write(os.path.join(stage, "lhsync", "bin", "win64", "b.dll"), b"bbbb" * 1000)
            write(os.path.join(stage, "adb", "a.exe"), b"aaaa")
            write(os.path.join(stage, "LICENSE"), b"MIT")
            package.write_zip(stage, os.path.join(t, "1.zip"), package.DEFAULT_EPOCH)
            os.utime(os.path.join(stage, "LICENSE"), (1000000000, 1000000000))
            os.chmod(os.path.join(stage, "adb", "a.exe"), 0o600)
            package.write_zip(stage, os.path.join(t, "2.zip"), package.DEFAULT_EPOCH)
            with open(os.path.join(t, "1.zip"), "rb") as f1, open(os.path.join(t, "2.zip"), "rb") as f2:
                self.assertEqual(hashlib.sha256(f1.read()).hexdigest(), hashlib.sha256(f2.read()).hexdigest())
            with zipfile.ZipFile(os.path.join(t, "1.zip")) as z:
                names = z.namelist()
                self.assertEqual(names, sorted(names))
                self.assertEqual(names, ["LHSync/LICENSE", "LHSync/adb/a.exe", "LHSync/lhsync/bin/win64/b.dll"])
                for info in z.infolist():
                    self.assertEqual(info.date_time, (2026, 1, 1, 0, 0, 0))
                    self.assertEqual(info.external_attr >> 16, 0o100644)


class Sums(unittest.TestCase):
    def test_format(self):
        with tempfile.TemporaryDirectory() as t:
            names = [package.SETUP_NAME, package.WINDOWS_ZIP] + package.headset_outputs()
            for n in names:
                write(os.path.join(t, n), n.encode())
            write(os.path.join(t, "unrelated.txt"))
            code, out, err = run("sums", "--dir", t)
            self.assertEqual(code, 0, err)
            with open(os.path.join(t, "SHA256SUMS"), "rb") as f:
                data = f.read()
            self.assertNotIn(b"\r", data)
            lines = data.decode("ascii").splitlines()
            self.assertEqual(len(lines), len(names))
            got = []
            for line in lines:
                m = re.match(r"^([0-9a-f]{64})  (\S+)$", line)
                self.assertIsNotNone(m, line)
                self.assertEqual(m.group(1), hashlib.sha256(m.group(2).encode()).hexdigest())
                got.append(m.group(2))
            self.assertEqual(got, sorted(names))


class Check(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.stage = os.path.join(self.tmp.name, "stage")
        self.outputs = package.headset_outputs()
        for out in self.outputs:
            write(os.path.join(self.stage, "headset-parts", out))
        for rel in package.ROOT_FILES:
            write(os.path.join(self.stage, *rel.split("/")))

    def tearDown(self):
        self.tmp.cleanup()

    def test_complete(self):
        appdir = os.path.join(self.tmp.name, "AppDir")
        for out in self.outputs:
            write(os.path.join(appdir, "usr", "share", "lhsync", "headset-parts", out))
        for rel in package.appimage_fixed_entries():
            write(os.path.join(appdir, *rel.split("/")))
        sums = os.path.join(self.tmp.name, "SHA256SUMS")
        with open(sums, "w", newline="\n") as f:
            f.write("".join("%s  %s\n" % ("0" * 64, o) for o in self.outputs))
        code, out, err = run("check", "--stage", self.stage, "--iss", os.path.join(ROOT, "installer", "LHSync.iss"),
                             "--appdir", appdir, "--sums", sums)
        self.assertEqual(code, 0, out + err)

    def test_missing_headset_part(self):
        missing = self.outputs[-1]
        os.remove(os.path.join(self.stage, "headset-parts", missing))
        listing = os.path.join(self.tmp.name, "appimage-files.txt")
        write_appimage_list(listing, skip=("usr/share/lhsync/headset-parts/" + missing,))
        sums = os.path.join(self.tmp.name, "SHA256SUMS")
        with open(sums, "w", newline="\n") as f:
            f.write("".join("%s  %s\n" % ("0" * 64, o) for o in self.outputs[:-1]))
        code, out, err = run("check", "--stage", self.stage, "--iss", os.path.join(ROOT, "installer", "LHSync.iss"),
                             "--appimage-list", listing, "--sums", sums)
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines(), [
            "stage: headset-parts/" + missing,
            "installer: headset-parts/" + missing,
            "AppImage: usr/share/lhsync/headset-parts/" + missing,
            "SHA256SUMS: " + missing,
        ])

    def test_missing_license(self):
        os.remove(os.path.join(self.stage, "third_party", "openvr", "LICENSE"))
        code, out, err = run("check", "--stage", self.stage, "--iss", os.path.join(ROOT, "installer", "LHSync.iss"))
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines(), ["stage: third_party/openvr/LICENSE",
                                            "installer: third_party/openvr/LICENSE"])

    def test_script_without_headset_parts_line(self):
        iss = os.path.join(self.tmp.name, "x.iss")
        with open(iss, "w") as f:
            f.write('[Files]\nSource: "{#StageDir}\\adb\\*"; DestDir: "{app}\\adb"; Flags: ignoreversion\n'
                    'Source: "{#StageDir}\\*"; DestDir: "{app}\\headset-parts"\n')
        code, out, err = run("check", "--stage", self.stage, "--iss", iss)
        self.assertEqual(code, 1)
        self.assertEqual(len(out.splitlines()), len(self.outputs) + len(package.ROOT_FILES))

    def test_recursive_entry(self):
        iss = os.path.join(self.tmp.name, "x.iss")
        with open(iss, "w") as f:
            f.write('[Files]\nSource: "{#StageDir}\\*"; DestDir: "{app}"; Flags: recursesubdirs\n')
        code, out, err = run("check", "--stage", self.stage, "--iss", iss)
        self.assertEqual(code, 0, out + err)

    def test_appimage_missing_font_sdl2_license(self):
        listing = os.path.join(self.tmp.name, "appimage-files.txt")
        for rel in ("usr/share/lhsync/fonts/LiberationSans-Regular.ttf", "usr/share/lhsync/fonts/LiberationSans-Bold.ttf",
                    "usr/share/lhsync/fonts/LICENSE", package.APP_LIB + "libSDL2-2.0.so.0",
                    package.APP_LIB + "SDL2-LICENSE.txt", "usr/share/lhsync/third_party/openvr/LICENSE"):
            write_appimage_list(listing, skip=(rel,))
            code, out, err = run("check", "--appimage-list", listing)
            self.assertEqual(code, 1, rel)
            self.assertEqual(out.splitlines(), ["AppImage: " + rel])

    def test_appimage_list_complete(self):
        listing = os.path.join(self.tmp.name, "appimage-files.txt")
        write_appimage_list(listing)
        code, out, err = run("check", "--appimage-list", listing)
        self.assertEqual(code, 0, out + err)
        self.assertIn("fixed entries", out)

    def test_no_input(self):
        self.assertEqual(run("check")[0], 2)


class FetchAdb(unittest.TestCase):
    def make_archive(self, path):
        with zipfile.ZipFile(path, "w") as z:
            for f in package.ADB_FILES:
                z.writestr("platform-tools/" + f, f.encode())
            z.writestr("platform-tools/fastboot.exe", b"fb")
        with open(path, "rb") as f:
            return hashlib.sha256(f.read()).hexdigest()

    def pin(self, t, sha):
        path = os.path.join(t, "adb.json")
        with open(os.path.join(ROOT, "installer", "adb.json"), encoding="utf-8") as f:
            data = json.load(f)
        data["sha256"] = sha
        with open(path, "w", encoding="utf-8") as f:
            json.dump(data, f)
        return path

    def test_hash_mismatch(self):
        with tempfile.TemporaryDirectory() as t:
            archive = os.path.join(t, "pt.zip")
            sha = self.make_archive(archive)
            out = os.path.join(t, "adb")
            code, o, err = run("fetch-adb", "--pin", self.pin(t, "f" * 64), "--archive", archive, "--out", out)
            self.assertEqual(code, 1)
            self.assertIn("SHA-256 %s, installer/adb.json pins %s" % (sha, "f" * 64), err)
            self.assertFalse(os.path.exists(os.path.join(out, "adb.exe")))

    def test_extract(self):
        with tempfile.TemporaryDirectory() as t:
            archive = os.path.join(t, "pt.zip")
            sha = self.make_archive(archive)
            out = os.path.join(t, "adb")
            code, o, err = run("fetch-adb", "--pin", self.pin(t, sha), "--archive", archive, "--out", out)
            self.assertEqual(code, 0, err)
            self.assertEqual(sorted(os.listdir(out)), sorted(package.ADB_FILES))

    def test_pin_file(self):
        pin = package.load_adb_pin(os.path.join(ROOT, "installer", "adb.json"))
        self.assertRegex(pin["sha256"], r"^[0-9a-f]{64}$")
        self.assertTrue(pin["url"].startswith("https://dl.google.com/android/repository/platform-tools_r"))
        self.assertIn(pin["version"], pin["url"])
        self.assertEqual(sorted(os.path.basename(v) for v in pin["files"].values()), sorted(package.ADB_FILES))


class FetchFonts(unittest.TestCase):
    def make_archive(self, t, regular=b"regular"):
        path = os.path.join(t, "fonts.tar.gz")
        contents = {"LiberationSans-Regular.ttf": regular, "LiberationSans-Bold.ttf": b"bold", "LICENSE": b"OFL",
                    "LiberationMono-Regular.ttf": b"mono"}
        with tarfile.open(path, "w:gz") as tf:
            for name, data in sorted(contents.items()):
                info = tarfile.TarInfo("liberation-fonts-ttf-9.9.9/" + name)
                info.size = len(data)
                tf.addfile(info, io.BytesIO(data))
        with open(path, "rb") as f:
            return path, hashlib.sha256(f.read()).hexdigest()

    def pin(self, t, archive_sha, regular_sha=None):
        files = {}
        for name, data in (("LiberationSans-Regular.ttf", b"regular"), ("LiberationSans-Bold.ttf", b"bold"),
                           ("LICENSE", b"OFL")):
            sha = hashlib.sha256(data).hexdigest()
            if name == "LiberationSans-Regular.ttf" and regular_sha:
                sha = regular_sha
            files["liberation-fonts-ttf-9.9.9/" + name] = {"name": name, "sha256": sha}
        path = os.path.join(t, "fonts.json")
        with open(path, "w", encoding="utf-8") as f:
            json.dump({"version": "9.9.9", "url": "https://example.invalid/f.tar.gz", "sha256": archive_sha,
                       "files": files}, f)
        return path

    def test_extract(self):
        with tempfile.TemporaryDirectory() as t:
            archive, sha = self.make_archive(t)
            out = os.path.join(t, "fonts")
            code, o, err = run("fetch-fonts", "--pin", self.pin(t, sha), "--archive", archive, "--out", out)
            self.assertEqual(code, 0, err)
            self.assertEqual(sorted(os.listdir(out)), sorted(package.FONT_NAMES))
            self.assertEqual(os.path.getmtime(os.path.join(out, "LICENSE")), package.DEFAULT_EPOCH)

    def test_archive_hash_mismatch(self):
        with tempfile.TemporaryDirectory() as t:
            archive, sha = self.make_archive(t)
            out = os.path.join(t, "fonts")
            code, o, err = run("fetch-fonts", "--pin", self.pin(t, "f" * 64), "--archive", archive, "--out", out)
            self.assertEqual(code, 1)
            self.assertIn("SHA-256 %s, installer/fonts.json pins %s" % (sha, "f" * 64), err)
            self.assertFalse(os.path.exists(os.path.join(out, "LICENSE")))

    def test_file_hash_mismatch(self):
        with tempfile.TemporaryDirectory() as t:
            archive, sha = self.make_archive(t, regular=b"changed")
            out = os.path.join(t, "fonts")
            code, o, err = run("fetch-fonts", "--pin", self.pin(t, sha), "--archive", archive, "--out", out)
            self.assertEqual(code, 1)
            self.assertIn("LiberationSans-Regular.ttf has SHA-256 %s" % hashlib.sha256(b"changed").hexdigest(), err)

    def test_pin_file(self):
        pin = package.load_font_pin(os.path.join(ROOT, "installer", "fonts.json"))
        self.assertRegex(pin["sha256"], r"^[0-9a-f]{64}$")
        self.assertTrue(pin["url"].startswith("https://"))
        self.assertIn(pin["version"], pin["url"])
        self.assertEqual(sorted(e["name"] for e in pin["files"].values()), sorted(package.FONT_NAMES))
        for e in pin["files"].values():
            self.assertRegex(e["sha256"], r"^[0-9a-f]{64}$")


class Sdl2(unittest.TestCase):
    def test_elf_needed(self):
        self.assertEqual(package.elf_needed(make_elf("libSDL2-2.0.so.0", "libm.so.6", "libc.so.6")),
                         ["libSDL2-2.0.so.0", "libm.so.6", "libc.so.6"])
        self.assertEqual(package.elf_needed(make_elf()), [])

    def test_ldd_output(self):
        text = ("\tlinux-vdso.so.1 (0x00007ffd)\n"
                "\tlibSDL2-2.0.so.0 => /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 (0x00007f00)\n"
                "\tlibc.so.6 => /lib/x86_64-linux-gnu/libc.so.6 (0x00007f01)\n")
        self.assertEqual(package.sdl2_from_ldd(text), "/usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0")
        self.assertIsNone(package.sdl2_from_ldd("\tlibSDL2-2.0.so.0 => not found\n"))
        self.assertIsNone(package.sdl2_from_ldd("\tlibc.so.6 => /lib/libc.so.6 (0x1)\n"))

    def test_license_beside_cmake_install(self):
        with tempfile.TemporaryDirectory() as t:
            lib = os.path.join(t, "sdl2", "lib", "libSDL2-2.0.so.0")
            write(lib)
            lic = os.path.join(t, "sdl2", "share", "licenses", "SDL2", "LICENSE.txt")
            write(lic, b"zlib")
            self.assertEqual(os.path.normcase(package.find_license(lib, package.SDL2_LICENSE_CANDIDATES)), os.path.normcase(os.path.normpath(lic)))


class AppImageDir(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = self.tmp.name
        self.build = os.path.join(t, "build")
        write(os.path.join(self.build, "bin", "lhsync"), b"\x7fELF app")
        write(os.path.join(self.build, "bin", "lhsync-monado"), b"\x7fELF monado")
        write(os.path.join(self.build, "bin", "driver_lighthouse.so"), b"\x7fELF link")
        write(os.path.join(self.build, "hosts", "steamvr", "driver_lhsync.so"), b"\x7fELF driver")
        self.parts = os.path.join(t, "parts")
        for out in package.headset_outputs():
            write(os.path.join(self.parts, out))
        self.fonts = os.path.join(t, "fonts")
        self.font_pin = make_fonts(self.fonts)
        self.sdl2 = os.path.join(t, "sdl2", "libSDL2-2.0.so.0.3200.10")
        write(self.sdl2, make_elf("libm.so.6", "libdl.so.2", "libpthread.so.0", "libc.so.6"))
        self.sdl2_license = os.path.join(t, "sdl2", "LICENSE.txt")
        write(self.sdl2_license, b"zlib license")
        self.appdir = os.path.join(t, "AppDir")
        self.listing = os.path.join(t, "list", "files.txt")

    def tearDown(self):
        self.tmp.cleanup()

    def args(self):
        return ("appimage-dir", "--build-dir", self.build, "--headset-parts", self.parts, "--out", self.appdir,
                "--list-out", self.listing, "--no-source-check", "--fonts", self.fonts, "--font-pin", self.font_pin,
                "--sdl2", self.sdl2, "--sdl2-license", self.sdl2_license)

    def test_layout(self):
        code, out, err = run(*self.args())
        self.assertEqual(code, 0, err)
        files = package.files_under(self.appdir)
        for rel in ("AppRun", "lhsync.desktop", "lhsync.svg", "usr/share/lhsync/lhsync/bin/lib/libSDL2-2.0.so.0",
                    "usr/share/lhsync/lhsync/bin/lib/SDL2-LICENSE.txt", "usr/share/lhsync/lhsync.svg",
                    "usr/share/lhsync/VERSION", "usr/share/lhsync/third_party/plutovg/source/FTL.TXT",
                    "usr/share/lhsync/lhsync/driver.vrdrivermanifest",
                    "usr/share/lhsync/lhsync/bin/linux64/driver_lhsync.so",
                    "usr/share/lhsync/lhsync/bin/linux64/lhsync", "usr/share/lhsync/lhsync-monado",
                    "usr/share/lhsync/driver_lighthouse.so",
                    "usr/share/lhsync/fonts/LiberationSans-Regular.ttf",
                    "usr/share/lhsync/fonts/LiberationSans-Bold.ttf", "usr/share/lhsync/fonts/LICENSE"):
            self.assertIn(rel, files)
        self.assertFalse([f for f in files if f.startswith("usr/share/lhsync/fonts/") and "Mono" in f])
        lib = os.path.join(self.appdir, *package.APP_LIB.split("/"))
        self.assertEqual(sorted(n for n in os.listdir(lib)), ["SDL2-LICENSE.txt", "libSDL2-2.0.so.0"])
        with open(os.path.join(lib, "libSDL2-2.0.so.0"), "rb") as f, open(self.sdl2, "rb") as g:
            self.assertEqual(f.read(), g.read())
        with open(self.listing, encoding="utf-8") as f:
            self.assertEqual(f.read().splitlines(), files)
        code, out, err = run("check", "--appimage-list", self.listing)
        self.assertEqual(code, 0, out + err)
        code, out, err = run("check", "--appdir", self.appdir)
        self.assertEqual(code, 0, out + err)

    def test_refuses_missing_font(self):
        os.remove(os.path.join(self.fonts, "LiberationSans-Bold.ttf"))
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("font file LiberationSans-Bold.ttf: not in", err)
        self.assertFalse(os.path.exists(self.appdir))

    def test_refuses_changed_font(self):
        write(os.path.join(self.fonts, "LICENSE"), b"other")
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("LICENSE: SHA-256 %s" % hashlib.sha256(b"other").hexdigest(), err)

    def test_sdl2_compat_brings_sdl3(self):
        write(self.sdl2, make_elf("libdl.so.2", "libc.so.6", tail=b"libSDL3.so.0\0"))
        sdl3 = os.path.join(os.path.dirname(self.sdl2), "libSDL3.so.0")
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("SDL3: %s is sdl2-compat, and %s does not exist; give --sdl3 <file>" % (self.sdl2, sdl3), err)
        write(sdl3, make_elf("libm.so.6", "libc.so.6"))
        with mock.patch.object(package, "SDL3_LICENSE_CANDIDATES", (self.sdl2_license,)):
            code, out, err = run(*self.args())
        self.assertEqual(code, 0, err)
        lib = os.path.join(self.appdir, *package.APP_LIB.split("/"))
        self.assertEqual(sorted(os.listdir(lib)), ["SDL2-LICENSE.txt", "SDL3-LICENSE.txt", "libSDL2-2.0.so.0",
                                                   "libSDL3.so.0"])

    def test_refuses_sdl3_that_links_desktop_libraries(self):
        # The SDL3 of the Linux build image: sdl2-compat aborts the app on a PC without libdecor.
        write(self.sdl2, make_elf("libdl.so.2", "libc.so.6", tail=b"libSDL3.so.0\0"))
        image_sdl3 = os.path.join(os.path.dirname(self.sdl2), "libSDL3.so.0")
        write(image_sdl3, make_elf("libm.so.6", "libasound.so.2", "libX11.so.6", "libdecor-0.so.0", "libc.so.6"))
        built = os.path.join(self.tmp.name, "sdl3", "lib", "libSDL3.so.0")
        write(built, make_elf("libm.so.6", "libc.so.6"))
        write(os.path.join(self.tmp.name, "sdl3", "share", "licenses", "SDL3", "LICENSE.txt"), b"zlib license")
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("%s needs libasound.so.2, libX11.so.6, libdecor-0.so.0 and does not load" % image_sdl3, err)
        self.assertIn("installer/appimage/build-sdl3.sh", err)
        self.assertFalse(os.path.exists(self.appdir))
        code, out, err = run(*self.args(), "--sdl3", built)
        self.assertEqual(code, 0, err)
        lib = os.path.join(self.appdir, *package.APP_LIB.split("/"))
        with open(os.path.join(lib, "libSDL3.so.0"), "rb") as f, open(built, "rb") as g:
            self.assertEqual(f.read(), g.read())
        with open(os.path.join(lib, "SDL3-LICENSE.txt"), "rb") as f:
            self.assertEqual(f.read(), b"zlib license")

    def test_refuses_sdl2_that_links_desktop_libraries(self):
        write(self.sdl2, make_elf("libX11.so.6", "libc.so.6"))
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("%s needs libX11.so.6 and does not load" % self.sdl2, err)
        self.assertNotIn("build-sdl3.sh", err)

    def test_refuses_sdl2_that_is_no_elf_library(self):
        write(self.sdl2, b"not a library")
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("%s: not a 64-bit little-endian ELF file" % self.sdl2, err)

    def test_refuses_missing_sdl2(self):
        os.remove(self.sdl2)
        code, out, err = run(*self.args())
        self.assertEqual(code, 1)
        self.assertIn("SDL2: %s does not exist" % self.sdl2, err)

    def test_sdl2_from_ldd(self):
        args = [a for a in self.args()]
        i = args.index("--sdl2")
        del args[i:i + 2]
        ldd = mock.Mock(returncode=0, stdout="\tlibSDL2-2.0.so.0 => %s (0x1)\n" % self.sdl2, stderr="")
        with mock.patch.object(package.subprocess, "run", return_value=ldd) as m:
            code, out, err = run(*args)
        self.assertEqual(code, 0, err)
        self.assertEqual(m.call_args[0][0][0], "ldd")

    def test_sdl2_unresolved(self):
        args = [a for a in self.args()]
        i = args.index("--sdl2")
        del args[i:i + 2]
        ldd = mock.Mock(returncode=0, stdout="\tlibSDL2-2.0.so.0 => not found\n", stderr="")
        with mock.patch.object(package.subprocess, "run", return_value=ldd):
            code, out, err = run(*args)
        self.assertEqual(code, 1)
        self.assertIn("does not resolve libSDL2-2.0.so.0; give --sdl2 <file>", err)


class ReleaseFiles(unittest.TestCase):
    def test_names(self):
        names = package.release_files()
        for n in (package.SETUP_NAME, package.WINDOWS_ZIP, package.APPIMAGE_NAME):
            self.assertIn(n, names)
        for out in package.headset_outputs():
            self.assertIn(out, names)
        self.assertIn("LHSync-frame-installer.flatpak", names)
        self.assertIn("LHSync-frame-install.sh", names)


if __name__ == "__main__":
    unittest.main()

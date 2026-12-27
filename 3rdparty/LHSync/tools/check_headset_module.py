#!/usr/bin/env python3
"""Headset module check.

Copies tests/fixtures/headset_dummy/ to headsets/dummy/, configures and builds lhsync_replay in a new folder under
build/, and runs `lhsync_replay --list-headsets`. Passes when the output has a line for `dummy` and
`git status --porcelain` afterwards equals its output before the check. headsets/dummy/ and the build folder are
removed afterwards, also on failure.

Environment: LHSYNC_CMAKE_GENERATOR selects the CMake generator (default: CMake's default).
Exit code 0 on pass, 1 on failure.
"""

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURE = os.path.join(ROOT, "tests", "fixtures", "headset_dummy")
TARGET = os.path.join(ROOT, "headsets", "dummy")


def run(cmd, **kw):
    print("+ " + " ".join(cmd), flush=True)
    return subprocess.run(cmd, cwd=ROOT, **kw)


def git_status():
    r = subprocess.run(["git", "status", "--porcelain"], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("git status failed")
    return r.stdout


def find_replay(build):
    names = ("lhsync_replay.exe", "lhsync_replay")
    for sub in (os.path.join("bin", "Release"), "bin", os.path.join("tools", "replay", "Release"),
                os.path.join("tools", "replay")):
        for n in names:
            p = os.path.join(build, sub, n)
            if os.path.isfile(p):
                return p
    return None


def check(build):
    gen = os.environ.get("LHSYNC_CMAKE_GENERATOR")
    cfg = ["cmake", "-S", ROOT, "-B", build,
           "-DLHSYNC_BUILD_APP=OFF", "-DLHSYNC_BUILD_TESTS=OFF", "-DLHSYNC_BUILD_TOOLS=ON",
           "-DLHSYNC_BUILD_STEAMVR_HOST=OFF", "-DLHSYNC_BUILD_MONADO_HOST=OFF", "-DCMAKE_BUILD_TYPE=Release"]
    if gen:
        cfg += ["-G", gen]
    if run(cfg).returncode != 0:
        print("FAIL: configure")
        return False
    if run(["cmake", "--build", build, "--config", "Release", "--target", "lhsync_replay"]).returncode != 0:
        print("FAIL: build")
        return False
    exe = find_replay(build)
    if not exe:
        print("FAIL: lhsync_replay not found in the build folder")
        return False
    r = run([exe, "--list-headsets"], capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    if r.returncode != 0:
        print("FAIL: lhsync_replay --list-headsets exited with %d" % r.returncode)
        return False
    ids = [line.split(":", 1)[0] for line in r.stdout.splitlines()]
    if "dummy" not in ids:
        print("FAIL: dummy is not listed")
        return False
    return True


def main():
    if os.path.exists(TARGET):
        print("FAIL: headsets/dummy exists before the check")
        return 1
    before = git_status()
    os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
    build = tempfile.mkdtemp(prefix="headset-check-", dir=os.path.join(ROOT, "build"))
    ok = False
    try:
        shutil.copytree(FIXTURE, TARGET)
        ok = check(build)
    finally:
        shutil.rmtree(TARGET, ignore_errors=True)
        shutil.rmtree(build, ignore_errors=True)
    after = git_status()
    if after != before:
        print("FAIL: git status differs after the check")
        sys.stdout.write("before:\n" + before + "after:\n" + after)
        ok = False
    if os.path.exists(TARGET):
        print("FAIL: headsets/dummy was not removed")
        ok = False
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

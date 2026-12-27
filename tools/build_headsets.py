#!/usr/bin/env python3
"""Builds the device part of every headset module whose headsets/<id>/headset.json has a "build" key.

Usage:
  python tools/build_headsets.py                 build every device part
  python tools/build_headsets.py --only <id>     build the device part of headsets/<id>
  python tools/build_headsets.py --list          print id, toolchain and output of each device part

Per module: configures headsets/<id>/device with cmake/toolchains/<build.toolchain>.cmake into build/headsets/<id>,
builds it, and copies the file named by build.output to build/headsets/out/.

Generator: Ninja when `ninja` is on PATH or the Python module `ninja` is installed; on Windows otherwise MinGW
Makefiles with the make.exe of the Android NDK; otherwise Unix Makefiles. --generator overrides it.
Zig caches go to build/headsets/zig-cache unless ZIG_GLOBAL_CACHE_DIR is set.
Exit code 0 when every build succeeds, 1 otherwise, 2 on a usage error.
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def modules():
    """(id, manifest) of every headsets/<id>/headset.json with a "build" key, sorted by id."""
    out = []
    for path in sorted(glob.glob(os.path.join(ROOT, "headsets", "*", "headset.json"))):
        with open(path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        if "build" in manifest:
            out.append((os.path.basename(os.path.dirname(path)), manifest))
    return out


def android_ndk():
    for var in ("ANDROID_NDK_HOME", "ANDROID_NDK_ROOT"):
        if os.environ.get(var):
            return os.environ[var]
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not sdk:
        if os.name == "nt":
            sdk = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk")
        else:
            sdk = os.path.join(os.path.expanduser("~"), "Android", "Sdk")
    found = [d for d in glob.glob(os.path.join(sdk, "ndk", "*"))
             if os.path.isfile(os.path.join(d, "build", "cmake", "android.toolchain.cmake"))]
    return sorted(found)[-1] if found else ""


def generator(requested):
    """(generator name, make program or None)."""
    if requested:
        return requested, None
    ninja = shutil.which("ninja")
    if ninja:
        return "Ninja", ninja
    try:
        import ninja as ninja_module  # noqa: PLC0415
        exe = os.path.join(ninja_module.BIN_DIR, "ninja.exe" if os.name == "nt" else "ninja")
        if os.path.isfile(exe):
            return "Ninja", exe
    except ImportError:
        pass
    if os.name == "nt":
        ndk = android_ndk()
        make = os.path.join(ndk, "prebuilt", "windows-x86_64", "bin", "make.exe") if ndk else ""
        if make and os.path.isfile(make):
            return "MinGW Makefiles", make
        sys.exit("build_headsets: no Ninja and no Android NDK make.exe found")
    return "Unix Makefiles", None


def run(cmd, env):
    print("+ " + " ".join('"%s"' % c if " " in c else c for c in cmd), flush=True)
    return subprocess.run(cmd, env=env).returncode


def build(mid, manifest, out_root, gen, make, env):
    spec = manifest["build"]
    src = os.path.join(ROOT, "headsets", mid, "device")
    toolchain = os.path.join(ROOT, "cmake", "toolchains", spec["toolchain"] + ".cmake")
    bdir = os.path.join(out_root, mid)
    if not os.path.isfile(os.path.join(src, "CMakeLists.txt")):
        print(f"build_headsets: {mid}: headsets/{mid}/device/CMakeLists.txt is missing")
        return False
    if not os.path.isfile(toolchain):
        print(f"build_headsets: {mid}: cmake/toolchains/{spec['toolchain']}.cmake is missing")
        return False
    cfg = ["cmake", "-S", src, "-B", bdir, "-G", gen, f"-DCMAKE_TOOLCHAIN_FILE={toolchain}",
           "-DCMAKE_BUILD_TYPE=Release", f"-DPython3_EXECUTABLE={sys.executable}"]
    if make:
        cfg.append(f"-DCMAKE_MAKE_PROGRAM={make}")
    if run(cfg, env) != 0:
        print(f"build_headsets: {mid}: configure failed")
        return False
    if run(["cmake", "--build", bdir, "--config", "Release", "--parallel"], env) != 0:
        print(f"build_headsets: {mid}: build failed")
        return False
    produced = os.path.join(bdir, spec["output"])
    if not os.path.isfile(produced):
        print(f"build_headsets: {mid}: {spec['output']} was not produced")
        return False
    dest_dir = os.path.join(out_root, "out")
    os.makedirs(dest_dir, exist_ok=True)
    shutil.copyfile(produced, os.path.join(dest_dir, spec["output"]))
    print(f"build_headsets: {mid}: {os.path.join(dest_dir, spec['output'])} ({os.path.getsize(produced)} bytes)")
    return True


def main(argv):
    p = argparse.ArgumentParser(description="Builds the headset device parts.")
    p.add_argument("--only", metavar="ID", help="build only headsets/<ID>")
    p.add_argument("--list", action="store_true", help="list the device parts and exit")
    p.add_argument("--generator", help="CMake generator")
    p.add_argument("--build-dir", default=os.path.join(ROOT, "build", "headsets"), help="build root")
    a = p.parse_args(argv[1:])

    mods = modules()
    if a.list:
        for mid, m in mods:
            print(f"{mid}\t{m['build']['toolchain']}\t{m['build']['output']}")
        return 0
    if a.only:
        mods = [(mid, m) for mid, m in mods if mid == a.only]
        if not mods:
            sys.stderr.write(f"build_headsets: no headsets/{a.only}/headset.json with a build key\n")
            return 2

    out_root = os.path.abspath(a.build_dir)
    env = dict(os.environ)
    env.setdefault("ZIG_GLOBAL_CACHE_DIR", os.path.join(out_root, "zig-cache"))
    env.setdefault("ZIG_LOCAL_CACHE_DIR", os.path.join(out_root, "zig-cache"))
    gen, make = generator(a.generator)
    failed = [mid for mid, m in mods if not build(mid, m, out_root, gen, make, env)]
    if failed:
        print("build_headsets: failed: " + ", ".join(failed))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

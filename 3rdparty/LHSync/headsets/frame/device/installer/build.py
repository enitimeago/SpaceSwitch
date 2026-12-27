#!/usr/bin/env python3
"""Builds the Steam Frame's on-headset installer: LHSync-frame-installer.flatpak

  lhsync_installer.py                       the GTK window; runs the headset part's install.sh / uninstall.sh on the host
  io.github.LHSync.LHSync.Installer.*     Flatpak manifest, desktop entry, metainfo, icon

Usage: python headsets/frame/device/installer/build.py [--out <dir>]   (default: build/headsets/out)
Requires Linux with flatpak, flatpak-builder (on PATH, or the org.flatpak.Builder Flatpak) and the GNOME 50 SDK:
  flatpak install --user flathub org.flatpak.Builder org.gnome.Sdk//50
Builds for the machine's architecture: aarch64 for the Steam Frame. The bundle takes its GNOME runtime from Flathub.
"""
import argparse
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(HERE))))
APP_ID = "io.github.LHSync.LHSync.Installer"
BUNDLE_NAME = "LHSync-frame-installer.flatpak"


def builder():
    if shutil.which("flatpak-builder"):
        return ["flatpak-builder"]
    if subprocess.run(["flatpak", "info", "org.flatpak.Builder"], capture_output=True).returncode == 0:
        return ["flatpak", "run", "org.flatpak.Builder"]
    sys.exit("flatpak-builder not found: flatpak install --user flathub org.flatpak.Builder org.gnome.Sdk//50")


def main(argv):
    p = argparse.ArgumentParser(description="Builds LHSync-frame-installer.flatpak.")
    p.add_argument("--out", default=os.path.join(ROOT, "build", "headsets", "out"))
    a = p.parse_args(argv[1:])
    if not shutil.which("flatpak"):
        sys.exit("flatpak not found: the installer builds on Linux")
    work = os.path.join(ROOT, "build", "headsets", "frame-installer")
    os.makedirs(a.out, exist_ok=True)
    repo = os.path.join(work, "repo")
    bundle = os.path.join(a.out, BUNDLE_NAME)
    subprocess.run([*builder(), "--force-clean", f"--state-dir={os.path.join(work, 'state')}", f"--repo={repo}",
                    os.path.join(work, "app"), os.path.join(HERE, f"{APP_ID}.yml")], check=True)
    subprocess.run(["flatpak", "build-bundle", "--runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo",
                    repo, bundle, APP_ID], check=True)
    print(f"built {bundle} ({os.path.getsize(bundle)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

"""Fails when an upstream SpaceSync identifier shows up outside include/shared/Brand.h.

SpaceSwitch must never share a driver name, app key, pipe, registry key, file or kernel object
name with upstream SpaceSync, or installing one would break or overwrite the other. Code ported
from upstream brings SpaceSync's names, so run this after every port (docs/upstream-porting.md):

    python tests/brand_check.py

Code that needs such a name takes it from Brand.h (BRAND_* for ours, UPSTREAM_* for upstream's).
Prose (README, NOTICE, docs, comments) and the "SpaceSync" alignment method name are fine.
"""
import json
import re
import subprocess
import sys

FORBIDDEN = [
    (r"Shinyflvres\.SpaceSync", "upstream app key: use BRAND_APP_KEY / BRAND_NOTIFY_KEY"),
    (r"SpaceSyncCom", "upstream IPC pipe: use BRAND_PIPE_NAME"),
    (r'"name"\s*:\s*"spacesync"', "upstream driver name in a driver manifest"),
    (r'"driver_spacesync"', "upstream driver settings section"),
    (r"driver_spacesync\.dll", "upstream driver DLL: use UPSTREAM_DRIVER_DLL_W"),
    (r"Software\\{1,2}SpaceSync\b", "upstream registry key: use BRAND_SETTINGS_KEY / BRAND_USER_KEY / UPSTREAM_SETTINGS_KEY"),
    (r"spacesync_\w+\.(?:log|txt)", "upstream driver file: use BRAND_DRIVER_LOG / BRAND_LOCK_FILE / BRAND_UNIVERSE_LOG"),
    (r'"SpaceSync[A-Z]\w*"', "upstream kernel object name: use BRAND_OBJECT_PREFIX"),
    (r"SpaceSync(?:_Installer)?\.exe", "upstream executable: SpaceSwitch.exe / EXE_NAME"),
    (r'\\\\SpaceSync"', "upstream %LOCALAPPDATA% folder: use BRAND_APPDATA_DIR"),
]

# (path, pattern) pairs that legitimately name upstream.
ALLOWED = {
    ("include/shared/Brand.h", None),
    ("tests/brand_check.py", None),
    # Removes stale upstream DLLs from the staging folder.
    ("build.bat", r"driver_spacesync\.dll"),
    ("build-bazel.bat", r"driver_spacesync\.dll"),
    # The DLL-watch test's fixture is named like upstream's driver on purpose (checked against Brand.h below,
    # as CMake's OUTPUT_NAME is).
    ("BUILD.bazel", r"driver_spacesync\.dll"),
}

SKIP_PREFIXES = ("3rdparty/", "docs/")
SKIP_SUFFIXES = (".md", ".png", ".ico", ".wav", ".dll", ".log", ".txt")


def allowed(path, pattern):
    return (path, None) in ALLOWED or (path, pattern) in ALLOWED


def read(path):
    return open(path, encoding="utf-8").read()


def brand_defines():
    """Brand.h's string macros, with C escapes undone."""
    found = {}
    for name, value in re.findall(r'#define (\w+) L?"((?:[^"\\]|\\.)*)"', read("include/shared/Brand.h")):
        found[name] = re.sub(r"\\(.)", r"\1", value)
    return found


def consistency_problems():
    """Packaging files must agree with Brand.h: a typo in one of them passes the forbidden list."""
    b = brand_defines()
    problems = []

    def expect(what, actual, wanted):
        if actual != wanted:
            problems.append(f"{what}: {actual!r}, expected {wanted!r}")

    def find(path, pattern):
        m = re.search(pattern, read(path))
        return m.group(1) if m else None

    exe = b["BRAND_NAME"] + ".exe"
    manifest = json.loads(read("resources/manifest.vrmanifest"))["applications"][0]
    expect("manifest.vrmanifest app_key", manifest["app_key"], b["BRAND_APP_KEY"])
    expect("manifest.vrmanifest binary_path_windows", manifest["binary_path_windows"], exe)
    expect("manifest.vrmanifest name", manifest["strings"]["en_us"]["name"], b["BRAND_NAME"])

    driver = json.loads(read("dev-resources/driver/driver.vrdrivermanifest"))["name"]
    dll = f"driver_{driver}.dll"
    expect("vrsettings driver section", ("driver_" + driver) in json.loads(read("dev-resources/driver/resources/settings/default.vrsettings")), True)

    expect("CMake overlay OUTPUT_NAME", find("CMakeLists.txt", r"set_target_properties\(SpaceSync PROPERTIES[^)]*OUTPUT_NAME (\w+)"), b["BRAND_NAME"])
    expect("CMake driver OUTPUT_NAME", find("CMakeLists.txt", r"set_target_properties\(driver_spacesync PROPERTIES[^)]*OUTPUT_NAME (\w+)"), f"driver_{driver}")
    expect("CMake upstream fixture OUTPUT_NAME", (find("CMakeLists.txt", r"set_target_properties\(qlhs_upstream_fixture PROPERTIES[^)]*OUTPUT_NAME (\w+)") or "") + ".dll", b["UPSTREAM_DRIVER_DLL"])

    nsi = "dev-resources/installer.nsi"
    expect("installer APP_NAME", find(nsi, r'!define APP_NAME "([^"]+)"'), b["BRAND_NAME"])
    expect("installer EXE_NAME", find(nsi, r'!define EXE_NAME "([^"]+)"'), exe)
    expect("installer driver DLL", find(nsi, r'File "\$\{DRIVER_DIR\}\\bin\\win64\\(driver_\w+\.dll)"'), dll)
    expect("installer UPSTREAM_APP_NAME registry key", "Software\\" + (find(nsi, r'!define UPSTREAM_APP_NAME "([^"]+)"') or ""), b["UPSTREAM_SETTINGS_KEY"])

    # Attribution must name the upstream projects, which a blanket rename would turn into SpaceSwitch.
    expect("UI credit line attributes SpaceSync", "a fork of SpaceSync by Shinyflvres" in read("src/overlay/UserInterface.cpp"), True)

    bazel = read("BUILD.bazel")
    expect("Bazel overlay target", f'name = "{b["BRAND_NAME"]}"' in bazel, True)
    expect("Bazel driver target", f'name = "{dll}"' in bazel, True)
    expect("Bazel upstream fixture", f'"{b["UPSTREAM_DRIVER_DLL"]}"' in bazel, True)

    for script in ("build.bat", "build-bazel.bat"):
        bat = read(script)
        for name in (exe, dll, b["BRAND_NAME"] + "_Installer.exe"):
            expect(f"{script} mentions {name}", name in bat, True)
    return problems


def main():
    files = subprocess.run(["git", "ls-files"], capture_output=True, text=True, check=True).stdout.split("\n")
    problems = []
    for path in files:
        if not path or path.startswith(SKIP_PREFIXES) or path.endswith(SKIP_SUFFIXES):
            continue
        try:
            text = open(path, encoding="utf-8").read()
        except (UnicodeDecodeError, FileNotFoundError, IsADirectoryError):
            continue
        for number, line in enumerate(text.split("\n"), 1):
            for pattern, why in FORBIDDEN:
                if re.search(pattern, line) and not allowed(path, pattern):
                    problems.append(f"{path}:{number}: {why}\n    {line.strip()[:160]}")
    if problems:
        print("Upstream SpaceSync identifiers found:\n" + "\n".join(problems))
    mismatches = consistency_problems()
    if mismatches:
        print("Packaging files disagree with include/shared/Brand.h:\n" + "\n".join(mismatches))
    if problems or mismatches:
        return 1
    print("brand check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())

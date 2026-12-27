"""Compiles tests/tools/vrpath_test.iss (installer/vrpath.iss and its cases) with Inno Setup and runs it.

ISCC.exe: the environment variable LHSYNC_ISCC, else build/packaging/inno/ISCC.exe. The test is skipped on a system
other than Windows and when ISCC.exe is absent. The test setup reads and writes files in its own temporary folder
only and installs nothing.
"""

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ISCC = os.environ.get("LHSYNC_ISCC") or os.path.join(ROOT, "build", "packaging", "inno", "ISCC.exe")


@unittest.skipUnless(sys.platform == "win32" and os.path.isfile(ISCC), "Windows with ISCC.exe")
class VrPathScript(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as t:
            result = os.path.join(t, "result.txt")
            r = subprocess.run([ISCC, "/Q", "/DOutFile=" + result, "/DOutputDir=" + t,
                                os.path.join(ROOT, "tests", "tools", "vrpath_test.iss")],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            subprocess.run([os.path.join(t, "vrpath_test.exe"), "/VERYSILENT", "/SUPPRESSMSGBOXES"], timeout=120)
            with open(result, "r", encoding="utf-8", errors="replace") as f:
                lines = f.read().splitlines()
            self.assertGreaterEqual(len(lines), 13)
            failed = [line for line in lines if not line.startswith("PASS ")]
            self.assertEqual(failed, [])


if __name__ == "__main__":
    unittest.main()

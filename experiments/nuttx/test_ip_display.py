import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class IPDisplayTests(unittest.TestCase):
    def test_actual_worker_handles_acquisition_renewal_and_failure(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-ip-display-") as directory:
            executable = Path(directory) / "test"
            command = [
                os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                "-Werror", "-fsanitize=address,undefined", "-g",
                "-I", str(root), "-I", str(root / "tests/storage/include"),
                "-I", str(root / "tests/include"),
                str(root / "test_ip_display.c"), "-o", str(executable),
            ]
            subprocess.run(command, check=True)
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

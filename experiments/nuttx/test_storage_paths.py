import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class StorageAndCompletionTests(unittest.TestCase):
    def compile_run(self, name, sources):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-path-") as directory:
            executable = Path(directory) / name
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE",
                 "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-g",
                 "-fsanitize=address,undefined",
                 "-I", str(root), "-I", str(root / "tests/include"),
                 *(str(root / source) for source in sources),
                 "-o", str(executable)], check=True,
            )
            result = subprocess.run([str(executable)], cwd=directory,
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_journal_crash_consistency_and_preservation(self):
        self.compile_run("journal", ["board/src/wifi_storage.c",
                                     "test_wifi_storage.c"])

    def test_filesystem_argument_completion(self):
        self.compile_run("paths", ["test_paths.c"])

    def test_commands_and_flash_adapter(self):
        self.compile_run("commands", ["board/src/wifi_storage.c",
                                      "apps/wifi_errors.c",
                                      "test_wifi_commands.c"])


if __name__ == "__main__":
    unittest.main()

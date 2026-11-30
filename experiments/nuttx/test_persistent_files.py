import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class PersistentFilesTests(unittest.TestCase):
    def test_real_qspi_transport_rejects_outside_access_and_times_out(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-data-qspi-") as directory:
            executable = Path(directory) / "test"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                 "-Werror", "-fsanitize=address,undefined", "-g",
                 "-I", str(root), "-I", str(root / "tests/storage/include"),
                 str(root / "test_data_qspi.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def run_core(self, littlefs=False):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-data-nor-") as directory:
            executable = Path(directory) / "test"
            command = [os.environ.get("CC", "cc"), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-g", "-I", str(root),
                       str(root / "board/src/data_nor.c"),
                       str(root / "test_data_nor.c")]
            if littlefs:
                source = Path(os.environ["NUTTX_SOURCE_TESTS"]) / "fs/littlefs/littlefs"
                command += ["-DTEST_LITTLEFS", "-Wno-sign-compare",
                            "-I", str(root / "tests/storage/include"),
                            "-I", str(source), str(source / "lfs.c"),
                            str(source / "lfs_util.c")]
            subprocess.run(command + ["-o", str(executable)], check=True)
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_owned_region_failure_paths_and_interrupted_initialization(self):
        self.run_core()

    @unittest.skipUnless(os.environ.get("NUTTX_SOURCE_TESTS"),
                         "set NUTTX_SOURCE_TESTS to prepared source")
    def test_real_littlefs_file_survives_reinitialization_and_remount(self):
        self.run_core(littlefs=True)

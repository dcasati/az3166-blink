"""Exercise the actual once-per-boot executor with bounded host adapters."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent


class AfterbootTests(unittest.TestCase):
    def test_boot_script_lifecycle(self):
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            include = temp / "include"
            (include / "arch/board").mkdir(parents=True)
            (include / "nuttx").mkdir()
            (include / "nuttx/config.h").write_text("")
            for name in ("afterboot.h", "wifi_boot.h", "wifi_storage.h"):
                (include / "arch/board" / name).write_bytes(
                    (ROOT / "board/include" / name).read_bytes())
            (include / "sched.h").write_text(
                "#include_next <sched.h>\n"
                "int task_create(const char *, int, int, "
                "int (*)(int, char **), char **);\n")
            binary = temp / "test-afterboot"
            subprocess.run([
                os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                "-Werror", "-fsanitize=address,undefined",
                "-I" + str(include), "-I" + str(ROOT),
                str(ROOT / "test_afterboot.c"), "-o", str(binary)], check=True)
            subprocess.run([str(binary), str(temp)], check=True)

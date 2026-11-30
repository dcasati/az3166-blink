import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class CronRegressionTests(unittest.TestCase):
    def test_scheduler_rules_and_invalid_entries(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az3166-cron-test-") as directory:
            executable = Path(directory) / "cron-test"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                 "-Werror", "-fsanitize=address,undefined", "-g",
                 str(root / "apps/cron_schedule.c"), str(root / "test_cron.c"),
                 "-o", str(executable)], check=True,
            )
            subprocess.run([str(executable)], check=True)

    def test_table_installation_and_daemon_execution(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az3166-crontab-test-") as directory:
            path = Path(directory)
            executable = path / "crontab-test"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-g", "-pthread",
                 "-Dclock_gettime=cron_test_clock_gettime",
                 "-Dsleep=cron_test_sleep",
                 "-I", str(root / "tests/include"),
                 f'-DCRON_PATH="{path / "table"}"',
                 str(root / "apps/cron_schedule.c"),
                 str(root / "apps/cron_runtime.c"),
                 str(root / "test_cron_runtime.c"), "-o", str(executable)],
                check=True,
            )
            subprocess.run([str(executable), str(path / "input")], check=True,
                           timeout=10)

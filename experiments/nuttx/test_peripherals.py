import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class PeripheralTests(unittest.TestCase):
    def test_adapter_ownership_routing_and_recovery(self):
        source = os.environ.get("NUTTX_SOURCE_TESTS")
        if not source:
            self.skipTest("NUTTX_SOURCE_TESTS is required for the pinned font")
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-adapter-", dir=root) as directory:
            executable = Path(directory) / "adapter"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", "-g",
                 "-fsanitize=address,undefined",
                 "-I", str(root / "tests/peripherals/include"),
                 "-I", str(root / "tests/include"),
                 "-I", str(Path(source) / "libs/libnx/nxfonts"),
                 str(root / "board/src/peripheral_driver.c"),
                 str(root / "board/src/font7x13.c"),
                 str(root / "test_peripheral_adapter.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_command_validation_and_error_output(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-board-", dir=root) as directory:
            executable = Path(directory) / "board-command"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-Wall", "-Wextra", "-Werror", "-g",
                 "-fsanitize=address,undefined",
                 "-I", str(root / "tests/include"),
                 str(root / "test_board_command.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("HTS221 temperature_mC=-1234 humidity_milli_pct=1000\n",
                          result.stdout)
            self.assertIn("LPS22HB pressure_mPa=-1234 temperature_mC=1000\n",
                          result.stdout)
            self.assertIn("LSM6DSL accel_ug=-1234,1000,2000 "
                          "gyro_udps=3000,4000,5000\n", result.stdout)
            self.assertIn("LIS2MDL magnetic_nT=-1234,1000,2000\n", result.stdout)
            # Mock reading[0]=-1234 (nonzero) and reading[1]=1000 are pressed.
            self.assertIn("A=pressed B=pressed\n", result.stdout)
            self.assertIn("EXPECTED_ERROR_BEGIN\nEXPECTED_ERROR_END\n",
                          result.stdout)
            self.assertIn("board: Input/output error", result.stderr)

    def test_driver_bounds_conversions_and_bus_failures(self):
        source = os.environ.get("NUTTX_SOURCE_TESTS")
        if not source:
            self.skipTest("NUTTX_SOURCE_TESTS is required for the pinned font")
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-peripherals-", dir=root) as directory:
            executable = Path(directory) / "peripherals"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-Wall", "-Wextra", "-Werror", "-g",
                 "-fsanitize=address,undefined",
                 "-I", str(root / "tests/include"),
                 "-I", str(Path(source) / "libs/libnx/nxfonts"),
                 str(root / "board/src/peripheral_driver.c"),
                 str(root / "board/src/font7x13.c"),
                 str(root / "test_peripherals.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_envdisplay_format_retry_and_arguments(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-env-", dir=root) as directory:
            executable = Path(directory) / "envdisplay"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE",
                 "-Wall", "-Wextra", "-Werror", "-g",
                 "-fsanitize=address,undefined",
                 "-I", str(root / "tests/include"),
                 str(root / "test_envdisplay.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("envdisplay tests passed", result.stdout)


if __name__ == "__main__":
    unittest.main()

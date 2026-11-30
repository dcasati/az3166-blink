import errno
import os
from pathlib import Path
import pty
import select
import subprocess
import tempfile
import termios
import unittest


class SecretInputTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = Path(__file__).resolve().parent
        cls.directory = tempfile.TemporaryDirectory(prefix="az3166-secret-test-")
        cls.executable = Path(cls.directory.name) / "secret-test"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
             "-Werror", "-fsanitize=address,undefined", "-g",
             "-I", str(root / "tests/include"),
             str(root / "apps/secure_input.c"), str(root / "test_secure_input.c"),
             "-o", str(cls.executable)], check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def terminal_input(self, data, hangup=False):
        master, slave = pty.openpty()
        process = None
        try:
            settings = termios.tcgetattr(slave)
            settings[6][termios.VMIN] = 0
            settings[6][termios.VTIME] = 0
            termios.tcsetattr(slave, termios.TCSANOW, settings)
            settings = termios.tcgetattr(slave)
            process = subprocess.Popen(
                [str(self.executable)], stdin=slave, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            ready, _, _ = select.select([process.stdout], [], [], 5)
            self.assertTrue(ready, "secret prompt timed out")
            self.assertEqual(os.read(process.stdout.fileno(), 8), b"SECRET> ")
            hidden = termios.tcgetattr(slave)
            self.assertFalse(hidden[3] & (termios.ECHO | termios.ECHONL))
            if hangup:
                os.close(master)
                master = None
            else:
                os.write(master, data)
            output, errors = process.communicate(timeout=5)
            self.assertEqual(process.returncode, 0, errors.decode())
            self.assertEqual(errors, b"")
            if not hangup:
                self.assertIn(b"RESTORED 1", output)
                self.assertEqual(termios.tcgetattr(slave), settings)
            return output
        finally:
            if process is not None and process.poll() is None:
                process.kill()
                process.communicate()
            if master is not None:
                os.close(master)
            os.close(slave)

    def test_bounded_input_backspace_and_terminal_restoration(self):
        for data, expected in ((b"1234567\n", b"3132333435363700"),
                               (b"abc\x7fd\n", b"6162640000000000")):
            with self.subTest(data=data):
                self.assertIn(b"RESULT 0 " + expected, self.terminal_input(data))

    def test_overflow_and_cancel_clear_the_buffer(self):
        for data, code in ((b"12345678\n", errno.E2BIG),
                           (b"abc\x03", errno.EINVAL)):
            with self.subTest(data=data):
                self.assertIn(
                    f"RESULT {-code} 0000000000000000".encode(),
                    self.terminal_input(data),
                )

    def test_terminal_hangup_clears_the_buffer(self):
        self.assertRegex(
            self.terminal_input(b"", hangup=True),
            rb"RESULT -[1-9][0-9]* 0000000000000000",
        )

    def test_non_terminal_fails_closed(self):
        result = subprocess.run(
            [str(self.executable)], input=b"unused\n", capture_output=True,
            check=True, timeout=5,
        )
        self.assertIn(
            f"RESULT {-errno.ENOTTY} 0000000000000000".encode(), result.stdout,
        )
        self.assertNotIn(b"SECRET> ", result.stdout)

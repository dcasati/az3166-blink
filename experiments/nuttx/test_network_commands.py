import os
from pathlib import Path
import pty
import select
import signal
import socket
import subprocess
import tempfile
import termios
import threading
import time
import unittest


class WifiBootTests(unittest.TestCase):
    def test_ordering_failures_and_secret_wiping(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-wifi-boot-") as directory:
            executable = Path(directory) / "test"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-g",
                 "-I", str(root / "tests/include"),
                 str(root / "apps/wifi_boot_connect.c"),
                 str(root / "board/src/wifi_storage.c"),
                 str(root / "test_wifi_boot.c"), "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_real_boot_adapter_failures_and_lifecycle(self):
        root = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory(prefix="az-wifi-adapter-") as directory:
            executable = Path(directory) / "test"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11",
                 "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-g", "-I", str(root),
                 "-I", str(root / "tests/network/include"),
                 "-I", str(root / "tests/include"),
                 str(root / "apps/wifi_boot_connect.c"),
                 str(root / "apps/wifi_errors.c"),
                 str(root / "board/src/wifi_storage.c"),
                 str(root / "test_wifi_boot_adapter.c"),
                 "-o", str(executable)], check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn("private-test-passphrase", result.stdout + result.stderr)


@unittest.skipUnless(os.environ.get("NUTTX_SOURCE_TESTS"),
                     "set NUTTX_SOURCE_TESTS to the prepared NuttX source")
class TelnetClientTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = Path(__file__).resolve().parent
        apps = Path(os.environ["NUTTX_SOURCE_TESTS"]).parent / "apps"
        cls.directory = tempfile.TemporaryDirectory(prefix="az-telnet-")
        cls.executable = Path(cls.directory.name) / "telnet"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE",
             "-D_POSIX_C_SOURCE=200809L", "-DFAR=",
             "-Dprintf_like(a,b)=__attribute__((format(printf,a,b)))",
             "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
             "-Wno-sign-compare", "-fsanitize=address,undefined",
             "-g", "-I", str(root / "tests/include"),
             "-I", str(apps / "include"), str(root / "apps/telnet_main.c"),
             str(apps / "netutils/telnetc/telnetc.c"),
             "-o", str(cls.executable)], check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def session(self, stop, malformed=False, hangup=False):
        master, slave = pty.openpty()
        original = termios.tcgetattr(slave)
        received = bytearray()
        server_errors = []
        finished = threading.Event()
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(5)
            port = listener.getsockname()[1]

            def serve():
                try:
                    with listener.accept()[0] as connection:
                        connection.settimeout(0.2)
                        connection.sendall(b"ASCII_BBS_READY\r\n")
                        if hangup:
                            return
                        if malformed:
                            connection.sendall(b"\xff\xfa\x18" + b"x" * 513)
                        else:
                            connection.sendall(
                                b"\xff\xfd\x18\xff\xfa\x18\x01\xff\xf0")
                        deadline = time.monotonic() + 5
                        while time.monotonic() < deadline and not finished.is_set():
                            try:
                                data = connection.recv(4096)
                            except socket.timeout:
                                continue
                            if not data:
                                break
                            received.extend(data)
                except OSError as error:
                    if not finished.is_set():
                        server_errors.append(error)

            thread = threading.Thread(target=serve)
            thread.start()
            process = subprocess.Popen(
                [str(self.executable), "localhost", str(port)], stdin=slave,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            )
            try:
                output = bytearray()
                deadline = time.monotonic() + 5
                while b"ASCII_BBS_READY" not in output and time.monotonic() < deadline:
                    ready, _, _ = select.select([process.stdout], [], [], 0.1)
                    if ready:
                        data = os.read(process.stdout.fileno(), 4096)
                        if not data:
                            break
                        output.extend(data)
                self.assertIn(b"ASCII_BBS_READY", output)
                if stop == "escape":
                    os.write(master, b"hello\r\xff")
                    deadline = time.monotonic() + 2
                    while b"hello\r\n\xff\xff" not in received and time.monotonic() < deadline:
                        time.sleep(0.02)
                    os.write(master, b"\x1d")
                elif stop == "interrupt":
                    process.send_signal(signal.SIGINT)
                tail, errors = process.communicate(timeout=5)
                output.extend(tail)
                restored = termios.tcgetattr(slave)
                # macOS marks pending input for reprocessing after tcsetattr.
                pending = getattr(termios, "PENDIN", 0)
                restored[3] &= ~pending
                original[3] &= ~pending
                self.assertEqual(restored, original)
                self.assertEqual(process.returncode, 1 if malformed else 0,
                                 errors + bytes(output))
                if malformed:
                    self.assertIn(b"telnet: failed", errors)
                else:
                    self.assertEqual(errors, b"")
                return bytes(received), bytes(output)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.communicate()
                finished.set()
                thread.join(timeout=2)
                os.close(master)
                os.close(slave)
                self.assertFalse(thread.is_alive())
                self.assertEqual(server_errors, [])

    def test_hostname_negotiation_crlf_and_escape_restore_terminal(self):
        received, output = self.session("escape")
        self.assertIn(b"hello\r\n\xff\xff", received)
        self.assertIn(b"\xff\xfa\x18\x00vt100\xff\xf0", received)
        self.assertIn(b"Telnet disconnected", output)

    def test_ctrl_c_and_remote_disconnect_restore_terminal(self):
        self.session("interrupt")
        self.session(None, hangup=True)

    def test_oversized_subnegotiation_fails_closed(self):
        self.session(None, malformed=True)

    def test_invalid_ports_and_nonterminal_input_do_not_connect(self):
        for port in ("0", "65536", "abc", "-1", "23garbage"):
            result = subprocess.run(
                [str(self.executable), "127.0.0.1", port], input=b"",
                capture_output=True, timeout=5,
            )
            self.assertEqual(result.returncode, 1)
            self.assertIn(b"port must be", result.stderr)
        result = subprocess.run(
            [str(self.executable), "127.0.0.1"], input=b"",
            capture_output=True, timeout=5,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"telnet: failed", result.stderr)

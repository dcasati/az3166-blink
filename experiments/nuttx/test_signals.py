"""Integration checks against a separately built, pinned NuttX simulator."""
import os
import pty
import re
import select
import subprocess
import time
import unittest


@unittest.skipUnless(os.environ.get("NUTTX_SIGNAL_SIM"),
                     "set NUTTX_SIGNAL_SIM to the NuttX simulator executable")
class SimulatorTestCase(unittest.TestCase):
    def setUp(self):
        self.master, slave = pty.openpty()
        try:
            self.process = subprocess.Popen(
                [os.environ["NUTTX_SIGNAL_SIM"]], stdin=slave,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            )
        finally:
            os.close(slave)
        self.addCleanup(self.close_simulator)
        self.expect_prompt()

    def close_simulator(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait(timeout=5)
        self.process.stdout.close()
        os.close(self.master)

    def expect_prompt(self, timeout=5, prompt=rb"(?:^|\n)nsh> $"):
        output = bytearray()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            ready, _, _ = select.select(
                [self.process.stdout], [], [], max(0, deadline - time.monotonic()))
            if not ready:
                break
            data = os.read(self.process.stdout.fileno(), 4096)
            if not data:
                break
            output.extend(data)
            plain = re.sub(rb"\x1b\[[0-9;]*[A-Za-z]", b"", output)
            if re.search(prompt, plain):
                return bytes(output)
        self.fail(f"NuttX prompt timed out: {bytes(output)!r}")

    def command(self, command):
        os.write(self.master, command.encode() + b"\n")
        return self.expect_prompt()


class SignalIntegrationTests(SimulatorTestCase):
    def test_sigkill_removes_background_task_and_preserves_shell(self):
        output = self.command("signal_probe &")
        match = re.search(rb"\[(\d+):\d+\]", output)
        self.assertIsNotNone(match, output)
        pid = match[1].decode()
        output = self.command(f"kill -9 {pid}")
        self.assertNotIn(b"failed", output)
        output = self.command("ps")
        self.assertNotRegex(output, rb"(?:^|\n)\s*" + pid.encode() + rb"\s")
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))

    def interrupt_foreground(self, command):
        os.write(self.master, command + b"\n")
        time.sleep(0.25)
        ready, _, _ = select.select([self.process.stdout], [], [], 1)
        self.assertTrue(ready, "foreground command was not echoed")
        output = os.read(self.process.stdout.fileno(), 4096)
        self.assertNotIn(b"nsh> ", output,
                         "foreground command returned before Ctrl+C")
        self.assertIsNone(self.process.poll())
        os.write(self.master, b"\x03")
        self.expect_prompt(timeout=3)
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))

    def test_serial_ctrl_c_terminates_foreground_child_not_shell(self):
        self.interrupt_foreground(b"signal_probe")

    def test_serial_ctrl_c_interrupts_wrapped_internal_command(self):
        self.interrupt_foreground(b'sh -c "sleep 60"')


class FilesystemIntegrationTests(SimulatorTestCase):
    def setUp(self):
        super().setUp()
        self.assertNotIn(b"failed", self.command("mount -t tmpfs /home"))
        self.assertNotIn(b"failed", self.command("mkdir /home/operator"))
        self.assertNotIn(b"failed", self.command("cd /home/operator"))
        self.assertNotIn(b"failed", self.command("echo persisted-in-ram > note.txt"))
        self.assertNotIn(b"failed", self.command("mkdir nested"))
        self.assertNotIn(b"failed", self.command("echo nested-content > nested/inside"))

    def test_file_completion_executes_completed_argument(self):
        output = self.command("cat no\t")
        self.assertRegex(output, rb"(?:\r?\n)persisted-in-ram\r?\n")

    def test_directory_completion_and_relative_working_directory(self):
        output = self.command("cd nes\t")
        self.assertNotIn(b"failed", output)
        self.assertIn(b"/home/operator/nested", self.command("pwd"))
        self.assertRegex(self.command("cat ins\t"),
                         rb"(?:\r?\n)nested-content\r?\n")

    def test_absolute_completion_and_command_names_both_work(self):
        output = self.command("cat /home/oper\tno\t")
        self.assertRegex(output, rb"(?:\r?\n)persisted-in-ram\r?\n")
        self.assertRegex(self.command("ech\t command-completion-works"),
                         rb"(?:\r?\n)command-completion-works\r?\n")

    def test_completion_quotes_names_with_spaces_for_nsh(self):
        self.assertNotIn(b"failed",
                         self.command('echo whitespace-content > "space name.txt"'))
        self.assertRegex(self.command("cat spa\t"),
                         rb"(?:\r?\n)whitespace-content\r?\n")
        self.assertRegex(self.command('cat "spa\t'),
                         rb"(?:\r?\n)whitespace-content\r?\n")

    def test_completion_keeps_shell_metacharacters_literal(self):
        self.assertNotIn(
            b"failed",
            self.command("echo literal-content > money\\$name\\;quote\\'file.txt"),
        )
        self.assertRegex(self.command("cat mon\t"),
                         rb"(?:\r?\n)literal-content\r?\n")


@unittest.skipUnless(os.environ.get("NUTTX_COMMAND_SIM"),
                     "set NUTTX_COMMAND_SIM for the diagnostic-command profile")
class DiagnosticCommandIntegrationTests(SimulatorTestCase):
    def test_dmesg_reads_retained_log_and_empty_log_does_not_block(self):
        self.assertNotIn(b"failed",
                         self.command("echo DIAGNOSTIC_LOG_MARKER > /dev/kmsg"))
        self.assertRegex(self.command("dmesg"),
                         rb"(?:\r?\n)DIAGNOSTIC_LOG_MARKER\r?\n")
        self.assertRegex(self.command("dmesg"),
                         rb"(?:\r?\n)DIAGNOSTIC_LOG_MARKER\r?\n")
        self.assertNotIn(b"failed", self.command("dmesg -c"))
        self.assertNotIn(b"DIAGNOSTIC_LOG_MARKER", self.command("dmesg"))
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))

    def test_top_reports_tasks_and_q_returns_to_shell(self):
        os.write(self.master, b"top -d 1\n")
        output = bytearray()
        deadline = time.monotonic() + 5
        while b"use 'q'" not in output and time.monotonic() < deadline:
            ready, _, _ = select.select([self.process.stdout], [], [], 0.2)
            if ready:
                output.extend(os.read(self.process.stdout.fileno(), 4096))
        self.assertNotIn(b"command not found", output)
        self.assertIn(b"PID", output)
        self.assertIn(b"nsh", output)
        self.assertIn(b"use 'q'", output)
        os.write(self.master, b"q")
        self.expect_prompt(prompt=rb"nsh> $")
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))

    def test_curl_usage_and_unsupported_https_report_explicitly(self):
        output = self.command("curl -h")
        self.assertIn(b"Usage:", output)
        self.assertNotIn(b"command not found", output)
        output = self.command("curl https://127.0.0.1/")
        self.assertRegex(output.lower(), rb"failed|error|not supported|unsupported")
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))


if __name__ == "__main__":
    unittest.main()

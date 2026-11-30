"""Toybox source-boundary and real NuttX runtime regressions."""
import hashlib
import io
import os
from pathlib import Path
import re
import tarfile
import tempfile
import unittest
from unittest.mock import patch

import build
from test_signals import SimulatorTestCase


class ToyboxPreparationTests(unittest.TestCase):
    def prepare(self, entries, corrupt_hash=False):
        temporary = tempfile.TemporaryDirectory(prefix="az-toybox-")
        self.addCleanup(temporary.cleanup)
        work = Path(temporary.name)
        parent = work / "apps/system/toybox"
        (parent / "patch").mkdir(parents=True)
        archive = work / "toybox-source.tar.gz"
        with tarfile.open(archive, "w:gz") as package:
            for name, contents, target in entries:
                item = tarfile.TarInfo(name)
                if target is None:
                    item.size = len(contents)
                    package.addfile(item, io.BytesIO(contents))
                else:
                    item.type = tarfile.SYMTYPE
                    item.linkname = target
                    package.addfile(item)
        pin = {"version": "test", "commit": "test",
               "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest()}
        if corrupt_hash:
            pin["archive_sha256"] = "0" * 64
        with patch.object(build, "toybox_overlays"):
            build.prepare_toybox(work, pin)
        return work, pin

    def test_verified_sibling_links_materialize_as_regular_files(self):
        work, pin = self.prepare([("toybox-test/original", b"verified", None),
                                  ("toybox-test/alias", b"", "original")])
        alias = work / "apps/system/toybox/toybox/alias"
        self.assertFalse(alias.is_symlink())
        self.assertEqual(alias.read_bytes(), b"verified")
        build.prepare_toybox(work, pin)
        alias.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "source changed"):
            build.prepare_toybox(work, pin)

    def test_wrong_checksum_never_prepares_source(self):
        with self.assertRaisesRegex(ValueError, "checksum"):
            self.prepare([("toybox-test/file", b"bytes", None)], corrupt_hash=True)

    def test_traversal_and_external_links_are_rejected(self):
        for entries in (
            [("toybox-test/../../escape", b"bytes", None)],
            [("unexpected/file", b"bytes", None)],
            [("toybox-test/link", b"", "../../outside")],
            [("toybox-test/link", b"", "/outside")],
            [("toybox-test/link", b"", "nested/file")],
            [("toybox-test/a", b"", "b"), ("toybox-test/b", b"", "a")],
        ):
            with self.subTest(entries=entries), self.assertRaises(ValueError):
                self.prepare(entries)

    def test_unselected_applets_are_disabled_and_unknown_ones_fail(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / "config"
            commands = Path(directory) / "commands"
            commands.write_text("config SYSTEM_TOYBOX_CMD_CAT\n"
                                "config SYSTEM_TOYBOX_CMD_LS\n")
            config.write_text("CONFIG_SYSTEM_TOYBOX_CMD_CAT=y\n")
            self.assertEqual(build.configure_toybox(config, commands),
                             {"SYSTEM_TOYBOX_CMD_CAT"})
            self.assertIn("# CONFIG_SYSTEM_TOYBOX_CMD_LS is not set",
                          config.read_text())
            config.write_text("CONFIG_SYSTEM_TOYBOX_CMD_UNKNOWN=y\n")
            with self.assertRaises(ValueError):
                build.configure_toybox(config, commands)


class ToyboxIntegrationTests(SimulatorTestCase):
    def setUp(self):
        super().setUp()
        self.command("mount -t tmpfs /data")
        self.command("cd /data")

    def test_file_text_and_binary_tools(self):
        self.command("echo beta > input")
        self.command("echo alpha >> input")
        self.command("echo alpha >> input")
        output = self.command("toybox cp input copied")
        self.assertNotIn(b"cp:", output)
        self.assertRegex(self.command("cat copied"), rb"\r?\nbeta\r?\nalpha\r?\nalpha\r?\n")
        self.assertNotIn(b"sort:", self.command("toybox sort copied -o ordered"))
        output = self.command("toybox uniq ordered")
        self.assertRegex(output, rb"\r?\nalpha\r?\nbeta\r?\n")
        self.assertRegex(self.command("toybox wc -l input"), rb"\r?\n\s*3 input")
        self.assertIn(b"616c", self.command("toybox xxd ordered"))
        self.command("toybox mv copied moved")
        self.command("toybox rm moved")
        self.assertNotIn(b"moved", self.command("ls"))

    def test_errors_do_not_poison_next_invocation(self):
        self.assertIn(b"Unknown", self.command("toybox no-such-applet"))
        self.assertIn(b"cat:", self.command("toybox cat /missing"))
        self.assertIn(b"uname", self.command("toybox help uname"))
        self.assertIn(b"NuttX", self.command("toybox uname"))
        self.command("toybox false")
        self.assertRegex(self.command("echo $?"), rb"\r?\n1\r?\n")
        self.command("toybox true")
        self.assertRegex(self.command("echo $?"), rb"\r?\n0\r?\n")

    def test_copy_identity_checks_preserve_source_and_existing_destination(self):
        self.command("echo original > input")
        self.command("echo replaced > destination")
        self.assertIn(b"is '", self.command("toybox cp input ./input"))
        self.assertRegex(self.command("cat input"), rb"\r?\noriginal\r?\n")
        self.assertNotIn(b"cp:", self.command("toybox cp input destination"))
        self.assertRegex(self.command("cat destination"), rb"\r?\noriginal\r?\n")

    def test_concurrent_invocations_are_rejected_without_shared_state_access(self):
        self.command("toybox sleep 1 &")
        self.assertIn(b"toybox: busy", self.command("toybox uname"))
        import time
        time.sleep(1.2)
        self.assertIn(b"NuttX", self.command("toybox uname"))

    def test_forced_termination_fails_closed_without_poisoning_nsh(self):
        output = self.command("toybox sleep 60 &")
        match = re.search(rb"\[(\d+):\d+\]", output)
        self.assertIsNotNone(match, output)
        self.command("kill -9 " + match[1].decode())
        self.assertIn(b"toybox: busy", self.command("toybox uname"))
        self.assertIn(b"shell-alive", self.command("echo shell-alive"))

    def test_repl_rejects_truncated_lines_and_excess_arguments(self):
        prompt = rb"(?:^|\n)toybox> $"
        os.write(self.master, b"toybox\n")
        self.expect_prompt(prompt=prompt)
        os.write(self.master, b"echo " + b"x" * 300 + b"\n")
        self.assertIn(b"line too long", self.expect_prompt(prompt=prompt))
        os.write(self.master, b"echo " + b"a " * 40 + b"\n")
        self.assertIn(b"too many arguments", self.expect_prompt(prompt=prompt))
        os.write(self.master, b"echo repl-alive\n")
        self.assertIn(b"repl-alive", self.expect_prompt(prompt=prompt))
        os.write(self.master, b"exit\n")
        self.expect_prompt()
        self.assertIn(b"NuttX", self.command("toybox uname"))

    def test_repeated_commands_do_not_consume_unbounded_heap(self):
        def free_bytes():
            output = self.command("free")
            match = re.search(rb"\r?\n\s+\d+\s+\d+\s+(\d+)", output)
            self.assertIsNotNone(match, output)
            return int(match[1])

        self.command("echo content > input")
        for _ in range(3):
            self.command("toybox cat input > /dev/null")
            self.command("toybox ls > /dev/null")
        before = free_bytes()
        for _ in range(60):
            self.command("toybox cat input > /dev/null")
            self.command("toybox ls > /dev/null")
            self.command("toybox ls input > /dev/null")
            self.command("toybox ls -1f input > /dev/null")
        self.assertLessEqual(before - free_bytes(), 256)


if __name__ == "__main__":
    unittest.main()

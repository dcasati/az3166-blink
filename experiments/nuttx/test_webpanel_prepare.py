import hashlib
import importlib.util
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("webpanel_build", ROOT / "webpanel_build.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class WebPanelPreparationTests(unittest.TestCase):
    def fixture(self, work, extra=None):
        parent = work / "apps/netutils/libwebsockets"
        parent.mkdir(parents=True)
        (parent / "libwebsockets.patch").write_text(
            "--- libwebsockets/lib/source.c\n+++ libwebsockets/lib/source.c\n"
            "@@ -1 +1 @@\n-a\n+b\n")
        archive = work / "libwebsockets-source.tar.gz"
        with tarfile.open(archive, "w:gz") as package:
            for name, data in (("include/libwebsockets.h", b"int lws;\n"),
                               ("lib/source.c", b"a\n"),
                               ("LICENSE", b"Test license\n")):
                item = tarfile.TarInfo("libwebsockets-test/" + name)
                item.size = len(data)
                package.addfile(item, io.BytesIO(data))
            if extra:
                item = tarfile.TarInfo("libwebsockets-test/" + extra)
                item.type = tarfile.SYMTYPE
                item.linkname = "/outside"
                package.addfile(item)
        pin = {"commit": "test", "version": "4.3.1",
               "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest()}
        return parent, pin

    def test_pinned_subset_patch_and_revalidation(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            parent, pin = self.fixture(work, "minimal-examples/unused-link")
            identity = builder.prepare_library(work, pin)
            self.assertEqual((parent / "libwebsockets/lib/source.c").read_text(), "b\n")
            self.assertFalse((parent / "libwebsockets/minimal-examples").exists())
            self.assertEqual(builder.prepare_library(work, pin), identity)
            (parent / "libwebsockets/lib/source.c").write_text("foreign\n")
            with self.assertRaisesRegex(ValueError, "source changed"):
                builder.prepare_library(work, pin)

    def test_checksum_failure_never_extracts(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            parent, pin = self.fixture(work)
            pin["archive_sha256"] = "0" * 64
            with self.assertRaisesRegex(ValueError, "checksum"):
                builder.prepare_library(work, pin)
            self.assertFalse((parent / "libwebsockets").exists())

    def test_selected_links_and_parent_traversal_are_rejected(self):
        for name in ("include/link", "lib/../../outside"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                parent, pin = self.fixture(work, name)
                with self.assertRaises(ValueError):
                    builder.prepare_library(work, pin)
                self.assertFalse((parent / "libwebsockets").exists())

    def test_overlay_restore_refuses_unexpected_target(self):
        with tempfile.TemporaryDirectory() as directory:
            apps = Path(directory)
            (apps / ".az3166-webpanel-overlay.json").write_text(
                json.dumps({"files": {"../../outside": "0" * 64}}))
            with self.assertRaisesRegex(ValueError, "target set"):
                builder.restore(apps)

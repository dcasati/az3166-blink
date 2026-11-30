import hashlib
from pathlib import Path
import struct
import tarfile
import tempfile
import unittest

from build import (FLASH_BASE, FLASH_END, RAM_END, small_memory_sources,
                   validate_image, verify_sources)


class ImageBoundaryTests(unittest.TestCase):
    @staticmethod
    def image(length=512, stack=RAM_END, reset=FLASH_BASE + 9):
        image = bytearray(length)
        struct.pack_into("<II", image, 0, stack, reset)
        return image

    def test_exact_slot_and_overflow(self):
        self.assertEqual(validate_image(self.image(FLASH_END - FLASH_BASE))["address"],
                         hex(FLASH_BASE))
        with self.assertRaises(ValueError):
            validate_image(self.image(FLASH_END - FLASH_BASE + 1))

    def test_invalid_boot_vectors(self):
        for stack, reset in ((RAM_END + 8, FLASH_BASE + 9),
                             (RAM_END - 4, FLASH_BASE + 9),
                             (RAM_END, FLASH_BASE + 8),
                             (RAM_END, FLASH_BASE - 1),
                             (RAM_END, FLASH_BASE + 513)):
            with self.subTest(stack=stack, reset=reset), self.assertRaises(ValueError):
                validate_image(self.image(stack=stack, reset=reset))
        with self.assertRaises(ValueError):
            validate_image(bytes(8))


class SourceIntegrityTests(unittest.TestCase):
    @staticmethod
    def small_memory_fixture(work, cache=b"#define\tNCACHE\t64\n"):
        sources = {
            "rtems-libbsd-fb14-6.3/freebsd/sys/vm/uma_core.c":
                b"#define\tbucketdisable 0\nstatic void\nzone_alloc_sysctl() {}\n"
                b"struct uma_zone_count {\n};\n"
                b"\tzone_foreach_unlocked(zone_alloc_sysctl, NULL);\n#ifndef __rtems__\n",
            "rtems-libbsd-fb14-6.3/freebsd/sys/kern/kern_devctl.c":
                b"#define DEVCTL_DEFAULT_QUEUE_LEN 1000\n",
            "rtems-6.3/cpukit/libmisc/shell/pwcache.c": cache,
            "rtems-6.3/cpukit/libmisc/shell/shell.c":
                b"#define RTEMS_SHELL_CMD_COUNT         (32)\n",
        }
        (work / "downloads").mkdir()
        pins = {"archives": []}
        for root in ("rtems-libbsd-fb14-6.3", "rtems-6.3"):
            archive = work / "downloads" / (root + ".tar.xz")
            with tarfile.open(archive, "w:xz") as package:
                for name, data in sources.items():
                    if name.startswith(root + "/"):
                        path = work / name
                        path.parent.mkdir(parents=True, exist_ok=True)
                        path.write_bytes(data)
                        package.add(path, arcname=name)
            pins["archives"].append({
                "name": archive.name,
                "sha512": hashlib.sha512(archive.read_bytes()).hexdigest(),
            })
        return pins

    def test_low_memory_overlays_preserve_source_integrity(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            pins = self.small_memory_fixture(work)
            originals, overlays = small_memory_sources(work, pins)
            verify_sources(work, pins, overlays)
            for name, data in overlays.items():
                (work / name).write_bytes(data)
            verify_sources(work, pins, overlays)
            path = work / next(iter(overlays))
            path.write_bytes(path.read_bytes() + b"unvetted edit\n")
            with self.assertRaisesRegex(ValueError, "Unexpected source modification"):
                verify_sources(work, pins, overlays)
            for name, data in originals.items():
                (work / name).write_bytes(data)
            verify_sources(work, pins)

    def test_low_memory_overlay_rejects_ambiguous_or_missing_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            pins = self.small_memory_fixture(work, b"#define\tNCACHE\t64\n" * 2)
            with self.assertRaisesRegex(ValueError, "Pinned low-memory policy changed"):
                small_memory_sources(work, pins)
            with self.assertRaisesRegex(ValueError, "Missing pinned low-memory source archive"):
                small_memory_sources(work, {"archives": []})

    def test_modified_tree_and_archive_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / "downloads").mkdir()
            source = work / "kernel.c"
            source.write_bytes(b"original source\n")
            archive = work / "downloads/source.tar"
            with tarfile.open(archive, "w") as package:
                package.add(source, arcname="kernel.c")
            pins = {"archives": [{"name": archive.name,
                                  "sha512": hashlib.sha512(archive.read_bytes()).hexdigest()}]}
            verify_sources(work, pins)
            source.write_bytes(b"modified source\n")
            with self.assertRaisesRegex(ValueError, "Unexpected source modification"):
                verify_sources(work, pins)
            verify_sources(work, pins, {"kernel.c": b"modified source\n"})
            with self.assertRaisesRegex(ValueError, "Unexpected source modification"):
                verify_sources(work, pins, {"kernel.c": b"another modification\n"})
            source.write_bytes(b"original source\n")
            with archive.open("ab") as package:
                package.write(b"tampered")
            with self.assertRaisesRegex(ValueError, "checksum mismatch"):
                verify_sources(work, pins)

    def test_archive_path_cannot_escape_workspace(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / "downloads").mkdir()
            archive = work / "downloads/source.tar"
            with tarfile.open(archive, "w") as package:
                package.addfile(tarfile.TarInfo("../outside"))
            pins = {"archives": [{"name": archive.name,
                                  "sha512": hashlib.sha512(archive.read_bytes()).hexdigest()}]}
            with self.assertRaisesRegex(ValueError, "escapes workspace"):
                verify_sources(work, pins)


if __name__ == "__main__":
    unittest.main()

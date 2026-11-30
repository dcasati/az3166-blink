import struct
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from build import configuration_missing, main, replace_once, validate_image, validate_sections


class ImageValidationTests(unittest.TestCase):
    def image(self, length=512, stack=0x20040000, reset=0x0800C101):
        image = bytearray(length)
        struct.pack_into("<II", image, 0, stack, reset)
        return image

    def test_application_at_limit_is_accepted(self):
        image = self.image(length=0xB4000)
        self.assertEqual(validate_image(image)["bytes"], len(image))

    def test_vendor_boot_and_out_of_image_resets_are_rejected(self):
        for reset in (0x08000001, 0x0800C100, 0x0800C201):
            with self.subTest(reset=reset), self.assertRaises(ValueError):
                validate_image(self.image(reset=reset))

    def test_reserved_unaligned_or_out_of_ram_stack_is_rejected(self):
        for stack in (0x20000200, 0x20001001, 0x20040008):
            with self.subTest(stack=stack), self.assertRaises(ValueError):
                validate_image(self.image(stack=stack))

    def test_truncated_or_settings_overlapping_images_are_rejected(self):
        for length in (4, 511, 0xB4001):
            with self.subTest(length=length), self.assertRaises(ValueError):
                validate_image(bytearray(length))


class CompatibilityOverlayTests(unittest.TestCase):
    def test_failed_build_cannot_leave_a_stale_success_manifest(self):
        with tempfile.TemporaryDirectory(prefix="az3166-manifest-test-") as directory:
            manifest = Path(directory) / "build-manifest.json"
            manifest.write_text('{"old_success": true}')
            with patch("build.prepare", side_effect=ValueError("unverified source")), \
                 patch("sys.argv", ["build.py", "--workspace", directory,
                                    "--sdk-root", directory]):
                with self.assertRaises(ValueError):
                    main()
            self.assertFalse(manifest.exists())

    def test_disabled_options_cannot_be_silently_enabled(self):
        requested = {"CONFIG_RNG=y", "# CONFIG_COMPRESSION is not set"}
        self.assertEqual(configuration_missing(requested, {"CONFIG_RNG=y"}), set())
        for selected in ("y", "m"):
            self.assertEqual(
                configuration_missing(
                    requested, {"CONFIG_RNG=y", f"CONFIG_COMPRESSION={selected}"}),
                {"# CONFIG_COMPRESSION is not set"},
            )
        self.assertIn("CONFIG_RNG=y", configuration_missing(requested, set()))

    def test_missing_or_ambiguous_patch_context_is_rejected(self):
        self.assertEqual(replace_once(b"before guard after", b"guard", b"fixed"),
                         b"before fixed after")
        for data in (b"absent", b"guard guard"):
            with self.assertRaises(ValueError):
                replace_once(data, b"guard", b"fixed")


class MemoryValidationTests(unittest.TestCase):
    def table(self, extra=""):
        return (
            "[ 1] .text PROGBITS 0800c000 000100 000100 00 AX 0 0 8\n"
            "[ 2] .data PROGBITS 20000200 000200 000010 00 WA 0 0 8\n"
            "[ 3] .bss NOBITS 20000210 000210 000010 00 WA 0 0 8\n"
            + extra
        )

    def image(self):
        return {"bytes": 512, "address": "0x0800C000", "stack": "0x20000420"}

    def test_static_extent_and_preallocation_heap_accounting(self):
        result = validate_sections(self.table(), self.image())
        self.assertEqual(result["static_ram_extent_bytes"], 32)
        self.assertEqual(result["initial_stack_reservation_bytes"], 512)
        self.assertEqual(result["heap_bytes_before_runtime_allocations"], 0x3FBE0)
        self.assertFalse(result["runtime_qualified"])

    def test_preserved_memory_and_unrepresented_flash_are_rejected(self):
        for address, flags in (("08000000", "AX"), ("080c0000", "AX"),
                               ("20000000", "WA"), ("20040000", "WA"),
                               ("0800c400", "AX"), ("0800c180", "WA")):
            extra = f"[ 4] .bad PROGBITS {address} 000300 000010 00 {flags} 0 0 8"
            with self.subTest(address=address, flags=flags), self.assertRaises(ValueError):
                validate_sections(self.table(extra), self.image())

    def test_missing_sections_and_static_stack_overlap_are_rejected(self):
        with self.assertRaises(ValueError):
            validate_sections("", self.image())
        image = self.image()
        image["stack"] = "0x20000210"
        with self.assertRaises(ValueError):
            validate_sections(self.table(), image)


if __name__ == "__main__":
    unittest.main()

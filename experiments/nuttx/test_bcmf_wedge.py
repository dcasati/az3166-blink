"""Compile the pinned driver's real SDIO persistent-failure reset tracker."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent


class BcmfWedgeConfigurationTests(unittest.TestCase):
    def test_board_enables_bounded_reset(self):
        profile = (ROOT / "board/configs/wifi/defconfig").read_text()
        self.assertIn("CONFIG_BOARDCTL_RESET=y", profile)
        seconds = re.search(r"^CONFIG_IEEE80211_BROADCOM_SDIO_WEDGE_RESET=(\d+)$",
                            profile, re.M)
        self.assertIsNotNone(seconds)
        self.assertGreaterEqual(int(seconds[1]), 10)


@unittest.skipUnless(os.environ.get("NUTTX_SOURCE_TESTS"),
                     "set NUTTX_SOURCE_TESTS to the prepared NuttX source tree")
class BcmfWedgeTests(unittest.TestCase):
    def test_persistent_failure_tracker(self):
        driver = Path(os.environ["NUTTX_SOURCE_TESTS"]) / "drivers/wireless/ieee80211/bcm43xxx"
        header = (driver / "bcmf_sdio.h").read_text()
        source = (driver / "bcmf_sdio.c").read_text()

        def part(text, begin, end):
            start = text.index(begin)
            return text[start:text.index(end, start)]

        wedge = part(header, "struct bcmf_sdio_wedge_s\n{", "\n};") + "\n};\n"
        update = part(source, "bool bcmf_sdio_wedge_update(",
                      "\n/****************************************************************************")
        transfer = part(source, "int bcmf_transfer_bytes(", "\n}\n")
        self.assertIn("bcmf_sdio_wedge_update(&sbus->wedge[function]", transfer)
        self.assertIn("bcmf_sdio_wedge_reset()", transfer)
        self.assertIn("board_reset(0)",
                      part(source, "static void bcmf_sdio_wedge_reset(", "\n}\n"))
        self.assertIn("sbus->wedge[i].armed = true;",
                      part(source, "int bcmf_sdio_thread(", "while (true)"))
        self.assertIn("sbus->credit.armed = true;",
                      part(source, "int bcmf_sdio_thread(", "while (true)"))
        credit = part(source, "void bcmf_sdio_credit_update(", "\n}\n")
        self.assertIn("bcmf_sdio_wedge_update(&sbus->credit", credit)
        self.assertIn("bcmf_sdio_wedge_reset()", credit)
        sdpcm = (driver / "bcmf_sdpcm.c").read_text()
        send = part(sdpcm, "int bcmf_sdpcm_sendframe(", "\n}\n")
        stall = send.index("ibus->tx_seq == ibus->max_seq")
        stalled = send.index("bcmf_sdio_credit_update(ibus, true)")
        self.assertLess(send.index("list_is_empty(&ibus->tx_queue)"), stall)
        self.assertLess(stall, stalled)
        self.assertLess(stalled, send.index("return -EAGAIN;", stall))
        self.assertIn("bcmf_sdio_credit_update(ibus, false)", send)
        with tempfile.TemporaryDirectory(prefix="az3166-bcmf-wedge-") as directory:
            path = Path(directory)
            (path / "wedge_types.h").write_text(wedge + "#define OK_RESULT 0\n")
            (path / "wedge_functions.h").write_text(update)
            executable = path / "wedge"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-g", "-I", str(path),
                 str(ROOT / "test_bcmf_wedge.c"), "-o", str(executable)], check=True,
            )
            subprocess.run([str(executable)], check=True, timeout=10)

    def test_bcm43362_skips_save_restore_probe(self):
        source = (Path(os.environ["NUTTX_SOURCE_TESTS"]) /
                  "drivers/wireless/ieee80211/bcm43xxx/bcmf_sdio.c").read_text()
        start = source.index("brcm_chip_sr_capable(FAR struct bcmf_sdio_dev_s *sbus)\n{")
        body = source[start:source.index("\n}\n", start)]
        guard = body.find("cur_chip_id == SDIO_DEVICE_ID_BROADCOM_43362")
        read = body.index("CHIPCOMMON_SR_CONTROL1")
        self.assertNotEqual(guard, -1, "BCM43362 must not read SR_CONTROL1")
        self.assertLess(guard, read)
        self.assertIn("return false;", body[guard:read])


if __name__ == "__main__":
    unittest.main()

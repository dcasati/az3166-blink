"""Compile the pinned driver's real frame layout/allocation/queue functions."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


@unittest.skipUnless(os.environ.get("NUTTX_SOURCE_TESTS"),
                     "set NUTTX_SOURCE_TESTS to the prepared NuttX source tree")
class BcmfAlignmentTests(unittest.TestCase):
    def test_sdio_transmit_alignment_and_receive_layout(self):
        root = Path(__file__).resolve().parent
        source = Path(os.environ["NUTTX_SOURCE_TESTS"])
        driver = source / "drivers/wireless/ieee80211/bcm43xxx"

        def part(filename, begin, end):
            text = (driver / filename).read_text()
            return text[text.index(begin):text.index(end, text.index(begin))]

        frame = part("bcmf_driver.h", "struct bcmf_frame_s\n{", "\n};") + "\n};"
        interface = part("bcmf_interface.h", "typedef struct bcmf_interface_frame_s",
                         "} bcmf_interface_frame_t;") + "} bcmf_interface_frame_t;"
        wire = part("bcmf_sdpcm.c", "begin_packed_struct struct bcmf_sdpcm_header",
                    "} end_packed_struct;") + "} end_packed_struct;"
        queue = part("bcmf_sdpcm.c", "int bcmf_sdpcm_queue_frame(",
                     "\nFAR struct bcmf_frame_s *bcmf_sdpcm_alloc_frame(")
        allocate = part("bcmf_sdpcm.c",
                        "FAR struct bcmf_frame_s *bcmf_sdpcm_alloc_frame(",
                        "\nvoid bcmf_sdpcm_free_frame(")
        transmit = part("bcmf_netdev.c", "static int bcmf_transmit(",
                        "\n/****************************************************************************")
        with tempfile.TemporaryDirectory(prefix="az3166-bcmf-test-") as directory:
            path = Path(directory)
            (path / "driver_types.h").write_text(frame + interface + wire)
            (path / "driver_functions.h").write_text(queue + allocate + transmit)
            for bus in ("SDIO", "GSPI"):
                executable = path / bus
                subprocess.run(
                    [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                     "-Werror", "-fsanitize=address,undefined", "-g",
                     f"-DCONFIG_IEEE80211_BROADCOM_FULLMAC_{bus}=1",
                     "-I", str(path), str(root / "test_bcmf_alignment.c"),
                     "-o", str(executable)], check=True,
                )
                subprocess.run([str(executable)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()

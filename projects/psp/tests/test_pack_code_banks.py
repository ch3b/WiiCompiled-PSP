import io
from pathlib import Path
import runpy
import struct
import tempfile
import unittest
from unittest.mock import MagicMock, patch


SCRIPT = Path(__file__).resolve().parents[1] / "pack-code-banks.py"


class PackCodeBanksTests(unittest.TestCase):
    def test_reused_high_half_keeps_load_and_store_on_same_symbol(self):
        # Linked instructions use sign-extended 0xd990 with an adjusted high half.
        linked_target = 0x0211D990
        instructions = struct.pack("<III", 0x3C150212, 0x92A2D990, 0xA2A3D990)
        relocations = io.StringIO(
            "Relocation section '.rel.mkw_bank_0'\n"
            "00f5a000 00000000 R_MIPS_HI16 0211d990 cachedVerdict\n"
            "00f5a004 00000000 R_MIPS_LO16 0211d990 cachedVerdict\n"
            "00f5a008 00000000 R_MIPS_LO16 0211d990 cachedVerdict\n"
        )
        process = MagicMock(stdout=relocations)
        process.__enter__.return_value = process
        process.wait.return_value = 0

        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "linked.elf"
            output = Path(temporary) / "output.banks"
            source.write_bytes(instructions)
            with (
                patch("sys.argv", [str(SCRIPT), str(source), str(output)]),
                patch("subprocess.check_output", side_effect=[
                    "02120000 D _gp\n",
                    "[ 1] .mkw_bank_0 PROGBITS 00f5a000 000000 00000c\n",
                ]),
                patch("subprocess.Popen", return_value=process),
            ):
                runpy.run_path(str(SCRIPT), run_name="__main__")
            data = output.read_bytes()

        self.assertEqual(data[36:48], instructions)
        self.assertEqual(list(struct.iter_unpack("<III", data[48:])), [
            (0, 5, linked_target),
            (4, 6, linked_target),
            (8, 6, linked_target),
        ])

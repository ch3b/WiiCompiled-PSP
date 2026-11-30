import struct
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "projects/psp/prelink-bank-relocations.py"


class PrelinkBankRelocationsTests(unittest.TestCase):
    def test_prelinks_external_targets_and_preserves_dynamic_records(self):
        bank_address = 0x08000000
        code_offset = 36
        code = bytearray(20)
        struct.pack_into("<I", code, 0, 0x08000000 | ((0x08010000 >> 2) & 0x03FFFFFF))
        struct.pack_into("<I", code, 4, 0x08000000 | ((0x08000008 >> 2) & 0x03FFFFFF))
        relocations = [
            (0, 4, 0),
            (4, 4, 0),
            (8, 5, 0x08020000),
            (12, 6, 0x08020000),
            (16, 7, 0x08030000),
        ]
        record_offset = code_offset + len(code)
        bank_data = bytearray(struct.pack("<4sIII", b"MKWB", 1, 1, 20))
        bank_data.extend(struct.pack("<IIIII", bank_address, len(code), code_offset,
                                     len(relocations), record_offset))
        bank_data.extend(code)
        for record in relocations:
            bank_data.extend(struct.pack("<III", *record))

        mapping = {
            0x08010000: 0x00010000,
            0x08020000: 0x00020000,
        }
        map_data = bytearray(struct.pack("<4sIIII", b"MKWM", 2, len(mapping), 0, 0x08800000))
        for entry in sorted(mapping.items()):
            map_data.extend(struct.pack("<II", *entry))

        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "input.banks"
            resident_map = Path(temporary) / "StaticR.map"
            output = Path(temporary) / "output.banks"
            source.write_bytes(bank_data)
            resident_map.write_bytes(map_data)
            subprocess.run(["python3", str(SCRIPT), str(source), str(resident_map), str(output)],
                           check=True, capture_output=True, text=True)

            result = output.read_bytes()
            records = [struct.unpack_from("<III", result, record_offset + i * 12)
                       for i in range(len(relocations))]
            subprocess.run(["python3", str(SCRIPT), str(source), str(resident_map), str(output),
                            "--compact-jumps"], check=True, capture_output=True, text=True)
            compact = output.read_bytes()
        self.assertEqual(records, [
            (0, 8, 0x00010000),
            (4, 4, 0),
            (8, 9, 0x00020000),
            (12, 10, 0x00020000),
            (16, 7, 0x08030000),
        ])
        self.assertEqual(struct.unpack_from("<4sIII", compact), (b"MKWB", 2, 1, 20))
        self.assertEqual(struct.unpack_from("<IIIII", compact, 16),
                         (bank_address, len(code), code_offset, 1 << 16 | 4, record_offset))
        self.assertEqual(struct.unpack_from("<I", compact, code_offset)[0],
                         0x08000000 | (0x00010000 >> 2))
        self.assertEqual(compact[code_offset + 4:record_offset], code[4:])
        self.assertEqual(struct.unpack_from("<I", compact, record_offset)[0], 0)
        self.assertEqual(list(struct.iter_unpack("<III", compact[record_offset + 4:])), records[1:])


if __name__ == "__main__":
    unittest.main()

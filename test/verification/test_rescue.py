import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from rescue_slots import rescue


class Rescue(unittest.TestCase):
    def test_full_card(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            card = root / "card"
            card.mkdir()
            data = struct.pack("<IH2xIII", 0x50455431, 19, 81, 42, 16).ljust(132, bytes(1))
            valid = data + struct.pack("<I", zlib.crc32(data))
            for slot in "abcd":
                (card / f"STATE_{slot}.BIN").write_bytes(valid if slot == "c" else data)
            out = root / "out"
            self.assertEqual(rescue(card, out, "C")["state_c.bin"]["day"], 16)
            self.assertEqual((out / "restore/state_a.bin").read_bytes(), valid)
            for path in card.iterdir():
                self.assertEqual((out / "original" / path.name.lower()).read_bytes(), path.read_bytes())
            with self.assertRaises(FileExistsError):
                rescue(card, out, "C")
            with self.assertRaises(ValueError):
                rescue(card, card / "bad")
            with self.assertRaises(ValueError):
                rescue(card, root / "bad", "A")
            self.assertFalse((root / "bad/restore").exists())

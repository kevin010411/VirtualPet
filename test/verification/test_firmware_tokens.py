import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from firmware_tokens import count


class FirmwareTokens(unittest.TestCase):
    def test_layout_and_comments_do_not_change_the_count(self):
        self.assertEqual(count(b"if(x) { return 3; }"), count(b"if (x) // note\r\n{\r\n return /* n */ 3;\r\n}"))

    def test_all_branches_and_literal_contents(self):
        self.assertEqual(count(b'#if X\n"//"\n#else\n"/* */"\n#endif'), 9)
        self.assertGreater(count(b"a(); b();"), count(b"a();"))

import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import verify
import verify_render
import verify_size
from report_c8_features import marginal_costs


class Selection(unittest.TestCase):
    def test_small_change(self):
        self.assertEqual(
            verify.select(["src/platform/ButtonInput.cpp"]),
            ["button-input", "instruction-response", "size", "startup"],
        )
        self.assertEqual(verify.select(["docs/README.md"]), [])

    def test_baselines_and_audio(self):
        self.assertIn("performance", verify.select(["test/verification/render.json"]))
        self.assertIn("matrix", verify.select(["docs/c8-pair-sizes.csv"]))
        self.assertIn("sequence-audio", verify.select(["src/audio/AudioSampleTimer.h"]))

    def test_shared_or_unknown(self):
        for path in ["include/common/AppProfile.h", "src/new_feature.cpp", "platformio.ini"]:
            self.assertTrue({"core", "contract", "size"} <= set(verify.select([path])))


class Capacity(unittest.TestCase):
    def test_shared_feature_costs(self):
        singles = {"a": 130, "b": 120, "c": 100}
        pairs = {frozenset("ab"): 135, frozenset("ac"): 130, frozenset("bc"): 120}
        costs = dict(marginal_costs(singles, pairs, 100))
        self.assertEqual(costs, {"a": (30, 15, 30), "b": (20, 5, 20), "c": (0, 0, 0)})

    def test_boundaries(self):
        reference = [{"flash_bytes": 50000, "static_ram_bytes": 9000}]
        verify_size.budget(54000, 9000, 1536, reference)
        verify_size.budget(65535, 18944, 1536, [])
        for flash, static, reserved, refs in [
            (54001, 9000, 1536, reference),
            (50000, 9001, 1536, reference),
            (65536, 9000, 1536, []),
            (50000, 18945, 1536, []),
            (50000, 9000, 0, []),
        ]:
            with self.assertRaises(ValueError):
                verify_size.budget(flash, static, reserved, refs)

    def test_inventory(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "pairs.csv"
            lines = ["first,second,profile"]
            for line in verify_size.BASE.read_text().splitlines()[1:]:
                lines.append(",".join(line.split(",")[:3]))
            path.write_text("\n".join(lines))
            groups = verify_size.profiles(path.parent)
            self.assertEqual(sum(len(rows) for _, rows in groups), len(lines) - 1)
            selected = list(verify_size.sample(groups, {"sequence_audio"}))
            self.assertEqual(len(selected), 2)
            self.assertIn("sequence_audio", selected[1][0])
            wrong = [lines[0], *(line.rsplit(",", 1)[0] + ",one.ini" for line in lines[1:])]
            for broken in [lines[:-1], lines + [lines[1]], wrong]:
                path.write_text("\n".join(broken))
                with self.assertRaises(ValueError):
                    verify_size.profiles(path.parent)


class Performance(unittest.TestCase):
    def test_golden_and_metrics(self):
        baseline = json.loads(verify_render.GOLDEN.read_text())
        verify_render.compare(baseline, baseline)
        actual = copy.deepcopy(baseline)
        actual["draws"] -= 1
        with self.assertRaises(ValueError):
            verify_render.compare(actual, baseline)
        for metric in baseline["metrics"]:
            actual = copy.deepcopy(baseline)
            actual["metrics"][metric] += 1
            with self.assertRaises(ValueError):
                verify_render.compare(actual, baseline)
        for index in (-1, -2):
            actual = copy.deepcopy(baseline)
            actual["frames"][0][index] = "bad"
            with self.assertRaises(ValueError):
                verify_render.compare(actual, baseline)

    def test_pause_between_counter_label_and_value(self):
        log = "PHASE1_RESULT asleep\n[10:50:39.1015] [INFO] test: Machine paused.\n0x01\n"
        self.assertEqual(verify_render.monitor_output(log).split(), ["PHASE1_RESULT", "asleep", "0x01"])
        self.assertIn("EVENT fault", verify_render.monitor_output("cpu: EVENT fault 10 11"))

    def test_missing_trace_or_fault(self):
        for trace in ("", "cpu: EVENT fault 12 14", "cpu: EVENT start 1 2"):
            with self.assertRaises(ValueError):
                verify_render.metrics(trace)

"""Run with python test/c8_build/test_drivers.py, without a device."""
from pathlib import Path
import runpy
import unittest


class Build(dict):
    def __init__(self, **options):
        super().__init__(BUILD_FLAGS=[
            "-DC8_FIXED_PANEL", "-DHAL_EXTI_MODULE_DISABLED", "-DHAL_TIM_MODULE_DISABLED",
            "-DPIO_FRAMEWORK_ARDUINO_SERIAL_DISABLED", "-DNO_GLOBAL_SERIAL",
            "-DENABLE_ARDUINO_SERIAL=0", "-DENABLE_SHOP=1", "-DAPP_MAX_ACTIONS=8",
        ])
        self.middleware = []
        self.GetProjectOption = options.get
        self.Replace = self.update

    def subst(self, value):
        assert value == "$PROJECT_DIR"
        return str(Path(__file__).resolve().parents[2])

    def AddBuildMiddleware(self, middleware, pattern):
        self.middleware.append(pattern)


def resolve(**options):
    build = Build(**options)
    runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/c8_build.py"),
                   init_globals={"env": build, "Import": lambda _: None})
    return build["BUILD_FLAGS"]


class C8Drivers(unittest.TestCase):
    def test_default_wiring(self):
        flags = resolve()
        self.assertTrue(set(Build()["BUILD_FLAGS"]).issubset(flags))
        for flag in ("-DC8_WAKE_A=7168", "-DC8_WAKE_B=0", "-DC8_BUTTON_PREVIOUS=PA10",
                     "-DC8_CONFIRM_LINE=11", "-DC8_NEXT_LINE=12"):
            self.assertIn(flag, flags)
        self.assertEqual(resolve(custom_c8_buttons="PA10 PA11 PA12"), resolve())

    def test_peripheral_selection_preserves_game(self):
        flags = resolve(custom_c8_sample_timer="tim3",
                        custom_c8_buttons="PB10 PB11 PB1")
        for flag in ("-DC8_FIXED_PANEL", "-DC8_SAMPLE_TIM3", "-DC8_WAKE_B=3074",
                     "-DC8_BUTTON_CONFIRM=PB11", "-DC8_NEXT_LINE=1", "-DENABLE_SHOP=1",
                     "-DAPP_MAX_ACTIONS=8"):
            self.assertIn(flag, flags)

    def test_fixed_wiring_only_for_compact_drivers(self):
        for drivers in ("", "buttons", "timer", "serial", "adc"):
            build = Build(custom_c8_drivers=drivers)
            runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/c8_build.py"),
                           init_globals={"env": build, "Import": lambda _: None})
            self.assertEqual("*pinmap.c" in build.middleware, not drivers)

    def test_framework_options(self):
        flags = resolve(custom_c8_drivers="buttons, timer, serial, adc")
        self.assertEqual(flags, ["-DC8_FIXED_PANEL", "-DENABLE_SHOP=1", "-DAPP_MAX_ACTIONS=8", "-DC8_ARDUINO_ADC",
                                 "-DC8_BUTTON_PREVIOUS=PA10", "-DC8_BUTTON_CONFIRM=PA11", "-DC8_BUTTON_NEXT=PA12"])

    def test_mixed_ports_use_the_same_wiring_for_both_drivers(self):
        for previous, confirm, following in (("PA12", "PB1", "PB8"), ("PB5", "PA10", "PA11")):
            wiring = f"{previous} {confirm} {following}"
            compact = resolve(custom_c8_buttons=wiring)
            library = resolve(custom_c8_buttons=wiring, custom_c8_drivers="buttons")
            for role, pin in zip(("PREVIOUS", "CONFIRM", "NEXT"), wiring.split()):
                flag = f"-DC8_BUTTON_{role}={pin}"
                self.assertIn(flag, compact)
                self.assertIn(flag, library)
                self.assertIn(f"-DC8_{role}_LINE={pin[2:]}", compact)
            for port in ("A", "B"):
                mask = sum(1 << int(pin[2:]) for pin in wiring.split() if pin[1] == port)
                self.assertIn(f"-DC8_WAKE_{port}={mask}", compact)
            self.assertFalse(any("WAKE_" in flag or "_LINE=" in flag for flag in library))

    def test_rejects_conflicts_and_typos(self):
        for options in ({"custom_c8_buttons": "PA1 PB1 PA12"},
                        {"custom_c8_buttons": "PA9 PA11 PA12"},
                        {"custom_c8_buttons": "PB10 PB11"},
                        {"custom_c8_sample_timer": "tim2"},
                        {"custom_c8_panel": "st7789_240x240"},
                        {"custom_c8_drivers": "panel"},
                        {"custom_c8_drivers": "timers"}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                resolve(**options)


if __name__ == "__main__":
    unittest.main()

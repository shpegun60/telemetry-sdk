"""--qt-session: generation without the option is what it was, and the names a typed device has.

The compiler and the connection are in tests/device_types.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import contextlib
import io
import json
from pathlib import Path
import re
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path[:0] = [path for path in (str(HERE.parents[1]), str(HERE)) if path not in sys.path]

import limits  # noqa: E402
import names  # noqa: E402
from tools.telemetry_codegen import cli  # noqa: E402
from tools.telemetry_codegen.generators.session import accesses  # noqa: E402
from tools.telemetry_codegen.schema import load_schema  # noqa: E402


def room(limit=(10, "Limit", 3, {}), others=(), groups=()):
    """A thermostat: room/Limit and room/Settings, a group called signals, a Command."""
    settings = limits.struct_type(12, 8, [(10, "target", limits.declared(10, (5, 30), "\u00b0C")), (6, "mode", {})],
                                  "Settings", True)
    return limits.tree([settings], [
        ("room", 0, [limit, (12, "Settings", 3, {}), *others], [], []),
        ("signals", 0, [(10, "Wave", 1, {}), (10, "emit", 1, {})], [], []),
        ("system", 0, [], [(0, "Restart")], []), *groups], True)


def limit(unit, bounds=None):
    return (10, "Limit", 3, limits.declared(10, bounds, unit))


class DeviceTests(unittest.TestCase):
    def test_without_the_option_nothing_changes(self):
        for data in (room(), limits.device(), limits.flat(), names.fixture("mixed")):
            schema = load_schema(data, "thermostat")
            plain = cli.render(schema, ("cpp", "js", "ts"), client_runtime=True, structural_metadata=True)
            typed = cli.render(schema, ("cpp", "js", "ts"), client_runtime=True, structural_metadata=True, qt_session=True)
            self.assertEqual(set(typed) - set(plain), {"cpp/thermostat/Device.hpp", "cpp/thermostat/Description.cpp"})
            self.assertEqual([name for name in plain if name != cli.MANIFEST and plain[name] != typed[name]], [])
            self.assertNotIn("qt_session", json.loads(plain[cli.MANIFEST])["options"])
            self.assertIs(json.loads(typed[cli.MANIFEST])["options"]["qt_session"], True)

    def test_it_is_for_cpp(self):
        with self.assertRaisesRegex(ValueError, "--qt-session requires the cpp target"):
            cli.render(load_schema(room()), ("js",), qt_session=True)
        # A namespace that is a word of Qt cannot be written in a Qt program.
        with self.assertRaisesRegex(ValueError, "signals is a word of Qt"):
            cli.render(load_schema(room(), "signals"), ("cpp",), qt_session=True)

    def test_the_description_is_whole(self):
        for data in (room(), limits.hostile()):
            source = cli.render(load_schema(data), "cpp", qt_session=True)["cpp/device_api/Description.cpp"].decode()
            listed = re.search(r"description\[\] = \{\n(.*?)\};", source, re.S)[1]
            self.assertEqual(bytes(map(int, listed.replace("\n", "").rstrip(",").split(","))), data)

    def test_names_of_qt_and_of_its_own(self):
        schema = load_schema(room())
        self.assertEqual(accesses(schema), ("room.Limit", "room.Settings", "signals_.Wave", "signals_.emit_",
                                            "system.Restart"))
        header = cli.render(schema, "cpp", qt_session=True)["cpp/device_api/Device.hpp"].decode()
        self.assertIn("class Device {", header)
        self.assertIn('{"signals/Wave", 0x00010000u, Kind::OnlyRead, true}', header)
        for word in ("signals", "slots", "emit"):
            self.assertEqual(header.count(f'#pragma push_macro("{word}")\n#undef {word}\n'), 1)
            self.assertEqual(header.count(f'#pragma pop_macro("{word}")\n'), 1)
        # A group called Device, one called as a call of the class, and one as a struct of a group.
        crowded = load_schema(room(groups=[(name, 0, [(10, "Value", 1, {})], [], [])
                                           for name in ("Device", "read", "In_room")]))
        header = cli.render(crowded, "cpp", qt_session=True)["cpp/device_api/Device.hpp"].decode()
        self.assertIn("class Device_2 {", header)
        self.assertIn(" Device;\n", header)
        self.assertIn(" read_2;\n", header)
        self.assertIn("struct In_room_2 {", header)

    def test_a_flat_descriptor(self):
        """Reset is a Field and a Command: each has its member, neither the path."""
        header = cli.render(load_schema(limits.flat()), "cpp", qt_session=True)["cpp/device_api/Device.hpp"].decode()
        self.assertEqual(len(re.findall(r'\{"motor/Reset", 0x[0-9a-f]{8}u, Kind::\w+, false\}', header)), 2)
        self.assertIn("Reset_Field;", header)
        self.assertIn("Reset_Command;", header)

    def test_the_plan_keeps_it(self):
        """A folder made with the option is updated with it."""
        with tempfile.TemporaryDirectory() as folder:
            descriptor, output = Path(folder) / "descriptor.bin", Path(folder) / "sdk"
            descriptor.write_bytes(room())
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(cli.main(["generate", str(descriptor), "--targets", "cpp", "--qt-session",
                                           "--output", str(output)]), 0)
            descriptor.write_bytes(room(limit("K")))
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                self.assertEqual(cli.main(["generate", str(descriptor), "--output", str(output), "--plan", "--json"]), 0)
            plan = json.loads(said.getvalue())
            self.assertEqual(plan["state"], "device-changed")
            self.assertIn("--qt-session", plan["create"])


if __name__ == "__main__":
    unittest.main()

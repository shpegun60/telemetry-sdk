"""--qt-session, and what the build says about a program's own files.

The compiler, the connection and the build itself are in tests/device_types; here is
what needs none of them: that generation without the option is what it was, the names a
typed device has, and which places of QML and C++ are told of.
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
from tools.telemetry_codegen import cli, names_in_code  # noqa: E402
from tools.telemetry_codegen.changes import changes, line  # noqa: E402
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

    def test_a_file_that_is_no_description(self):
        """Said in the output of a build, so with the file and what to do."""
        with tempfile.TemporaryDirectory() as folder:
            descriptor = Path(folder) / "descriptor.bin"
            for data, words in ((room()[:-1], "The description did not arrive whole"), (b"hello", "not a device's description")):
                descriptor.write_bytes(data)
                said = io.StringIO()
                with contextlib.redirect_stderr(said):
                    self.assertEqual(cli.main(["generate", str(descriptor), "--targets", "cpp", "--qt-session",
                                               "--output", str(Path(folder) / "sdk")]), 1)
                self.assertIn(str(descriptor), said.getvalue())
                self.assertIn(words, said.getvalue())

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
        # A group in a group of the same name, and a value called as the struct it is in.
        nested = load_schema(limits.tree([], [("room", 0, [(10, "In_room", 1, {})], [], []), ("room", 1, [(10, "x", 1, {})], [], []),
                                              ("room", 2, [(10, "y", 1, {})], [], [])], True))
        header = cli.render(nested, "cpp", qt_session=True)["cpp/device_api/Device.hpp"].decode()
        self.assertEqual(re.findall(r"struct (\w+) \{\n +explicit", header), ["In_room_2", "In_room_3", "In_room"])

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


class ChangeTests(unittest.TestCase):
    def lines(self, was, now):
        return [line(row) for row in changes(load_schema(was), load_schema(now))]

    def test_the_words(self):
        self.assertEqual(self.lines(room(), room()), [])
        self.assertEqual(self.lines(room(limit("\u00b0C", (5, 30))), room(limit("K", (278, 303)))),
                         ["room/Limit is in K now, was in \u00b0C", "room/Limit has the range 278 to 303 now, was 5 to 30"])
        self.assertEqual(self.lines(room(limit("K")), room()), ["room/Limit has no unit now, was in K"])
        self.assertEqual(self.lines(room(), room((6, "Limit", 1, {}))),
                         ["room/Limit is only read now, was read and written", "room/Limit is u32 now, was f32"])

    def test_bytes_tell_and_not_values(self):
        """Not a number is not another one for being unequal to itself, and -0 is not 0."""
        def place(low, unit):
            nan = limits.pack(10, float("nan"))
            return limits.tree([limits.struct_type(12, 12, [
                (10, "unset", {limits.DEFAULT: nan}), (10, "depth", limits.declared(10, (low, 1))),
                (10, "x", limits.declared(10, unit=unit))], "Place", True)], [("room", 0, [(12, "Place", 1, {})], [], [])], True)
        self.assertEqual(self.lines(place(0.0, "m"), place(0.0, "mm")), ["room/Place.x is in mm now, was in m"])
        self.assertEqual(self.lines(place(-0.0, "m"), place(0.0, "m")),
                         ["room/Place.depth has the range 0 to 1 now, was -0 to 1"])

    def test_a_list_of_names_of_another_size(self):
        """The same default over other bytes is no change; the type has its row."""
        def modes(code, width, default):
            types = [limits.golden.enum_type(12, code, width, [(0, "Off"), (1, "Auto")], name="Mode"),
                     limits.golden.type_record(13, 4, 2 * width, limits.golden.u32(12, 2))]
            one = bytes([default]) + bytes(width - 1)
            return limits.tree(types, [("g", 0, [(12, "Mode", 3, {limits.DEFAULT: one}),
                                                 (13, "Modes", 3, {limits.DEFAULT: one + one})], [], [])], True)
        for default in (0, 1):
            self.assertEqual(self.lines(modes(4, 2, default), modes(2, 1, default)),
                             ["g/Mode is u8 now, was u16", "g/Modes is u8 now, was u16"])
            self.assertEqual(self.lines(modes(2, 1, default), modes(4, 2, default)),
                             ["g/Mode is u16 now, was u8", "g/Modes is u16 now, was u8"])

    def test_members_in_another_order(self):
        """Both orders are said, of what both have; many are cut to where they differ."""
        def settings(*members):
            types = [limits.struct_type(12, len(members), [(2, name, {}) for name in members], "Settings", True)]
            return limits.tree(types, [("room", 0, [(12, "Settings", 3, {})], [], [])], True)
        said = "room/Settings has its members in the order {} now, was {}".format
        self.assertEqual(self.lines(settings("Kp", "Ki", "Kd"), settings("Ki", "Kp", "Kd")),
                         [said("Ki, Kp, Kd", "Kp, Ki, Kd")])
        many = list("abcdefghijkl")
        for change, now, was in (
                ("bacdefghijkl", "b, a, ... (12 members)", "a, b, ... (12 members)"),
                ("abcdegfhijkl", "..., g, f, ... (12 members)", "..., f, g, ... (12 members)"),
                ("abcdefghijlk", "..., l, k (12 members)", "..., k, l (12 members)"),
                ("lkjihgfedcba", "l, k, j, i, ... (12 members)", "a, b, c, d, ... (12 members)"),
                ("acdefghijklb", "..., c, d, e, f, ... (12 members)", "..., b, c, d, e, ... (12 members)")):
            self.assertEqual(self.lines(settings(*many), settings(*change)), [said(now, was)])
        # One that is new or gone has a row of its own, and is in neither list.
        self.assertEqual(self.lines(settings("a", "x", "b", "c"), settings("b", "y", "a", "c")),
                         ["room/Settings.x is gone and stood before b", "room/Settings.y is new and stands before a",
                          said("b, a, c", "a, b, c")])
        # A place, and not that the one after it has moved: with another name only, c is where it was.
        self.assertEqual(self.lines(settings("a", "b", "c"), settings("a", "x", "c")),
                         ["room/Settings.b is gone and stood before c", "room/Settings.x is new and stands before c"])
        # The first one that both have is named, and with one at the end none.
        self.assertEqual(self.lines(settings("a", "b"), settings("x", "y", "a", "b", "z")),
                         ["room/Settings.x is new and stands before a", "room/Settings.y is new and stands before a",
                          "room/Settings.z is new"])
        self.assertEqual(self.lines(settings("x", "y", "a", "b", "z"), settings("a", "b")),
                         ["room/Settings.x is gone and stood before a", "room/Settings.y is gone and stood before a",
                          "room/Settings.z is gone"])

    def test_every_fixture_against_every_other(self):
        """No two descriptions are told as the same, and none ends in an exception."""
        fixtures = [room(), limits.device(), limits.device(False), limits.hostile(), limits.hostile(False), limits.flat(),
                    limits.flat(False), *map(names.fixture, ("mixed", "named", "tree", "tree_unnamed"))]
        for a in fixtures:
            for b in fixtures:
                self.assertEqual(bool(self.lines(a, b)), a != b)


class NameTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.root = Path(self.folder.name)

    def said(self, files, now, last=None, **others):
        """{file: {line: [words]}} of a build with these files; others: more sets, (now, last)."""
        rows, stamp = [], self.root / "stamp"
        for name, (new, old) in {"room": (now, last), **others}.items():
            (self.root / f"{name}.bin").write_bytes(new)
            before = self.root / f"{name}.last"
            before.unlink(missing_ok=True)
            if old is not None:
                before.write_bytes(old)
            rows.append(f"types\t{name}\t{self.root / name}.bin\t{before}")
        for name, text in files.items():
            (self.root / name).write_text(text, encoding="utf-8")
            rows.append(f"file\t{self.root / name}")
        (self.root / "list").write_text("\n".join([f"stamp\t{stamp}", *rows]) + "\n", encoding="utf-8")
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            self.assertEqual(cli.main(["names", str(self.root / "list")]), 0)
        self.stamp = stamp.exists()
        result = {}
        for row in printed.getvalue().splitlines():
            place, number, words = re.fullmatch(r"(.+):(\d+): warning: (.+)", row).groups()
            result.setdefault(Path(place).name, {}).setdefault(int(number), []).append(words)
        return result

    def test_names_the_device_lacks(self):
        lacks = 'the device has nothing at "{}"'.format
        said = self.said({"Main.qml": """
import "x/y.js" as Rules // path: "room/Not"
Item { path: "room/Limt"; other: "room/Else" }
Item { path: 'room/Settings.targit' }
/* path: "room/Never"
*/ Plot { paths: ["room/Limit",
    "room/Settings.target", "rooms/Limit"
    ] }
List { watchPaths: ["room", "signals/Wave", "heap/Free"] }
Made { path: "room/" + name }
Made { path: here ? "room/Limit" : "room/There" }
File { path: "/logs/today" }
Image { path: "M 0 0 L 10 10" }
""", "Code.cpp": """
// session.endpoint("room/Commented")
auto a = session.endpoint("room/Limt"), b = session.endpoint(u"room/Limit"_s);
auto c = session.endpoint(QStringLiteral("Temperature"));
session.watch({"room/Limit", "room/Wave"}, WatchOptions::every(1'000), [](auto&) { say("room/Said"); });
auto d = session.endpoint("room/" + name), e = session.endpoint(QString("room/%1").arg(1));
auto f = R"(endpoint("room/Raw"))"; auto g = "room/Limt";
""", "Rules.js": """
function f(session) { return session.endpoint("room/Nowhere") }
"""}, room())
        self.assertEqual(said, {
            "Main.qml": {3: [lacks("room/Limt")], 4: [lacks("room/Settings.targit")], 7: [lacks("rooms/Limit")],
                         9: [lacks("heap/Free")], 11: [lacks("room/There")]},
            "Code.cpp": {3: [lacks("room/Limt")], 4: [lacks("Temperature")], 5: [lacks("room/Wave")]},
            "Rules.js": {2: [lacks("room/Nowhere")]}})
        self.assertTrue(self.stamp)

    def test_another_unit_wherever_it_is_used(self):
        files = {"Main.qml": """
Item { path: "room/Limit" }
Label { text: "room/Limit" }
Item { path: "room/Settings" }
""", "Code.cpp": """
device.room.Limit.read(this, done);
auto& of = device.room; of.Limit.read(this, done);
device . room
    . Limit.write(this, 1);
device.read<"room/Limit">(this, done); // device.room.Limit
session.endpoint("room/Settings.mode"); session.endpoint("room/Settings");
broom.Limit.read(); room.Limits.read();
"""}
        words = "room/Limit is in K now, was in \u00b0C"
        now, last = room(limit("K")), room(limit("\u00b0C"))
        self.assertEqual(self.said(files, now, last), {"Main.qml": {2: [words], 3: [words]},
                                                       "Code.cpp": {2: [words], 4: [words], 6: [words]}})
        # Said again until a build succeeded: the build runs this again while there is no stamp.
        self.assertFalse(self.stamp)
        self.assertEqual(self.said(files, now, now), {})
        self.assertTrue(self.stamp)

    def test_a_member_where_the_struct_is_used_whole(self):
        def settings(unit):
            data = room()
            return limits.golden.rehash(data.replace("\u00b0C".encode(), unit.encode().ljust(3), 1))
        files = {"Main.qml": """
Item { path: "room/Settings" }
Item { path: "room/Settings.target" }
Item { path: "room/Settings.mode" }
""", "Code.cpp": """
device.room.Settings.read(this, done);
"""}
        words = ["room/Settings.target is in K   now, was in \u00b0C"]
        self.assertEqual(self.said(files, settings("K"), room()),
                         {"Main.qml": {2: words, 3: words}, "Code.cpp": {2: words}})

    def test_another_order_where_the_struct_is_used_whole(self):
        """Written in braces, its numbers are others now; a member by its name is what it was."""
        def loops(*members):
            types = [limits.struct_type(12, len(members), [(2, name, {}) for name in members], "Loop", True),
                     limits.golden.type_record(13, 4, 2 * len(members), limits.golden.u32(12, 2))]
            return limits.tree(types, [("pid", 0, [(12, "Loop", 3, {}), (13, "Loops", 3, {})], [], [])], True)
        files = {"Main.qml": """
Item { path: "pid/Loop" }
Item { path: "pid/Loop.Kp" }
Item { path: "pid/Loops[1]" }
Item { path: "pid/Loops[1].Kp" }
""", "Code.cpp": """
device.pid.Loop.write(this, {1, 2, 3});
"""}
        one, both = (f"pid/{name} has its members in the order Ki, Kp, Kd now, was Kp, Ki, Kd" for name in ("Loop", "Loops"))
        self.assertEqual(self.said(files, loops("Ki", "Kp", "Kd"), loops("Kp", "Ki", "Kd")),
                         {"Main.qml": {2: [one], 4: [both]}, "Code.cpp": {2: [one]}})

    def test_a_member_gone_or_new_where_the_struct_is_written_whole(self):
        """{1, 2, 3} still compiles, and the numbers after that place are other members' now."""
        def loop(*members):
            return limits.tree([limits.struct_type(12, len(members), [(2, name, {}) for name in members], "Loop", True)],
                               [("pid", 0, [(12, "Loop", 3, {}), (2, "Speed", 3, {})], [], [])], True)
        files = {"Main.qml": 'Item { path: "pid/Loop" }\nItem { path: "pid/Loop.Ki" }\n',
                 "Code.cpp": "\ndevice.pid.Loop.write(this, {1, 2, 3});\ndevice.pid.Speed.write(this, 4);\n"}
        for now, words in ((("Ki", "Kd", "Tf"), ["pid/Loop.Kp is gone and stood before Ki", "pid/Loop.Tf is new"]),
                           (("Tf", "Kp", "Ki"), ["pid/Loop.Kd is gone", "pid/Loop.Tf is new and stands before Kp"]),
                           (("Filter", "Kp", "Ki", "Kd"), ["pid/Loop.Filter is new and stands before Kp"])):
            with self.subTest(now=now):
                self.assertEqual({file: {number: sorted(each) for number, each in lines.items()}
                                  for file, lines in self.said(files, loop(*now), loop("Kp", "Ki", "Kd")).items()},
                                 {"Code.cpp": {2: words}})

    def test_several_devices(self):
        hall = room(others=[(10, "Humidity", 1, {})])
        files = {"Main.qml": 'Item { path: "room/Humidity" }\nItem { path: "room/Pressure" }\nItem { path: "pump/Speed" }\n'}
        lacks = 'no device of this program has "{}"'.format
        self.assertEqual(self.said(files, room(), hall=(hall, None)),
                         {"Main.qml": {2: [lacks("room/Pressure")], 3: [lacks("pump/Speed")]}})
        # A third one has no types on purpose: what its names are, nobody here knows.
        files["Pump.qml"] = 'TelemetrySession { types: "" }\n'
        self.assertEqual(self.said(files, room(), hall=(hall, None)), {"Main.qml": {2: [lacks("room/Pressure")]}})

    def test_a_command_that_asks_now(self):
        """A program that calls it has to ask first; how many decimals are shown is nothing a program has to do."""
        def described(ask, decimals):
            return limits.tree([], [("motor", 0, [(10, "Speed", 1, limits.declared(10, decimals=decimals))],
                                     [(0, "Reset", *ask), (0, "Start")], [])], True)
        files = {"Main.qml": 'A { path: "motor/Speed" }\nCall { path: "motor/Reset" }\nCall { path: "motor/Start" }\n',
                 "Panel.cpp": 'void f(Device& device) { device.motor.Reset(); device.motor.Start(); }\n'
                              'auto reset = device.endpoint("motor/Reset");\n'}
        asks = 'motor/Reset asks before it runs now: "Everything stops."'
        self.assertEqual(self.said(files, described(("Everything stops.",), 1), described((), 2)),
                         {"Main.qml": {2: [asks]}, "Panel.cpp": {1: [asks], 2: [asks]}})
        self.assertEqual(self.said(files, described((), 1), described((), 2)), {})

    def test_a_description_that_is_none(self):
        """The types cannot be made of it; the error is said there, and this ends quietly."""
        self.assertEqual(self.said({"Main.qml": 'Item { path: "a/b" }\n'}, b"TDS3"), {})
        self.assertFalse(self.stamp)

    def test_adc_gains(self):
        """Elements of arrays: a place in an array is every place."""
        was = limits.device()
        now = limits.golden.rehash(was.replace(b"samples", b"Samples"))
        files = {"Main.qml": 'A { path: "adc/Windows[1].size" }\nA { path: "adc/Windows[0].mode" }\nA { path: "adc/Windows" }\n'
                             'A { path: "adc/Config.window.size" }\nA { path: "adc/Config.gains[2]" }\nA { path: "adc/Config.gans[2]" }\n'}
        said = self.said(files, now, was)["Main.qml"]
        self.assertEqual({number: words for number, words in said.items() if number != 6}, {
            1: ["adc/Windows[].size is in Samples now, was in samples"],
            3: ["adc/Windows[].size is in Samples now, was in samples"],
            4: ["adc/Config.window.size is in Samples now, was in samples"]})
        self.assertEqual(said[6], ['the device has nothing at "adc/Config.gans[2]"'])


class SourceTests(unittest.TestCase):
    def test_quotes_and_separators(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "a.cpp"
            path.write_text("int a = 1'000'000; char b = '\\''; auto c = \"x\\\"//y\"; // \"z\"\nint d = 0x1'F; \"w\";\n",
                            encoding="utf-8")
            source = names_in_code.Source(str(path))
            self.assertEqual([text for _, text in source.strings], ["w"])
            self.assertEqual(source.line(source.text.index('"w"')), 2)


if __name__ == "__main__":
    unittest.main()

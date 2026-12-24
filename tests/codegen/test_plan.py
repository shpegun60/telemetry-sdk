"""The generator's answers to a window: names, states, files, the command that makes them.

Each state of a folder is made for real in a temporary directory and asked for
through the command line, as a window asks. The command a plan gives is then
run, and the plan after it has to say that the code is up to date.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import errno
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.path[:0] = [path for path in (str(HERE.parents[1]), str(HERE)) if path not in sys.path]

import cut  # noqa: E402
import fake_device as fake  # noqa: E402
import limits  # noqa: E402
import names  # noqa: E402
from tools.telemetry_codegen import answers, cli, example as example_module, publication  # noqa: E402
from tools.telemetry_codegen.device_names import CYRILLIC, namespace_problem, safe_name  # noqa: E402
from tools.telemetry_codegen.example import example, first_value  # noqa: E402
from tools.telemetry_codegen.identity import parse_identity  # noqa: E402
from tools.telemetry_codegen.naming import validate_namespace  # noqa: E402
from tools.telemetry_codegen.plan import device_of  # noqa: E402
from tools.telemetry_codegen.schema import load_schema  # noqa: E402

WATCH = cut.Watch()


def frozen(name):
    return bytes.fromhex((HERE.parent / "core/descriptor" / (name + ".hex")).read_text())


class NameTests(unittest.TestCase):
    def test_the_names_of_the_design(self):
        for name, safe in {
                "Motor drive": "motor_drive", "3-phase meter": "device_3_phase_meter",
                "\u0414\u0432\u0438\u0433\u0443\u043d \u043d\u0430\u0441\u043e\u0441\u0430": "dvyhun_nasosa",
                "int": "int_api", "Telemetry": "telemetry_api", "\u96fb\u6a5f": "device_api", "": "device_api",
                # The rules of the romanisation: the start of a word, zgh, the apostrophe.
                "\u0407\u0436\u0430\u043a \u0454": "yizhak_ye", "\u0417\u0433\u0443\u0440\u0430": "zghura",
                "\u043e\u0431'\u0454\u043a\u0442": "obiekt", "M\u00fcller Stra\u00dfe": "muller_strasse",
                "CON": "con_api", "types": "types_api", "  __a  b__": "a_b"}.items():
            self.assertEqual(safe_name(name), safe, name)

    def test_every_name_gives_a_folder_and_a_namespace(self):
        letters = "".join(CYRILLIC) + "azAZ09_ -.:/\\\u00e9\u4e00\U0001f600'"
        for first in letters:
            for second in letters:
                name = safe_name(first + second)
                validate_namespace(name)
                self.assertRegex(name, "^[a-z][a-z0-9_]*$")
        for name in ("\u0449" * 64, "a" * 200, "9" * 200):
            validate_namespace(safe_name(name))
            self.assertLessEqual(len(safe_name(name)), 68)

    def test_a_refused_namespace_has_a_reason(self):
        for namespace, reason in {"2motor": ("digit", "2motor"), "acme::int": ("cpp-word", "int"),
                                  "let": ("js-word", "let"), "a b": ("letters", "a b"), "": ("empty", ""),
                                  "a::": ("letters", ""), "_a": ("underscore", "_a"), "a__b": ("underscore", "a__b"),
                                  "telemetry": ("taken", "telemetry"), "types": ("taken", "types")}.items():
            self.assertEqual(namespace_problem(namespace), reason)
            with self.assertRaises(ValueError):
                validate_namespace(namespace)
        self.assertIsNone(namespace_problem("acme::motor"))

    def test_the_identity_a_device_sends(self):
        good = fake.identity("A-1", "\u0414\u0432\u0438\u0433\u0443\u043d", "", "")
        self.assertEqual(parse_identity(good), ("A-1", "\u0414\u0432\u0438\u0433\u0443\u043d", "", ""))
        for bad in (b"", good[:-1], good + b"\0", b"TID2" + good[4:], fake.identity(".."), fake.identity(""),
                    fake.identity(name="a\nb"), fake.identity(name="x" * 65)):
            self.assertIsNone(parse_identity(bad), bad)


class ExampleTests(unittest.TestCase):
    """run.py compiles and runs the text; here is which value it takes and what it never does."""

    def test_the_value_it_reads(self):
        for data, path in ((frozen("mixed"), "motor/Temperature"), (names.fixture("tree"), "adc/channel1/Gain"),
                           (frozen("empty"), None)):
            schema = load_schema(data)
            leaf = first_value(schema)
            self.assertEqual(leaf.path if leaf else None, path)
            for target in cli.TARGETS:
                made = example(schema, target)
                self.assertEqual((made["reads"], made["folder"]), (path, target))
                for never in (".write", ".call", "write<", "call<"):
                    self.assertNotIn(never, made["code"])

    def test_the_unit_follows_the_number(self):
        schema = load_schema(limits.device())
        self.assertIn('std::printf("adc/channel1/Gain = %g V/V\\n", result.value());', example(schema, "cpp")["code"])
        self.assertIn("console.log('adc/channel1/Gain =', gain.value, 'V/V');", example(schema, "ts")["code"])

    def test_a_name_that_javascript_keeps_for_itself(self):
        """Every reserved word of ECMAScript, in modules and strict code too."""
        words = """await break case catch class const continue debugger default delete do else enum export
            extends false finally for function if implements import in instanceof interface let new null package
            private protected public return static super switch this throw true try typeof var void while with
            yield""".split()
        schema = SimpleNamespace(field_limits=lambda endpoint: {})
        for word in words:
            for name in (word, word.capitalize(), word.upper()):
                leaf = SimpleNamespace(endpoint=SimpleNamespace(name=name, value_type=10), path="motor/" + name)
                with self.subTest(name=name), patch.object(example_module, "first_value", return_value=leaf):
                    self.assertNotIn(f"const {word} =", example(schema, "js")["code"])

    def test_the_namespace_is_a_path_in_the_include(self):
        text = example(load_schema(frozen("mixed"), "acme::motor"), "cpp")["code"]
        self.assertTrue(text.startswith("#include <acme/motor/ClientBindings.hpp>\n"))
        self.assertIn("`device` is acme::motor::client::Device", text)


class PlanTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.chosen = self.root / "generated"
        self.descriptor = self.root / "device/descriptor.bin"
        self.descriptor.parent.mkdir()
        self.device(names.fixture("tree"))

    def device(self, data, name="Motor drive"):
        self.descriptor.write_bytes(data)
        self.descriptor.with_name("identity.bin").write_bytes(fake.identity(name=name))

    def ask(self, *arguments):
        """One call as a window makes it; the answer, or the text without --json."""
        out, err = io.StringIO(), io.StringIO()
        with patch("sys.stdout", out), patch("sys.stderr", err):
            code = cli.main([str(argument) for argument in arguments])
        if "--json" not in arguments:
            return code, out.getvalue(), err.getvalue()
        self.assertEqual(err.getvalue(), "")
        answer = json.loads(out.getvalue())
        self.assertIn(answer["state"], answers.STATES)
        self.assertEqual(code, int("output" not in answer), answer)
        return answer

    def plan(self, *more, output=None):
        where = ("--output", output) if output else ("--output", self.chosen, "--inside")
        return self.ask("generate", self.descriptor, *where, "--plan", "--json", *more)

    def create(self, plan):
        made = self.ask(*plan["create"], "--json")
        self.assertEqual(made["state"], "created", made)
        self.assertEqual(made["facts"]["count"], plan["count"])
        # The rows were true: every file is what its row said.
        for row in plan["files"]:
            path = Path(plan["output"]) / row["path"]
            self.assertEqual(path.exists(), row.get("becomes", row["state"]) != "removed", row)
            if "kept_as" in row:
                self.assertTrue((Path(plan["output"]) / row["kept_as"]).is_file())
        return made

    def states(self, plan):
        return {row["path"].rpartition("/")[2]: row["state"] for row in plan["files"]}

    def test_a_new_folder_then_nothing_to_do(self):
        plan = self.plan()
        self.assertEqual(plan["state"], "new")
        self.assertEqual(plan["device"], {"id": "MD-0042", "name": "Motor drive", "model": "MD7", "firmware": "1.4.2"})
        self.assertEqual((plan["namespace"], plan["targets"], plan["from_folder"]), ("motor_drive", ["cpp"], False))
        self.assertEqual(plan["output"], str(self.chosen / "motor_drive"))
        self.assertEqual(set(self.states(plan).values()), {"new"})
        self.assertEqual((plan["files"][-1]["path"], len(plan["files"])), (plan["manifest"], plan["count"]))
        self.assertEqual(plan["examples"]["cpp"]["path"], str(self.chosen / "motor_drive" / "cpp"))
        self.assertFalse(self.chosen.exists(), "a plan writes nothing")
        self.assertFalse(self.create(plan)["facts"]["updated"])
        again = self.plan()
        self.assertEqual((again["state"], again["from_folder"]), ("up-to-date", True))
        self.assertEqual(set(self.states(again).values()), {"same"})
        self.assertNotIn("create", again)
        # The folder itself may be chosen too: no motor_drive in motor_drive.
        self.assertEqual(self.plan(output=self.chosen / "motor_drive")["state"], "up-to-date")
        self.chosen = self.chosen / "motor_drive"
        self.assertEqual(self.plan()["output"], str(self.chosen))

    def test_a_summary_for_the_window(self):
        self.assertEqual(self.plan()["summary"], {
            "fields": 5, "commands": 1, "services": 1, "groups": ["adc", "metrology"],
            "fingerprint": f"0x{load_schema(names.fixture('tree')).fingerprint:016x}"})

    def test_newer_firmware_of_the_same_device(self):
        self.device(limits.device(False))
        self.create(self.plan())
        self.device(limits.device())
        plan = self.plan()
        self.assertEqual((plan["state"], plan["facts"]), ("device-changed", {"new": 0, "gone": 0}))
        self.assertIn("updated", self.states(plan).values())
        self.assertTrue(self.create(plan)["facts"]["updated"])
        self.assertEqual(self.plan()["state"], "up-to-date")

    def test_other_languages_and_the_folders_own_choices(self):
        self.create(self.plan("--targets", "cpp,ts", "--namespace", "acme::motor", "--client-runtime",
                              "--structural-metadata", "--wire-editing"))
        same = self.plan()
        self.assertEqual((same["state"], same["targets"], same["namespace"]),
                         ("up-to-date", ["cpp", "ts"], "acme::motor"))
        fewer = self.plan("--targets", "cpp")
        self.assertEqual(fewer["state"], "options-changed")
        self.assertEqual(self.states(fewer)["client.ts"], "removed")
        self.assertIn("--structural-metadata", fewer["create"])
        self.assertIn("--wire-editing", fewer["create"])
        self.assertNotIn("--client-runtime", fewer["create"])  # Refused without a TypeScript or JavaScript part.
        self.create(fewer)
        self.assertEqual(self.plan()["state"], "up-to-date")

    def test_files_changed_by_hand(self):
        self.create(self.plan())
        code = self.chosen / "motor_drive/cpp/motor_drive"
        for name in ("Types.hpp", "Codec.hpp"):
            (code / name).write_text("// mine\n")
        plan = self.plan()
        self.assertEqual((plan["state"], plan["facts"]["count"]), ("changed-by-hand", 2))
        self.assertEqual([row["state"] for row in plan["files"][:3]], ["changed by hand", "changed by hand", "same"])
        self.assertEqual(plan["files"][0], {"path": "cpp/motor_drive/Codec.hpp", "state": "changed by hand",
                                            "becomes": "updated", "kept_as": "cpp/motor_drive/Codec.hpp.mine"})
        self.assertEqual(plan["create"][-1], "--keep-changed")
        refused = [argument for argument in plan["create"] if argument != "--keep-changed"]
        self.assertEqual(self.ask(*refused), (
            1, "", "telemetry_codegen: refusing to overwrite modified generated file: cpp/motor_drive/Codec.hpp\n"))
        self.assertEqual(self.ask(*refused, "--json")["state"], "changed-by-hand")
        self.create(plan)
        self.assertEqual((code / "Types.hpp.mine").read_text(), "// mine\n")
        (code / "Types.hpp").write_text("// mine again\n")
        self.assertEqual(self.plan()["files"][0]["kept_as"], "cpp/motor_drive/Types.hpp.mine2")

    def test_the_folder_of_another_device(self):
        self.create(self.plan())
        self.device(frozen("mixed"))
        plan = self.plan()
        self.assertEqual((plan["state"], plan["facts"]), ("another-device", {"known": 0, "names": 7}))
        self.assertEqual(plan["alternative"], {"output": str(self.chosen / "motor_drive_2"),
                                               "namespace": "motor_drive_2", "folder": "motor_drive_2"})
        own = self.plan("--namespace", plan["alternative"]["namespace"], output=plan["alternative"]["output"])
        self.assertEqual(own["state"], "new")
        self.create(own)
        # The next time the folder is found without a question.
        found = self.plan()
        self.assertEqual((found["state"], found["output"]), ("up-to-date", plan["alternative"]["output"]))
        self.device(names.fixture("tree"))
        self.assertEqual(self.plan()["output"], str(self.chosen / "motor_drive"))

    def test_a_name_that_is_no_folder_is_passed_over(self):
        self.create(self.plan())
        (self.chosen / "motor_drive_2").write_text("a file of the user's")
        self.device(frozen("mixed"))
        plan = self.plan()
        self.assertEqual((plan["state"], plan.get("alternative", {}).get("folder")),
                         ("another-device", "motor_drive_3"))

    def test_an_example_names_only_files_that_are_made(self):
        """`handles.js` and `handles.ts` come with --client-runtime alone."""
        self.assertEqual(list(self.plan("--targets", "cpp,js,ts")["examples"]), ["cpp"])
        plan = self.plan("--targets", "cpp,js,ts", "--client-runtime")
        self.assertEqual(sorted(plan["examples"]), ["cpp", "js", "ts"])
        for target in ("js", "ts"):
            self.assertIn(f"{target}/handles.{target}", [row["path"] for row in plan["files"]])

    def test_another_devices_folder_can_be_replaced(self):
        self.create(self.plan())
        self.device(frozen("mixed"))
        self.create(self.plan())
        self.assertEqual(self.plan()["state"], "up-to-date")

    def test_a_file_of_the_users_in_the_way(self):
        code = self.chosen / "motor_drive"
        for path, text in ((code / "cpp/motor_drive/Types.hpp", "mine"), (code / "manifest.json", "{}")):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            plan = self.plan()
            self.assertEqual(plan["state"], "file-in-the-way")
            self.assertEqual(plan["facts"], {"path": path.relative_to(code).as_posix(), "count": 1})
            self.assertNotIn("create", plan)
            path.unlink()
        (code / "cpp/motor_drive").rmdir()
        (code / "cpp/motor_drive").write_text("a file where a folder goes")
        self.assertEqual(self.plan()["facts"], {"path": "cpp/motor_drive", "count": 1})

    def test_choices_that_are_not_possible(self):
        plan = self.plan("--targets", "")
        self.assertEqual((plan["state"], plan["files"], plan["device"]["name"]), ("no-target", [], "Motor drive"))
        plan = self.plan("--namespace", "2motor")
        self.assertEqual((plan["state"], plan["facts"], plan["suggested_namespace"]),
                         ("bad-namespace", {"reason": "digit", "word": "2motor"}, "motor_drive"))
        answer = self.ask("generate", self.descriptor, "--plan", "--json", "--inside", "--output", "")
        self.assertEqual((answer["state"], answer["output"], answer["files"]), ("no-folder", "", []))

    def test_the_root_of_a_drive_is_chosen(self):
        """The code goes into a folder of its own there, so the root itself is no obstacle. It is only looked at."""
        drive = Path(self.root.anchor)
        plan = self.ask("generate", self.descriptor, "--output", drive, "--inside", "--plan", "--json")
        self.assertEqual((plan["state"], plan["output"]), ("new", str(drive / "motor_drive")), plan["facts"])
        self.assertEqual(self.plan(output=drive)["state"], "failed")

    def test_a_folder_that_cannot_be_used(self):
        """Who the device is, is told all the same."""
        (self.root / "file").write_text("mine")
        plan = self.plan(output=self.root / "file")
        self.assertEqual((plan["state"], plan["device"]["name"]), ("failed", "Motor drive"))
        self.assertEqual(plan["facts"]["reason"], "output must be a directory")
        self.assertNotIn("create", plan)

    def test_descriptions_that_cannot_be_used(self):
        good = names.fixture("tree")
        for data, state, detail in ((good[:6] + b"\2" + good[7:], "descriptor-newer", "header version/flags"),
                                    (good[:4] + b"\4" + good[5:], "descriptor-newer", "header version/flags"),
                                    (b"TDS4" + good[4:], "descriptor-newer", "magic"),
                                    (good[:6] + b"\0" + good[7:], "descriptor-older",
                                     "Descriptor v3.0 is not supported: this SDK reads descriptor v3.1 only"),
                                    (b"\x89PNG" + good[4:], "not-a-descriptor", "magic"),
                                    (b"", "not-a-descriptor", "descriptor budget"),
                                    (good[:-9], "descriptor-damaged", "total length"),
                                    (good[:-1] + b"\x7f", "descriptor-damaged", "fingerprint")):
            with self.subTest(state=state, detail=detail):
                self.descriptor.write_bytes(data)
                answer = self.plan()
                self.assertEqual((answer["state"], answer["detail"]), (state, detail))
                # The words of the design with the parser's own; without --plan the text stays as it was.
                text = self.ask("generate", self.descriptor, "--output", self.chosen, "--plan")[2]
                self.assertIn(f"({detail})", text)
                self.assertEqual(self.ask("generate", self.descriptor, "--output", self.chosen),
                                 (1, "", f"telemetry_codegen: {detail}\n"))
        self.descriptor.unlink()
        self.assertEqual(self.plan()["state"], "not-a-descriptor")

    def test_whose_the_file_is(self):
        self.assertEqual(device_of(self.descriptor)["name"], "Motor drive")
        self.descriptor.with_name("identity.bin").unlink()
        for name, expected in (("descriptor.bin", ""), ("Descriptor (2).bin", ""), ("descriptor-3.bin", ""),
                               ("Pump station.bin", "Pump station")):
            self.assertEqual(device_of(self.descriptor.with_name(name))["name"], expected)
        self.assertEqual(self.plan()["namespace"], "device_api")
        self.assertEqual(self.plan("--device-name", "Pump")["namespace"], "pump")
        self.descriptor.with_name("identity.bin").write_bytes(fake.identity(name=""))
        self.assertEqual(device_of(self.descriptor.with_name("Pump station.bin"))["name"], "")

    def create_with(self, act):
        plan = self.plan()
        WATCH.on(self.root / "generated", act)
        try:
            return self.ask(*plan["create"], "--json")
        finally:
            WATCH.off()

    def test_a_failure_while_creating_has_its_name(self):
        self.create(self.plan())
        self.device(frozen("mixed"), "Motor drive")

        def full(_, step):
            if step.grows:
                raise OSError(errno.ENOSPC, "No space left on device")

        def forbidden(_, step):
            raise PermissionError(errno.EACCES, "Access is denied")

        def held(_, step):
            cut.refuse_folder(self.chosen / "motor_drive")(0, step)
            if step.event == "os.rename" and step.paths[-1].endswith("Types.hpp"):
                raise PermissionError(errno.EACCES, "Access is denied")

        def broken(_, step):
            raise OSError(errno.EIO, "Input/output error")

        for act, state in ((full, "disk-full"), (forbidden, "not-permitted"), (held, "folder-held"),
                           (broken, "failed")):
            with self.subTest(state=state), patch.object(publication.time, "sleep"), \
                    patch.object(publication, "_move_over_open_file", return_value=False):
                answer = self.create_with(act)
                self.assertEqual((answer["state"], answer["facts"]["unchanged"]), (state, True), answer)
                self.assertEqual(answer["facts"]["output"], str(self.chosen / "motor_drive"))
        full_disk = self.create_with(full)["facts"]
        self.assertGreater(full_disk["need"], 10000)
        self.assertGreater(full_disk["free"], 0)

    def test_a_plan_finishes_what_a_stopped_update_began(self):
        self.create(self.plan())
        output = self.chosen / "motor_drive"
        self.device(frozen("mixed"))
        plan = self.plan()

        class Cut(BaseException):
            pass

        def stop(_, step):
            if step.event == "os.rename" and "backup" in step.paths[-1]:
                WATCH.act = lambda number, step: (_ for _ in ()).throw(Cut())

        # As a kill between the two renames: the folder is away, and nothing may tidy up after it.
        WATCH.on(self.root, stop)
        try:
            with self.assertRaises(Cut):
                cli.main(plan["create"])
        finally:
            WATCH.off()
        self.assertFalse(output.exists())
        self.assertEqual(self.plan()["state"], "another-device")
        self.assertTrue(output.exists())
        self.assertEqual([path.name for path in self.chosen.iterdir()], ["motor_drive"])

    def test_the_plan_for_a_person(self):
        code, text, _ = self.ask("generate", self.descriptor, "--plan", "--inside", "--output", self.chosen)
        self.assertEqual(code, 0)
        self.assertTrue(text.startswith(f"new: {self.chosen / 'motor_drive'}\n"))
        self.assertIn("  cpp/motor_drive/Types.hpp  new\n", text)

    def test_it_starts_by_its_path_from_any_folder(self):
        """As another program starts it: alone, away from the SDK, with a stranger's module in the way."""
        (self.root / "json.py").write_text("raise SystemExit('the wrong json')")
        said = subprocess.run([sys.executable, "-I", str(HERE.parents[1] / "tools/telemetry_codegen"), "generate",
                               str(self.descriptor), "--plan", "--json", "--client-runtime", "--targets", "js",
                               "--output", str(self.chosen)], capture_output=True, cwd=self.root)
        self.assertEqual((said.returncode, said.stderr), (0, b""))
        self.assertIn("js/client.js", [row["path"] for row in json.loads(said.stdout)["files"]])

    def test_the_answers_are_ascii_on_every_code_page(self):
        self.device(names.fixture("tree"), "\u0414\u0432\u0438\u0433\u0443\u043d")
        out = io.StringIO()
        with patch("sys.stdout", out):
            cli.main(["generate", str(self.descriptor), "--plan", "--json", "--inside", "--output", str(self.chosen)])
        self.assertTrue(out.getvalue().isascii())
        self.assertEqual(json.loads(out.getvalue())["device"]["name"], "\u0414\u0432\u0438\u0433\u0443\u043d")


if __name__ == "__main__":
    unittest.main()

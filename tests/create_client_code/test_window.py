"""The window in every state the generator can answer with, and its words against the table in its README.

No device, no port and no screen: small servers stand for the device, a troubled
generator for a full disk, and the window is on a desktop of its own
(desktop.py). Nothing presses a key or a mouse button; Tk's own calls do.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import ctypes
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import time
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.dont_write_bytecode = True
sys.path[:0] = [str(ROOT / "tools"), str(ROOT), str(ROOT / "tests/codegen"), str(HERE)]

import desktop  # noqa: E402

if __name__ == "__main__":
    desktop.run_on_own_desktop()

import tkinter as tk  # noqa: E402
from tkinter import ttk  # noqa: E402

import fake_device as fake  # noqa: E402
import limits  # noqa: E402
from create_client_code import script, words  # noqa: E402
from create_client_code.settings import Settings  # noqa: E402
from create_client_code.window import Window  # noqa: E402
from tools.telemetry_codegen import answers, cli, device_names, plan  # noqa: E402

GENERATOR = script.SCRIPT
MIXED, TREE = (bytes.fromhex((ROOT / "tests/core/descriptor" / (name + ".hex")).read_text())
               for name in ("mixed", "tree"))
# Seconds, on a computer that is busy with other work.
PATIENCE = 30


def table():
    """The README's rows as {(state, variant): (heading, words, buttons)}."""
    rows = {}
    for line in (ROOT / "tools/create_client_code/README.md").read_text(encoding="utf-8").splitlines():
        found = re.match(r"\| `([a-z-]+)`(?:, ([a-z-]+))? \|(.*)\|$", line)
        if found:
            rows[found[1], found[2] or ""] = [cell.strip() for cell in found[3].split("|")]
    return rows


TABLE = table()


def version(data, major, minor):
    return data[:4] + struct.pack("<HH", major, minor) + data[8:]


class Session:
    """A window with a folder of its own, and what a person would see and press in it."""

    def __init__(self, folder, scale=None):
        self.folder = Path(folder)
        self.settings = Settings(self.folder / "settings.json")
        self.settings.folder = str(self.folder / "generated")
        self.opened, self.copied, self.errors = [], [], []
        self.scale = scale
        self.open()

    def open(self):
        self.root = tk.Tk()
        if self.scale:
            self.root.tk.call("tk", "scaling", self.scale * 96 / 72)
        self.window = Window(self.root, self.settings, self.folder / "work")
        self.window.open_page = self.window.open_path = self.opened.append
        self.window.copy = self.copied.append
        self.root.report_callback_exception = lambda *error: self.errors.append(error)
        self.until(self.root.winfo_viewable)
        self.root.focus_force()
        self.root.update()

    def until(self, condition, seconds=PATIENCE):
        """Lets Tk work until something is so. Gives the longest time in which it did not."""
        end, longest = time.monotonic() + seconds, 0
        while not condition():
            before = time.monotonic()
            self.root.update()
            longest = max(longest, time.monotonic() - before)
            if self.errors:
                raise self.errors[0][1]
            if time.monotonic() > end:
                raise AssertionError("nothing happened: " + self.text())
            time.sleep(0.005)
        self.root.update()
        return longest

    def close(self):
        if not self.window.over:
            self.window.close()

    # ---- what is seen ----

    def seen(self, part=None):
        """Every widget that is on the screen, in reading order."""
        if part is None:
            self.root.update()
        for child in (part or self.root).winfo_children():
            if child.winfo_ismapped():
                yield child
                yield from self.seen(child)

    def text(self, part=None):
        return "\n".join(str(widget.cget("text")) for widget in self.seen(part)
                         if isinstance(widget, (ttk.Label, tk.Label)))

    def panel(self):
        """The heading, the words and the buttons of the message, or None."""
        self.root.update()
        parts = list(self.seen(self.window.notice if self.window.finish is None else self.window.finish))
        labels = [part.cget("text") for part in parts if type(part) is tk.Label]
        buttons = [part.cget("text") for part in parts if isinstance(part, ttk.Button)]
        return (labels[0], labels[1], buttons if self.window.finish is None else []) if labels else None

    def rows(self):
        return [tuple(self.window.table.item(row, "values")) for row in self.window.table.get_children()]

    def button(self, text):
        for widget in self.seen():
            if isinstance(widget, ttk.Button) and widget.cget("text") == text:
                return widget
        raise AssertionError(f"no button {text!r} in: " + self.text())

    # ---- what is done ----

    def press(self, text):
        button = self.button(text)
        assert button.instate(["!disabled"]), text + " cannot be pressed"
        button.invoke()

    def key(self, name, widget=None):
        (widget or self.root.focus_get()).event_generate(name)
        self.root.update()

    def settled(self):
        window = self.window
        self.until(lambda: not (window.reading or window.planning or window.creating or window.after_typing))

    def address(self, port, host="127.0.0.1"):
        self.window.kind.set("tcp")
        self.window.show_kind()
        self.window.address.set(host)
        self.window.port.delete(0, "end")
        self.window.port.insert(0, str(port))

    def read(self, port, host="127.0.0.1"):
        self.address(port, host)
        self.press("Read device")
        self.settled()

    def read_serial(self, port="COM3", baud="115200"):
        self.window.kind.set("serial")
        self.window.show_kind()
        self.window.serial.set(port)
        self.window.baud.set(baud)
        self.press("Read device")
        self.settled()

    def read_device(self, data=TREE, name="Motor drive", unit="MD-0042"):
        files = fake.Files({fake.DESCRIPTOR: data, fake.IDENTITY: fake.identity(unit, name)})
        with fake.server(fake.over_tcp(files)) as port:
            if self.window.view != "source":
                self.window.another_device()
            self.read(port)
        return port

    def open_file(self, data, name="descriptor.bin"):
        path = self.folder / name
        path.write_bytes(data)
        self.window.ask_file = lambda **_: str(path)
        self.window.kind.set("file")
        self.window.show_kind()
        self.press("Browse...") if self.window.view == "source" else None
        self.settled()
        return path

    def create(self):
        self.window.action.invoke()
        self.settled()

    def choose_folder(self, folder):
        self.window.folder.set(str(folder))
        self.settled()


class WindowCase(unittest.TestCase):
    made = set()
    scale = None

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.app = Session(self.folder, self.scale)
        self.addCleanup(self.app.close)
        self.window = self.app.window
        self.code = self.folder / "generated/motor_drive"

    def trouble(self, name):
        os.environ["TELEMETRY_TROUBLE"] = name
        script.SCRIPT = HERE / "troubled_generator.py"
        self.addCleanup(self.no_trouble)

    @staticmethod
    def no_trouble():
        script.SCRIPT = GENERATOR
        os.environ.pop("TELEMETRY_TROUBLE", None)

    def says(self, state, variant="", **facts):
        """The page shows the table's row for the state."""
        heading, text, buttons = (cell.format(**facts) if "{" in cell else cell for cell in TABLE[state, variant])
        WindowCase.made.add((state, variant))
        expected = [text for text in buttons.split(" / ") if text]
        if heading.startswith("in the page"):
            self.assertIsNone(self.app.panel() if self.window.finish is None else None)
            self.assertIn(text, self.app.text())
        else:
            self.assertEqual(self.app.panel()[:2], (heading, text))
            if state in ("device-changed", "up-to-date", "changed-by-hand"):
                self.assertEqual(self.app.panel()[2], [])
            else:
                self.assertEqual(self.app.panel()[2], expected)
                return
        for text in expected:
            self.assertTrue(self.app.button(text).instate(["!disabled"]), text)


class ReadingTests(WindowCase):
    def test_a_device_that_cannot_be_read(self):
        files = fake.Files({fake.DESCRIPTOR: TREE}, 100)
        for state, serve in (("device-busy", fake.closing), ("no-answer", fake.silent),
                             ("not-telemetry", fake.web_server),
                             ("no-descriptor", fake.over_tcp(fake.Files({"/other.bin": b"1"})))):
            with self.subTest(state=state), fake.server(serve) as port:
                self.app.read(port)
                self.says(state, "network" if (state, "network") in TABLE else "", host="127.0.0.1", port=port)
                self.assertIs(self.window.main, self.window.read_button["tcp"])
                self.assertIs(self.app.root.focus_lastfor(), self.window.address)
                self.assertTrue(self.window.action.instate(["disabled"]))
        self.app.press("See how")
        self.assertIn("DeviceFileConventions", self.app.opened[0])
        port = fake.free_port()
        self.app.read(port)
        self.says("nothing-on-port", host="127.0.0.1", port=port)
        self.app.read(5577, "motor..local")
        self.says("unknown-name", host="motor..local")
        with fake.server(fake.over_tcp(files, replies=4)) as port:
            self.app.read(port)
        size = f"{len(TREE) / 1024:.1f}"
        self.says("stopped", read=re.search(r"([\d.]+) of", self.app.panel()[1])[1], size=size)

    def test_a_serial_port(self):
        with fake.server(fake.silent) as port:
            self.app.read_serial(fake.serial_url(port))
            self.says("no-answer", "serial", port=fake.serial_url(port), baud="115,200")
        with fake.server(fake.babble) as port:
            self.app.read_serial(fake.serial_url(port), "9600")
            self.says("not-telemetry", "serial", baud="9,600")
        for name, state in (("port-in-use", "port-in-use"), ("port-missing", "port-missing"),
                            ("port-broken", "read-failed")):
            self.trouble(name)
            self.app.read_serial()
            self.says(state, port="COM3", reason="Cannot configure port, something went wrong.")
        self.no_trouble()
        files = fake.Files({fake.DESCRIPTOR: TREE, fake.IDENTITY: fake.identity()})
        with fake.server(fake.over_serial(files)) as port:
            self.app.read_serial(fake.serial_url(port))
        self.assertEqual(self.window.device_name.cget("text"), "Motor drive")

    def test_the_list_of_serial_ports(self):
        """Every port with its description; the only USB one is filled in."""
        self.trouble("none")
        self.window.kind.set("serial")
        self.window.show_kind()
        self.app.until(self.window.serial.get)
        self.assertEqual(self.window.serial.cget("values"),
                         ("COM3  USB Serial Device", "COM4  Standard Serial over Bluetooth link"))
        self.assertEqual((self.window.serial.get(), self.window.serial_port()), ("COM3  USB Serial Device", "COM3"))
        WindowCase.made.add(("ports", ""))

    def test_a_description_that_cannot_be_used(self):
        for state, data, facts in (("descriptor-newer", version(TREE, 3, 2), {"format": "3.2", "reads": "3.1"}),
                                   ("descriptor-older", version(TREE, 3, 0), {"format": "3.0", "reads": "3.1"})):
            with self.subTest(state=state):
                self.app.read_device(data)
                self.says(state, **facts)
        self.app.read_device(version(TREE, 3, 2))
        self.app.press("Open the download page")
        self.assertIn("/releases", self.app.opened[0])
        self.app.read_device(TREE[:100] + b"\xff" * 20 + TREE[120:])
        self.says("descriptor-damaged", "device")
        self.app.open_file(TREE[:-40])
        self.says("descriptor-damaged", "file")
        self.app.open_file(b"MZ" + bytes(600))
        self.says("not-a-descriptor")

    def test_cancel_answers_at_once(self):
        for serve, connect in ((fake.silent, self.app.address), ):
            with fake.server(serve) as port:
                connect(port)
                self.app.press("Read device")
                self.app.until(self.window.progress.winfo_ismapped)
                self.assertIn(f"Connecting to 127.0.0.1:{port}...", self.app.text())
                self.assertIs(self.app.root.focus_lastfor(), self.window.cancel_button["tcp"])
                process = next(iter(self.window.waiting)).process
                before = time.monotonic()
                self.app.press("Cancel")
                self.app.root.update()
                self.assertLess(time.monotonic() - before, 0.5)
                self.assertTrue(self.app.button("Read device").instate(["!disabled"]))
                self.assertFalse(self.window.waiting)
                self.assertIsNotNone(process.wait(5))

    def test_the_window_goes_on_while_a_device_is_slow(self):
        """0.7 s for each reply: the amount read is told, the time left too, and Tk never stops for long."""
        serve = fake.over_tcp(fake.Files({fake.DESCRIPTOR: MIXED, fake.IDENTITY: fake.identity()}, 100))

        def slowly(connection):
            class Slow:
                recv = connection.recv

                @staticmethod
                def sendall(data):
                    time.sleep(0.7)
                    connection.sendall(data)
            serve(Slow)
        with fake.server(slowly) as port:
            self.app.address(port)
            self.app.press("Read device")
            longest = self.app.until(lambda: " s left" in self.app.text())
            self.assertRegex(self.app.text(), r"Reading the device's description: \d\.\d of \d\.\d KB, about \d+ s left")
            self.key_escape()
        self.assertLess(longest, 0.5)
        self.assertIsNone(self.window.reading)

    def key_escape(self):
        self.app.key("<Escape>")

    def test_what_has_to_be_typed_first(self):
        self.app.press("Read device")
        self.assertIn(words.NO_ADDRESS, self.app.text())
        self.app.address("many", "127.0.0.1")
        self.app.press("Read device")
        self.assertIn(words.NO_PORT, self.app.text())
        self.assertIs(self.app.root.focus_lastfor(), self.window.port)
        self.assertFalse(self.window.waiting)


class FolderTests(WindowCase):
    def test_new_code(self):
        port = self.app.read_device()
        self.says("new", count=9)
        shown = self.app.text()
        for text in ("Motor drive", f"MD-0042, firmware 1.4.2, read from 127.0.0.1:{port}", "In " + str(self.code),
                     "from the device's name; for C++ only"):
            self.assertIn(text, shown)
        self.assertEqual(self.window.namespace.get(), "motor_drive")
        rows = self.app.rows()
        self.assertEqual(rows[0], (os.path.join("cpp", "motor_drive", "ClientBindings.hpp"), "new"))
        self.assertEqual(rows[-1], ("manifest.json", "new; the list of these files, keep it"))
        self.assertFalse(self.code.exists())
        self.assertIs(self.app.root.focus_lastfor(), self.window.action)
        WindowCase.made.add(("read", ""))

        self.app.create()
        self.says("created", count=9)
        self.assertEqual(len([path for path in self.code.rglob("*") if path.is_file()]), 9)
        self.assertEqual(self.window.path.get(), str(self.code / "cpp"))
        plan_now = json.loads(subprocess.run(
            [sys.executable, "-I", str(GENERATOR), "generate", self.window.descriptor, "--plan", "--json",
             "--output", str(self.code)], capture_output=True, check=True).stdout)
        self.assertEqual(self.window.code.get("1.0", "end-1c") + "\n", plan_now["examples"]["cpp"]["code"])
        self.app.press("Copy path")
        self.app.press("Copy code")
        self.assertEqual(self.app.copied, [str(self.code / "cpp"), plan_now["examples"]["cpp"]["code"].rstrip("\n")])
        self.app.press("Open folder")
        self.app.press("See the whole program")
        self.assertEqual(self.app.opened, [str(self.code), str(ROOT / "examples/static_client_tcp")])
        self.assertTrue(Path(self.app.opened[1]).is_dir())

    def test_the_same_device_again(self):
        self.app.read_device()
        self.app.create()
        self.app.read_device()
        self.assertIsNotNone(self.window.finish)
        self.says("up-to-date", count=9)
        self.assertIn("What to do next", self.app.text())
        self.app.press("Back")
        self.app.settled()
        self.says("up-to-date", count=9)
        # Another language: the files of the first go, and the list says so.
        self.window.languages["cpp"].set(False)
        self.window.languages["js"].set(True)
        self.window.language_changed()
        self.app.settled()
        self.says("options-changed", count=7)
        self.assertIn((os.path.join("cpp", "motor_drive", "Codec.hpp"), "removed"), self.app.rows())
        self.app.create()
        self.assertIn("7 files updated", self.app.text())
        self.assertIn("./js/handles.js", self.window.code.get("1.0", "end"))
        # The folder itself remembers what is in it.
        self.app.read_device()
        self.assertEqual([name for name, value in self.window.languages.items() if value.get()], ["js"])

    def test_two_languages_have_two_examples(self):
        self.app.read_device()
        self.window.languages["ts"].set(True)
        self.window.language_changed()
        self.app.settled()
        self.app.create()
        self.assertIn("#include", self.window.code.get("1.0", "end"))
        self.window.language.set("ts")
        next(part for part in self.app.seen() if part.winfo_class() == "TRadiobutton"
             and part.cget("text") == "TypeScript").invoke()
        self.assertIn("./ts/handles.js", self.window.code.get("1.0", "end"))
        self.assertEqual(self.window.path.get(), str(self.code / "ts"))

    def test_newer_firmware(self):
        # One struct of the limits device was given another name, one endpoint is gone.
        self.app.read_device(limits.device())
        self.app.create()
        schema = plan.load_schema(limits.device())
        manifest = json.loads((self.code / "manifest.json").read_text())
        symbols = manifest["generated_symbol_mapping"]["endpoints"]
        self.assertGreater(len(symbols), 8)
        for item, name in zip(symbols, ("old/One", *("" for _ in range(3)))):
            item["path"] = name or item["path"]
        del symbols[1:3]
        manifest["descriptor_sha256"] = "0" * 64
        (self.code / "manifest.json").write_text(json.dumps(manifest))
        self.app.read_device(limits.device())
        self.says("device-changed", name="Motor drive", new=3, gone=1, count=9)
        self.assertEqual(self.app.rows()[-1], ("manifest.json", "updated"))
        self.assertEqual(len(schema.endpoints), len(symbols) + 2)

    def test_files_changed_by_hand(self):
        self.app.read_device()
        self.app.create()
        for name in ("Types.hpp", "Codec.hpp"):
            (self.code / "cpp/motor_drive" / name).write_text("// mine\n")
        self.app.read_device()
        self.says("changed-by-hand", changed=2, count=9)
        self.assertEqual(self.app.rows()[1], (os.path.join("cpp", "motor_drive", "Types.hpp"),
                                              "updated; yours is kept as Types.hpp.mine"))
        # A stray Enter must not replace them.
        self.assertIs(self.app.root.focus_lastfor(), self.window.close_button)
        self.app.create()
        self.assertEqual((self.code / "cpp/motor_drive/Types.hpp.mine").read_text(), "// mine\n")

    def test_another_devices_folder(self):
        self.app.read_device(limits.device())
        self.app.create()
        known = plan.load_schema(TREE)
        names = {known.endpoint_path(item) for item in known.endpoints}
        old = plan.load_schema(limits.device())
        others = {old.endpoint_path(item) for item in old.endpoints}
        self.app.read_device(TREE)
        if len(names & others) > 1:
            self.says("another-device", known=len(names & others), names=len(others), name="Motor drive",
                      folder="motor_drive_2")
        self.assertEqual(self.app.panel()[2], ["Use motor_drive_2", "Replace it"])
        self.assertTrue(self.window.action.instate(["disabled"]))
        self.assertIs(self.app.root.focus_lastfor(), self.app.button("Use motor_drive_2"))
        self.app.press("Use motor_drive_2")
        self.app.settled()
        self.says("new", count=9)
        self.assertEqual(self.window.namespace.get(), "motor_drive_2")
        self.app.create()
        self.assertTrue((self.folder / "generated/motor_drive_2/cpp/motor_drive_2/Types.hpp").is_file())
        # The next time it is found there without being asked.
        self.app.read_device(TREE)
        self.says("up-to-date", count=9)

    def test_another_folder_cannot_be_taken_while_files_are_made(self):
        self.app.read_device(limits.device())
        self.app.create()
        self.app.read_device(TREE)
        self.trouble("slow")
        self.app.press("Replace it")
        self.app.press("Use motor_drive_2")
        self.app.settled()
        self.assertEqual(self.window.view, "finish")
        self.assertFalse((self.folder / "generated/motor_drive_2").exists())
        self.assertEqual(self.window.path.get(), str(self.code / "cpp"))

    def test_another_device_while_a_list_is_due(self):
        """The files are listed 300 ms after the last letter; that list is of a device the user has left."""
        self.app.read_device()
        self.window.namespace.set("left_behind")
        self.app.press("Another device")
        end = time.monotonic() + 0.6
        self.app.until(lambda: time.monotonic() > end)
        self.app.settled()
        self.assertEqual(self.window.view, "source")
        self.app.button("Read device")

    def test_a_file_in_the_way(self):
        path = self.code / "cpp/motor_drive/Types.hpp"
        path.parent.mkdir(parents=True)
        path.write_text("mine")
        self.app.read_device()
        self.says("file-in-the-way", path=os.path.join("cpp", "motor_drive", "Types.hpp"))
        self.assertTrue(self.window.action.instate(["disabled"]))
        self.window.ask_folder = lambda **_: str(self.folder / "elsewhere")
        self.app.press("Browse...")
        self.app.settled()
        self.says("new", count=9)

    def test_choices_that_are_not_possible(self):
        self.app.read_device()
        for variant, name in (("digit", "2motor"), ("cpp-word", "int"), ("letters", "motor-drive"),
                              ("js-word", "await"), ("underscore", "a__b"), ("taken", "telemetry"), ("empty", "")):
            with self.subTest(variant=variant):
                self.window.namespace.set(name)
                self.app.settled()
                self.says("bad-namespace", variant, word=name, suggested="motor_drive")
                self.assertTrue(self.window.action.instate(["disabled"]))
        self.app.press("Use motor_drive")
        self.app.settled()
        self.says("new", count=9)
        self.window.languages["cpp"].set(False)
        self.window.language_changed()
        self.app.settled()
        self.says("no-target")
        self.window.languages["cpp"].set(True)
        self.window.language_changed()
        self.app.choose_folder("")
        self.says("no-folder")

    def test_a_folder_that_cannot_be_used(self):
        """A file where the folder goes: the device is shown all the same, and another folder is taken."""
        (self.folder / "generated").write_text("")
        self.app.read_device()
        self.assertEqual(self.app.panel()[0], "The files could not be created")
        self.assertEqual(self.window.device_name.cget("text"), "Motor drive")
        self.app.choose_folder(self.folder / "elsewhere")
        self.says("new", count=9)


class CreatingTests(WindowCase):
    def test_every_failure_leaves_the_folder_and_can_be_tried_again(self):
        self.app.read_device()
        for trouble, state, facts in (
                ("full", "disk-full", None), ("forbidden", "not-permitted", {"folder": str(self.folder)}),
                ("broken", "failed", {"reason": "Input/output error"})):
            with self.subTest(state=state):
                self.trouble(trouble)
                self.app.create()
                if facts is None:
                    found = re.fullmatch(r"The code needs (\S+ [KM]B) and (\S+) has (\S+ [KM]B) free\..*",
                                         self.app.panel()[1])
                    self.assertTrue(found, self.app.panel())
                    facts = {"need": found[1], "disk": found[2], "free": found[3]}
                self.says(state, **facts)
                self.assertFalse(self.code.exists())
                self.assertEqual(self.window.action.cget("text"), "Create 9 files")
                self.no_trouble()
        self.app.create()
        self.says("created", count=9)

    def test_a_folder_another_program_holds(self):
        self.app.read_device()
        self.app.create()
        self.window.go_back()
        self.app.settled()
        self.window.namespace.set("drive")
        self.app.settled()
        kernel = desktop.declare(desktop.kernel32.CreateFileW, desktop.wintypes.HANDLE, desktop.wintypes.LPCWSTR,
                                 *(desktop.wintypes.DWORD,) * 2, ctypes.c_void_p, *(desktop.wintypes.DWORD,) * 2,
                                 ctypes.c_void_p)
        path = self.code / "cpp/motor_drive/Types.hpp"
        before = path.read_bytes()
        handle = kernel(str(path), 0x80000000, 0, None, 3, 0, None)
        try:
            self.app.create()
            self.says("folder-held")
        finally:
            desktop.declare(desktop.kernel32.CloseHandle, desktop.wintypes.BOOL, desktop.wintypes.HANDLE)(handle)
        self.assertEqual(path.read_bytes(), before)
        self.app.create()
        self.assertIn("files updated", self.app.text())

    def test_a_generator_that_says_nothing(self):
        self.app.read_device()
        self.trouble("no-answer-at-all")
        self.app.create()
        self.assertEqual(self.app.panel()[:2], ("The files could not be created", "the generator is not there."))

    def test_the_window_goes_on_while_files_are_made(self):
        self.app.read_device()
        self.trouble("slow")
        self.window.action.invoke()
        longest = self.app.until(lambda: "Creating the files..." in self.app.text())
        self.window.close()  # Not half way: it closes when they are made.
        self.assertFalse(self.window.over)
        longest = max(longest, self.app.until(lambda: self.window.creating is None))
        self.assertLess(longest, 0.5)
        self.assertTrue(self.window.over)
        self.assertTrue((self.code / "manifest.json").is_file())


class KeyboardTests(WindowCase):
    def test_enter_enter(self):
        """The second time: the program, Enter, Enter. A key that is still down from the first does nothing."""
        files = fake.Files({fake.DESCRIPTOR: TREE, fake.IDENTITY: fake.identity()})
        with fake.server(fake.over_tcp(files)) as port:
            self.app.address(port)
            self.window.focus_source()
            self.app.key("<KeyPress-Return>")
            self.app.key("<KeyPress-Return>")
            self.assertIsNotNone(self.window.reading)
            self.app.settled()
        self.app.key("<KeyPress-Return>")
        self.assertIsNone(self.window.creating)
        self.app.key("<KeyRelease-Return>")
        self.app.key("<KeyPress-Return>")
        self.assertIsNotNone(self.window.creating)
        self.app.key("<KeyRelease-Return>")
        self.app.settled()
        self.app.key("<KeyPress-Return>")
        self.assertEqual(self.app.opened, [str(self.code)])

    def test_the_order_of_tab(self):
        self.app.read_device()
        window, order = self.window, []
        part = window.first_choice
        while part not in order:
            order.append(part)
            part = part.tk_focusNext()
        names = [part.cget("text") if "text" in part.keys() else str(part) for part in order]
        start = names.index("Another device")
        names = names[start:] + names[:start]
        self.assertEqual(names, ["Another device", "Show them all", "C++", "TypeScript", "JavaScript",
                                 str(window.namespace_field), str(window.folder_field), "Browse...",
                                 str(window.table), "Create 9 files", "Close"])

    def test_the_focus_stays_where_the_user_is_typing(self):
        files = fake.Files({fake.DESCRIPTOR: TREE, fake.IDENTITY: fake.identity()})
        with fake.server(fake.over_tcp(files)) as port:
            self.app.address(port)
            self.app.press("Read device")
            self.window.folder_field.focus_set()
            self.window.folder.set(str(self.folder / "typed"))
            self.app.settled()
        self.assertIs(self.app.root.focus_lastfor(), self.window.folder_field)
        self.assertEqual(self.window.answer["output"], str(self.folder / "typed" / "motor_drive"))


class PageTests(WindowCase):
    def test_all_the_values(self):
        self.app.read_device()
        self.app.press("Show them all")
        self.app.until(lambda: self.window.values is not None and self.window.values.winfo_viewable())
        tables = [part for part in self.window.values.winfo_children() if isinstance(part, ttk.Treeview)]
        # No value of this device has decimals and no Command asks: no column for either.
        self.assertEqual([tables[0].heading(name, "text") for name in tables[0]["displaycolumns"]],
                         ["Path", "Type", "Access", "Unit", "Range", "Step", "Default"])
        self.assertTrue(all(tables[0].heading(name, "text") for name in tables[0]["columns"]), "a column without a heading")
        self.assertGreater(len(tables[0].get_children()), 3)
        self.app.key("<Escape>", tables[0])
        self.assertFalse(self.window.values.winfo_exists())

    def test_the_values_are_of_the_device_on_the_page(self):
        def tables():
            return [part for part in self.app.root.winfo_children() if isinstance(part, tk.Toplevel)]

        def rows(window):
            table, = (part for part in window.winfo_children() if isinstance(part, ttk.Treeview))
            return [table.item(row, "values") for row in table.get_children()]
        self.app.read_device()
        self.app.press("Show them all")
        self.app.press("Show them all")  # A double click.
        self.app.until(lambda: tables() and not self.window.waiting)
        self.assertEqual(len(tables()), 1)
        of_the_first = rows(tables()[0])
        self.app.press("Another device")
        self.assertEqual(tables(), [])
        self.app.read_device(limits.device(), "Meter", "M-1")
        self.app.press("Show them all")
        self.app.press("Another device")  # Before the answer came.
        self.app.read_device(limits.device(), "Meter", "M-1")
        self.assertEqual(tables(), [])
        self.app.press("Show them all")
        self.app.until(lambda: tables() and not self.window.waiting)
        # This one has values with decimals and Commands that ask: a column for each, with its heading.
        table, = (part for part in tables()[0].winfo_children() if isinstance(part, ttk.Treeview))
        self.assertEqual([table.heading(name, "text") for name in table["displaycolumns"]][-3:],
                         ["Default", "Decimals", "Ask"])
        self.assertEqual(tables()[0].title(), "Meter")
        self.assertNotEqual(rows(tables()[0]), of_the_first)

    def test_the_bar_never_leaves_a_low_screen(self):
        """490 px of height, as 1920 x 1080 at 200 % leaves; a name of 64 letters; a path of 200."""
        px = self.window.px
        self.window.root.minsize(1, 1)
        self.window.room = lambda _: (0, 0, px(1000), px(490 + 40))

        def low():
            self.app.root.geometry(f"{px(600)}x{px(490)}")
            self.app.root.update()
            self.window.fit()
            self.app.root.update()
            bar, bottom = self.window.bar, self.app.root.winfo_height()
            self.assertEqual(self.app.root.winfo_height(), px(490))
            self.assertLessEqual(bar.winfo_y() + bar.winfo_height(), bottom)
            self.assertGreaterEqual(bar.winfo_height(), bar.winfo_reqheight())
        with fake.server(fake.closing) as port:
            self.app.read(port)
        low()
        self.assertFalse(self.window.files.winfo_ismapped())
        self.assertLessEqual(self.window.choices.winfo_y() + self.window.choices.winfo_height(),
                             self.window.form.winfo_height())
        name = "Main circulation pump of the second heating loop, east building 7"[:64]
        deep = self.folder / ("a" * 60) / ("b" * 60)
        self.window.folder.set(str(deep))
        self.app.read_device(TREE, name)
        low()
        self.assertEqual(self.window.device_name.cget("text"), name)
        inner = self.window.table.winfo_height() - self.window.look.row
        self.assertGreaterEqual(inner, 3 * self.window.look.row - px(4))
        self.assertTrue(self.window.table.winfo_ismapped())

    def test_what_is_remembered(self):
        port = self.app.read_device()
        self.app.choose_folder(self.folder / "motor code")
        self.window.languages["js"].set(True)
        self.window.language_changed()
        self.app.settled()
        self.app.create()
        # Another device in another folder.
        self.app.read_device(limits.device(), "Meter", "M-1")
        self.assertEqual([name for name, value in self.window.languages.items() if value.get()], ["cpp", "js"])
        self.app.choose_folder(self.folder / "meter code")
        self.app.create()
        self.app.close()
        self.app.settings = Settings(self.app.settings.path)
        self.app.open()
        self.window = self.app.window
        self.assertEqual(self.window.address.get(), "127.0.0.1")
        self.assertNotEqual(self.window.port.get(), str(port))
        self.assertEqual(self.window.folder.get(), str(self.folder / "meter code"))
        self.app.read_device()
        self.assertEqual(self.window.folder.get(), str(self.folder / "motor code"))

    def test_a_damaged_memory_is_as_good_as_none(self):
        path = self.app.settings.path
        half = '{"source": "serial", "addresses": [["10.0.0.2", "55'
        for stored in (b"", b"\xff\xfe\x00", half.encode(), b"[]", b"7", b"[" * 100_000, b'{"addresses": [["one"]]}',
                       b'{"source": "wire", "addresses": 5, "port": null, "baud": 9600, "file": [], "folder": {}, '
                       b'"folders": {"M-1": 3}, "languages": "cpp"}', b'{"languages": ["cobol"]}', b'{"languages": []}',
                       b'{"folder": "a\\u0000b"}', b'{"folder": "\\ud800", "addresses": [["\\ud800", "\\ud800"]]}'):
            with self.subTest(stored=stored[:60]):
                self.app.close()
                path.write_bytes(stored)
                self.app.settings = Settings(path)
                self.app.open()
                self.window = self.app.window
                self.assertEqual(self.window.view, "source")
                self.assertEqual(self.window.kind.get(), "tcp")
                self.app.read_device()
                self.app.choose_folder(self.folder / "code")
                self.assertTrue(self.window.action.instate(["!disabled"]), self.app.text())
        self.app.create()
        self.assertEqual(Settings(path).folder, str(self.folder / "code"))


class WordsTests(unittest.TestCase):
    """One generator: what the window knows is what the generator can say, no more and no less."""

    def test_the_names_are_the_generators(self):
        self.assertEqual(set(words.SAYS), set(answers.STATES))
        self.assertEqual({state for state, _ in TABLE}, set(answers.STATES))
        self.assertEqual(set(words.ROWS), set(plan.ROW_STATES))
        self.assertEqual(set(words.NAMESPACE), set(device_names.REASONS))
        self.assertEqual({variant for state, variant in TABLE if state == "bad-namespace"}, set(device_names.REASONS))
        self.assertEqual({name for name, _ in words.LANGUAGES}, set(cli.TARGETS))

    def test_no_other_name_is_in_the_window(self):
        code = (ROOT / "tools/create_client_code/window.py").read_text(encoding="utf-8")
        named = re.findall(r'state"?\]? (?:==|!=) "([^"]+)"', code) + re.findall(
            r'"([^"]+)"', re.search(r"^AGAIN = \((.*)\)$", code, re.MULTILINE)[1])
        self.assertGreater(len(named), 5)
        self.assertLessEqual(set(named), set(answers.STATES))

    def test_zz_every_row_of_the_table_was_made(self):
        """Last by its name and its class's: the tests above have made each state for real."""
        if len(WindowCase.made) > 5:  # Not when a single test is asked for.
            self.assertEqual(WindowCase.made, set(TABLE))


if __name__ == "__main__":
    unittest.main(verbosity=2)

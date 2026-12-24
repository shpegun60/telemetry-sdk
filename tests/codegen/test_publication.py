"""An update of an output folder that is cut at any step loses nothing and repairs itself.

The folder of these tests has a file of every kind: updated, the same, new,
removed, changed by hand, and one of the user's own. cut.py stops a real
process before each of its steps, in both ways an update can go. Then the
folder holds whole files only, and the next run - whatever it is - brings it to
exactly the old files or exactly the new ones, with nothing left beside it.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from concurrent.futures import ThreadPoolExecutor
import copy
import errno
import hashlib
import itertools
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.path[:0] = [path for path in (str(HERE.parents[1]), str(HERE)) if path not in sys.path]

import cut  # noqa: E402
from tools.telemetry_codegen import cli, publication  # noqa: E402

WATCH = cut.Watch()
WAYS = ("folder", "files")
HAND = "// written by hand\n"


def generated(files):
    data = {name: text.encode("utf-8") for name, text in files.items()}
    manifest = {"format": cli.FORMAT, "generated_files": {
        name: hashlib.sha256(content).hexdigest() for name, content in sorted(data.items())}}
    return {**data, cli.MANIFEST: (json.dumps(manifest, sort_keys=True) + "\n").encode()}


OLD = generated({"cpp/gone.hpp": "removed before others change\n",
                 "cpp/motor/Types.hpp": "old types\n", "cpp/motor/Codec.hpp": "old codec\n",
                 "cpp/motor/Same.hpp": "same\n", "js/gone/device.js": "removed\n"})
NEW = generated({"cpp/motor/Types.hpp": "new types\n", "cpp/motor/Codec.hpp": "new codec\n",
                 "cpp/motor/Same.hpp": "same\n", "ts/device.ts": "new file\n"})
OWN = {"notes.txt": b"the user's\n", "cpp/motor/mine.cpp": b"the user's too\n"}


def tree(folder):
    return {path.relative_to(folder).as_posix(): path.read_bytes()
            for path in folder.rglob("*") if path.is_file()}


def link(path, target):
    """A folder that is somewhere else, made without any right of an administrator."""
    if os.name == "nt":
        import _winapi
        _winapi.CreateJunction(str(target), str(path))
    else:
        path.symlink_to(target, target_is_directory=True)


def folders(folder):
    return {path.relative_to(folder).as_posix() for path in folder.rglob("*") if path.is_dir()}


class Case:
    """A folder with the old files, one of them changed by hand, and what an update makes of it."""

    def __init__(self, root):
        self.output = root / "motor"
        cli.publish(OLD, self.output)
        for name, data in OWN.items():
            (self.output / name).write_bytes(data)
        (self.output / "cpp/motor/Codec.hpp").write_text(HAND, encoding="utf-8", newline="\n")
        self.old = tree(self.output)
        self.old_folders = folders(self.output)
        self.new = {**NEW, **OWN, "cpp/motor/Codec.hpp.mine": HAND.encode()}

    def at(self, root):
        """The same expectations for a copy of the folder."""
        result = copy.copy(self)
        result.output = root / self.output.name
        return result


class CutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        """One stopped process for each step of each way; every test works on copies of what it left."""
        temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temporary.cleanup)
        cls.root = Path(temporary.name).resolve()
        cls.cuts = []
        for way in WAYS:
            steps = int(cls.run_cut(cls.case(way + "-count"), way, 0, "count").stdout)
            cls.cuts += [(way, step, how) for step in range(1, steps + 1) for how in ("kill", "half")]

        def stop(cut_at):
            way, step, how = cut_at
            case = cls.case(f"{way}-{step}-{how}")
            stopped = cls.run_cut(case, way, step, how)
            assert stopped.returncode != 0 and not stopped.stderr, (cut_at, stopped)
            return case

        with ThreadPoolExecutor(4) as pool:
            cls.stopped = dict(zip(cls.cuts, pool.map(stop, cls.cuts)))

    @classmethod
    def case(cls, name):
        root = cls.root / name
        root.mkdir()
        return Case(root)

    @staticmethod
    def run_cut(case, way, step, how):
        plan = case.output.parent.with_suffix(".json")
        plan.write_text(json.dumps({"output": str(case.output), "way": way, "keep_changed": True,
                                    "files": {name: data.decode() for name, data in NEW.items()}}), encoding="utf-8")
        return subprocess.run([sys.executable, str(HERE / "cut.py"), str(plan), str(step), how],
                              capture_output=True, text=True)

    def copy_of(self, case, name):
        shutil.copytree(case.output.parent, self.root / name)
        return case.at(self.root / name)

    def assert_whole(self, case):
        """What a user finds after the cut, before anything runs again."""
        if case.output.exists():
            there = tree(case.output)
            for name, data in there.items():
                self.assertIn(data, (case.old.get(name), case.new.get(name)), name)
            for name in case.old.keys() & case.new.keys():
                self.assertIn(name, there)
            for name, data in OWN.items():
                self.assertEqual(there[name], data)
            self.assertIn(HAND.encode(), there.values())
        else:
            # Between the two renames: the old folder stands beside, complete.
            backup, = case.output.parent.glob(".telemetry-codegen-backup-*")
            self.assertEqual(tree(backup), case.old)

    def assert_settled(self, case):
        self.assertEqual([path.name for path in case.output.parent.iterdir()], [case.output.name])
        there = tree(case.output)
        self.assertIn(there, (case.old, case.new))
        if there == case.old:
            self.assertEqual(folders(case.output), case.old_folders)
        return there == case.new

    def test_a_process_stopped_at_every_step(self):
        ends = {way: set() for way in WAYS}
        for (way, step, how), stopped in self.stopped.items():
            with self.subTest(way=way, step=step, how=how):
                self.assert_whole(stopped)
                # The next run may only look, as a plan does, or make the files.
                looked = self.copy_of(stopped, f"look-{way}-{step}-{how}")
                publication.recover(looked.output)
                ends[way].add(self.assert_settled(looked))
                made = self.copy_of(stopped, f"make-{way}-{step}-{how}")
                cli.publish(NEW, made.output, keep_changed=True)
                self.assertTrue(self.assert_settled(made))
        # Both ends are seen: an early cut is undone, a late one is finished.
        self.assertEqual(ends, {way: {False, True} for way in WAYS})
        for way in WAYS:
            self.assertGreater(sum(cut_at[0] == way for cut_at in self.cuts), 60)

    def test_a_repair_that_is_stopped_itself(self):
        pictures = 0
        for (way, step, how), stopped in self.stopped.items():
            if how == "half":
                continue
            case = self.copy_of(stopped, f"repair-{way}-{step}")
            states = []

            def picture(number, _):
                states.append(self.copy_of(case, f"again-{way}-{step}-{number}"))

            WATCH.on(case.output.parent, picture)
            try:
                publication.recover(case.output)
            finally:
                WATCH.off()
            self.assert_settled(case)
            for again in states:  # What a second cut before each step of the repair leaves.
                with self.subTest(way=way, step=step):
                    self.assert_whole(again)
                    publication.recover(again.output)
                    self.assert_settled(again)
                shutil.rmtree(again.output.parent)
            pictures += len(states)
        self.assertGreater(pictures, 200)

    def update_with(self, case, way, wrong):
        """Run the update in this process while `wrong` makes some of its steps fail."""
        refuse = cut.refuse_folder(case.output) if way == "files" else lambda number, step: None

        def act(number, step):
            wrong(number, step)
            refuse(number, step)

        WATCH.on(case.output.parent, act)
        try:
            cli.publish(NEW, case.output, keep_changed=True)
        except OSError as error:
            return error
        finally:
            WATCH.off()
        return None

    def test_a_step_that_fails_is_undone_at_once(self):
        for way in WAYS:
            step, undone = 0, 0
            while True:
                step += 1
                case = self.case(f"fail-{way}-{step}")

                def wrong(number, _):
                    if number == step:
                        raise OSError(errno.EIO, "simulated")

                error = self.update_with(case, way, wrong)
                finished = self.assert_settled_or_pending(case)
                if error is not None:
                    self.assertFalse(finished)
                    self.assertTrue(error.unchanged)
                    undone += 1
                if WATCH.count < step:
                    break
            self.assertGreater(undone, 15)

    def assert_settled_or_pending(self, case):
        """Leftovers may stay when even their deletion fails; the files may not be mixed, ever."""
        there = tree(case.output)
        self.assertIn(there, (case.old, case.new))
        publication.recover(case.output)
        self.assertEqual(self.assert_settled(case), there == case.new)
        return there == case.new

    def test_a_full_disk(self):
        for way in WAYS:
            full = 0
            for start in range(1, 200):
                case = self.case(f"full-{way}-{start}")

                def wrong(number, step):
                    if number >= start and step.grows:
                        raise OSError(errno.ENOSPC, "No space left on device")

                error = self.update_with(case, way, wrong)
                if error is None:
                    self.assertEqual(tree(case.output), case.new)
                    break
                self.assertEqual(error.errno, errno.ENOSPC)
                self.assertTrue(error.unchanged)
                self.assertEqual(tree(case.output), case.old)
                self.assertEqual(folders(case.output), case.old_folders)
                full += 1
            self.assertGreater(full, 8)

    def test_a_locked_file(self):
        for name in ("cpp/motor/Types.hpp", "js/gone/device.js", cli.MANIFEST):
            case = self.case(name.replace("/", "-"))

            def wrong(_, step):
                if (step.event in ("os.rename", "os.remove") and
                        os.path.normcase(str(case.output / name)) in map(os.path.normcase, step.paths)):
                    raise PermissionError(errno.EACCES, "in use", str(case.output / name))

            with patch.object(publication.time, "sleep"), \
                    patch.object(publication, "_move_over_open_file", return_value=False):
                error = self.update_with(case, "files", wrong)
            self.assertTrue(error.replacing)
            self.assertTrue(error.unchanged)
            self.assertFalse(self.assert_settled(case))

    def test_a_file_the_user_saves_after_the_cut_is_kept(self):
        for (way, step, how), stopped in self.stopped.items():
            if how == "half" or not stopped.output.exists():
                continue
            with self.subTest(way=way, step=step):
                case = self.copy_of(stopped, f"save-{way}-{step}")
                saved = case.output / "cpp/motor/Types.hpp"
                saved.write_bytes(b"saved after the cut\n")
                publication.recover(case.output)
                self.assertEqual(saved.read_bytes(), b"saved after the cut\n")
                cli.publish(NEW, case.output, keep_changed=True)
                kept = {name: data for name, data in tree(case.output).items() if publication.KEPT in name}
                self.assertIn(b"saved after the cut\n", kept.values())
                self.assertIn(HAND.encode(), kept.values())

    def test_a_file_that_takes_the_name_of_the_copy_after_the_cut(self):
        """The version changed by hand goes away only when its copy stands beside it."""
        copy_name, other = "cpp/motor/Codec.hpp.mine", b"another file of the user's\n"
        looked = 0
        for (way, step, how), stopped in self.stopped.items():
            if how == "half" or not stopped.output.exists():
                continue
            with self.subTest(way=way, step=step):
                case = self.copy_of(stopped, f"taken-{way}-{step}")
                (case.output / copy_name).write_bytes(other)
                if HAND.encode() not in tree(case.output).values():
                    continue  # Its copy stood there already, and the user has written over it.
                looked += 1
                publication.recover(case.output)
                self.assertIn(HAND.encode(), tree(case.output).values())
                cli.publish(NEW, case.output, keep_changed=True)
                there = tree(case.output)
                self.assertIn(HAND.encode(), there.values())
                self.assertEqual(there[copy_name], other)
                self.assertEqual(there["cpp/motor/Codec.hpp"], NEW["cpp/motor/Codec.hpp"])
        self.assertGreater(looked, 40)

    def lock(self, case, name, before=lambda: None):
        """Another program holds one file of the folder; `before` is what happens just then."""
        def act(_, step):
            if (step.event in ("os.rename", "os.remove") and
                    os.path.normcase(str(case.output / name)) in map(os.path.normcase, step.paths)):
                before()
                raise PermissionError(errno.EACCES, "in use", str(case.output / name))
        return act

    def test_a_file_saved_and_another_locked_after_the_cut(self):
        """The update is taken back, but not the copy: the file it was made of is not as before."""
        saved, looked = b"the new file, changed by the user\n", 0
        for (way, step, how), stopped in self.stopped.items():
            changed = stopped.output / "cpp/motor/Codec.hpp"
            if how == "half" or not changed.exists() or changed.read_bytes() == HAND.encode():
                continue  # Saving would replace the version changed by hand, by the user's own will.
            for name in ("cpp/motor/Types.hpp", "js/gone/device.js", "ts/device.ts", cli.MANIFEST):
                with self.subTest(way=way, step=step, locked=name):
                    case = self.copy_of(stopped, f"locked-{way}-{step}-{name.replace('/', '-')}")
                    (case.output / "cpp/motor/Codec.hpp").write_bytes(saved)
                    WATCH.on(case.output.parent, self.lock(case, name))
                    try:
                        with patch.object(publication.time, "sleep"), \
                                patch.object(publication, "_move_over_open_file", return_value=False):
                            publication.recover(case.output)
                    except publication.FolderHeld:
                        pass  # It could not go back either; the next run tries again.
                    finally:
                        WATCH.off()
                    for _ in range(2):  # As it was left, and after a run that nothing hinders.
                        there = tree(case.output).values()
                        self.assertIn(HAND.encode(), there)
                        self.assertIn(saved, there)
                        cli.publish(NEW, case.output, keep_changed=True)
                    looked += 1
        self.assertGreater(looked, 40)

    def test_a_repair_that_went_back_and_was_stopped(self):
        """The next run goes on from any step of it, even when the disk was too full to note that it goes back."""
        pictures = 0
        for (way, step, how), stopped in self.stopped.items():
            if way == "folder" or how == "half" or not list(stopped.output.parent.glob(".telemetry-codegen-copies-*")):
                continue
            for name, full in itertools.product(("cpp/motor/Types.hpp", cli.MANIFEST), (False, True)):
                case = self.copy_of(stopped, f"back-{step}-{name.replace('/', '-')}-{full}")
                states, met = [], []
                held = self.lock(case, name, lambda: met.append(True))

                def act(number, change):
                    if met:
                        states.append(self.copy_of(case, f"stopped-{case.output.parent.name}-{len(states)}"))
                    if met and full and change.grows and change.paths[0].endswith(".journal"):
                        raise OSError(errno.ENOSPC, "No space left on device")
                    held(number, change)

                WATCH.on(case.output.parent, act)
                try:
                    with patch.object(publication.time, "sleep"), \
                            patch.object(publication, "_move_over_open_file", return_value=False):
                        publication.recover(case.output)
                except publication.FolderHeld:
                    pass
                finally:
                    WATCH.off()
                for again in (*states, case):
                    with self.subTest(step=step, locked=name, full=full, state=again.output.parent.name):
                        with patch.object(publication.time, "sleep"):
                            publication.recover(again.output)
                        self.assert_settled(again)
                    shutil.rmtree(again.output.parent)
                pictures += len(states)
        self.assertGreater(pictures, 60)

    def test_what_the_user_deletes_while_it_goes_back(self):
        """A file that is back in its place has no copy: deleted since, it is gone, and holds nothing up."""
        waiting = 0
        for (way, step, how), stopped in self.stopped.items():
            if way == "folder" or how == "half" or not list(stopped.output.parent.glob(".telemetry-codegen-copies-*")):
                continue
            for deleted in ("", "cpp/gone.hpp", "js/gone/device.js"):
                with self.subTest(step=step, deleted=deleted or "the folder"):
                    case = self.copy_of(stopped, f"deleted-{step}-{deleted.replace('/', '-')}")
                    # The first stops the way forward, the second the way back, near its end.
                    locks = [self.lock(case, name) for name in (cli.MANIFEST, "ts/device.ts")]
                    WATCH.on(case.output.parent, lambda *change: [lock(*change) for lock in locks])
                    try:
                        with patch.object(publication.time, "sleep"), \
                                patch.object(publication, "_move_over_open_file", return_value=False):
                            publication.recover(case.output)
                        continue
                    except publication.FolderHeld:
                        waiting += 1
                    finally:
                        WATCH.off()
                    if deleted:
                        (case.output / deleted).unlink(missing_ok=True)
                    else:
                        shutil.rmtree(case.output)
                    with patch.object(publication.time, "sleep"):
                        publication.recover(case.output)
                        cli.publish(NEW, case.output, keep_changed=True)
                    self.assertEqual([path.name for path in case.output.parent.iterdir()], [case.output.name])
                    self.assertLessEqual(NEW.items(), tree(case.output).items())
        self.assertGreater(waiting, 10)

    def test_a_folder_linked_in_after_the_cut(self):
        """What is behind the link is not the generator's: nothing there changes, and the repair waits."""
        refused = 0
        for (way, step, how), stopped in self.stopped.items():
            if how == "half" or not (stopped.output / "cpp").is_dir():
                continue
            with self.subTest(way=way, step=step):
                case = self.copy_of(stopped, f"linked-{way}-{step}")
                inside, outside = case.output / "cpp", self.root / f"outside-{way}-{step}"
                os.rename(inside, outside)
                link(inside, outside)
                there = tree(outside)
                try:
                    publication.recover(case.output)
                except ValueError as error:
                    self.assertIn("symlinks or junctions", str(error))
                    refused += 1
                with self.assertRaisesRegex(ValueError, "symlinks or junctions"):
                    cli.publish(NEW, case.output, keep_changed=True)
                self.assertEqual(tree(outside), there)
                os.rmdir(inside) if os.name == "nt" else inside.unlink()
                os.rename(outside, inside)
                cli.publish(NEW, case.output, keep_changed=True)
                self.assertTrue(self.assert_settled(case))
        self.assertGreater(refused, 20)

    def test_a_file_saved_while_the_update_runs(self):
        saved, case = b"saved in between\n", self.case("saved-in-between")
        changed = case.output / "cpp/motor/Codec.hpp"
        with patch.object(publication.time, "sleep"), \
                patch.object(publication, "_move_over_open_file", return_value=False):
            error = self.update_with(case, "files", self.lock(
                case, "cpp/motor/Types.hpp", lambda: changed.write_bytes(saved)))
        self.assertIsInstance(error, PermissionError)
        self.assertFalse(error.unchanged)
        self.assertEqual(changed.read_bytes(), saved)
        self.assertIn(HAND.encode(), tree(case.output).values())

    def test_what_two_updates_could_not_remove_goes_later(self):
        case = self.case("leftovers")
        with patch.object(publication, "_remove_tree", return_value=False):
            cli.publish(NEW, case.output, keep_changed=True)
            cli.publish(OLD, case.output, keep_changed=True)
        beside = [path.name for path in case.output.parent.iterdir() if path.is_dir() and path != case.output]
        self.assertGreater(len(beside), 1)
        cli.publish(NEW, case.output, keep_changed=True)
        self.assertEqual([path.name for path in case.output.parent.iterdir()], [case.output.name])

    def test_a_second_run_at_the_same_time_is_refused(self):
        case = self.case("two")
        with publication.Journal.locked(case.output):
            with patch.object(publication.time, "sleep"):
                with self.assertRaisesRegex(publication.FolderHeld, "another run"):
                    cli.publish(NEW, case.output, keep_changed=True)
        self.assertEqual(tree(case.output), case.old)

    def test_a_journal_from_elsewhere_deletes_nothing(self):
        case = self.case("foreign")
        beside = case.output.parent / "beside.txt"
        beside.write_text("keep")
        for text in ("", "nonsense\n", "[]\n", json.dumps({"format": publication.JOURNAL, "token": "../../x",
                                                         "files": {}, "folders": []}) + "\n",
                     json.dumps({"format": publication.JOURNAL, "token": "0" * 12, "files": {}, "folders": [],
                                 "left": ["/../../beside.txt"]}) + '\n{"next": "clean"}\n',
                     json.dumps({"format": publication.JOURNAL, "token": "0" * 12, "folders": [],
                                 "files": {"../beside.txt": [None, hashlib.sha256(b"keep").hexdigest()]}})
                     + '\n{"next": "files"}\n{"next": "undo"}\n'):
            publication.Journal.path_of(case.output).write_text(text)
            publication.recover(case.output)
            self.assertEqual(beside.read_text(), "keep")
            self.assertEqual(tree(case.output), case.old)
            self.assertFalse(publication.Journal.path_of(case.output).exists())


class KeepTests(unittest.TestCase):
    def test_every_version_of_the_user_stays(self):
        with tempfile.TemporaryDirectory() as temporary:
            case = Case(Path(temporary))
            with self.assertRaisesRegex(
                    ValueError, "refusing to overwrite modified generated file: cpp/motor/Codec.hpp"):
                cli.publish(NEW, case.output)
            self.assertEqual(tree(case.output), case.old)
            cli.publish(NEW, case.output, keep_changed=True)
            self.assertEqual(tree(case.output), case.new)
            changed = case.output / "cpp/motor/Codec.hpp"
            changed.write_bytes(b"second\n")
            cli.publish(NEW, case.output, keep_changed=True)
            changed.write_bytes(b"third\n")
            cli.publish(OLD, case.output, keep_changed=True)
            there = tree(case.output)
            self.assertEqual([there["cpp/motor/Codec.hpp" + kept] for kept in ("", ".mine", ".mine2", ".mine3")],
                             [b"old codec\n", HAND.encode(), b"second\n", b"third\n"])

    def test_a_folder_of_that_name_is_the_users_too(self):
        """Copied to the name of a folder, a file would land inside it, over what is there."""
        for way in WAYS:
            with self.subTest(way=way), tempfile.TemporaryDirectory() as temporary:
                case = Case(Path(temporary).resolve())
                folder = case.output / "cpp/motor/Codec.hpp.MINE"
                folder.mkdir()
                (folder / "Codec.hpp").write_bytes(b"something else\n")
                (case.output / "cpp/motor/Codec.hpp.mine2").mkdir()
                WATCH.on(case.output.parent, cut.refuse_folder(case.output) if way == "files" else lambda *_: None)
                try:
                    cli.publish(NEW, case.output, keep_changed=True)
                finally:
                    WATCH.off()
                there = tree(case.output)
                self.assertEqual(there["cpp/motor/Codec.hpp.MINE/Codec.hpp"], b"something else\n")
                self.assertEqual(there["cpp/motor/Codec.hpp.mine3"], HAND.encode())
                self.assertEqual(there["cpp/motor/Codec.hpp"], NEW["cpp/motor/Codec.hpp"])

    def test_a_removed_file_changed_by_hand_is_kept_too(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "motor"
            cli.publish(OLD, output)
            (output / "js/gone/device.js").write_bytes(b"mine\n")
            cli.publish(NEW, output, keep_changed=True)
            self.assertFalse((output / "js/gone/device.js").exists())
            self.assertEqual((output / "js/gone/device.js.mine").read_bytes(), b"mine\n")


@unittest.skipUnless(os.name == "nt", "only Windows refuses to rename a folder in use")
class HeldFolderTests(unittest.TestCase):
    """The real holders: a watcher, a terminal, an editor. Before, the first two stopped every update."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.case = Case(Path(temporary.name).resolve())

    def handle(self, name, access, flags=0):
        import ctypes
        from ctypes import wintypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                                       wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        handle = kernel.CreateFileW(str(self.case.output / name), access, 7, None, 3, flags, None)
        self.assertNotEqual(handle, wintypes.HANDLE(-1).value)
        self.addCleanup(kernel.CloseHandle, handle)

    def assert_held(self):
        with self.assertRaises(PermissionError):
            os.rename(self.case.output, self.case.output.with_name("elsewhere"))

    def update(self):
        self.assert_held()
        cli.publish(NEW, self.case.output, keep_changed=True)
        self.assertEqual(tree(self.case.output), self.case.new)
        self.assertEqual(len(list(self.case.output.parent.iterdir())), 1)

    def test_a_program_watches_a_folder_below(self):
        self.handle("cpp", 1, 0x02000000)  # FILE_LIST_DIRECTORY, every sharing: as an editor watches.
        self.update()

    def test_an_editor_holds_a_header_and_lets_others_write(self):
        self.handle("cpp/motor/Types.hpp", 0x80000000)
        self.update()

    def test_a_terminal_stands_in_it(self):
        child = subprocess.Popen([sys.executable, "-c", "import sys; print(flush=True); sys.stdin.read()"],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=self.case.output / "cpp/motor")
        self.addCleanup(child.wait)
        self.addCleanup(child.stdout.close)
        self.addCleanup(child.stdin.close)
        child.stdout.readline()  # It runs, so it holds the folder it was started in.
        self.update()

    def test_a_really_locked_header(self):
        with open(self.case.output / "cpp/motor/Types.hpp", "rb"):
            with self.assertRaises(PermissionError) as caught:
                cli.publish(NEW, self.case.output, keep_changed=True)
            self.assertTrue(caught.exception.replacing)
            self.assertTrue(caught.exception.unchanged)
            self.assertEqual(tree(self.case.output), self.case.old)
        self.assertEqual(len(list(self.case.output.parent.iterdir())), 1)
        cli.publish(NEW, self.case.output, keep_changed=True)
        self.assertEqual(tree(self.case.output), self.case.new)

    def test_a_locked_header_that_stays_the_same_is_no_obstacle(self):
        with open(self.case.output / "cpp/motor/Same.hpp", "rb"):
            self.update()

    def test_a_read_only_file(self):
        os.chmod(self.case.output / "cpp/motor/Types.hpp", 0o444)
        self.handle("cpp", 1, 0x02000000)
        self.update()


if __name__ == "__main__":
    unittest.main()

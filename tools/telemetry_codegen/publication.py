"""Puts a finished set of files into the output folder; a cut at any point loses nothing.

Everything new is written beside the folder first. Then the folder is replaced
in one of two ways:

- the whole folder: the old one is renamed away and the new one takes its name;
- file by file, when Windows refuses that rename because a program watches the
  folder, stands in it or holds a file of it - an editor, usually. Each file is
  replaced by one rename, so a reader sees the old file or the new one, never a
  part.

A journal beside the folder says what was begun. It is written before the first
change and removed after the last, and it is locked while its run lives. A run
that finds one nobody holds was preceded by a run that was stopped: recover()
finishes or undoes that one from the journal and the files alone.

Every step below can be repeated: it looks at the file first and does nothing
when that file is already as it should be.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from contextlib import contextmanager
import errno
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import time
import uuid

if os.name == "nt":
    import msvcrt
else:
    import fcntl

MANIFEST = "manifest.json"
JOURNAL = "telemetry-codegen-journal-v1"
KEPT = ".mine"
LINKED = "output tree cannot contain symlinks or junctions"
# The journal is read while it is locked, and Windows refuses to read locked
# bytes: the lock is far behind any text.
LOCK_AT = 1 << 40
# A scanner or an indexer holds a new file for some milliseconds.
TRIES = 10


class FolderHeld(PermissionError):
    """Another program keeps a file of the folder, or another run is updating it."""
    replacing, unchanged = True, False  # As replace() notes them on every failure.


def portable(name):
    """A name in the output: relative, with /, the same on every system."""
    if not isinstance(name, str) or not name or "\\" in name or ":" in name:
        raise ValueError("generated paths must be portable relative paths")
    path = PurePosixPath(name)
    if (path.is_absolute() or any(part in ("", ".", "..") for part in name.split("/"))
            or path.as_posix() != name):
        raise ValueError("invalid generated output path: " + name)
    return name


def linked(path):
    if path.is_symlink():
        return True
    if hasattr(path, "is_junction"):
        return path.is_junction()
    # Path.is_junction() arrived in Python 3.12; Windows lstat has exposed
    # directory mount-point reparse tags since Python 3.8.
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    return getattr(info, "st_reparse_tag", 0) == getattr(stat, "IO_REPARSE_TAG_MOUNT_POINT", 0xa0000003)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def digest_file(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def _digest_there(path):
    """The file's digest, or None without one."""
    try:
        return digest_file(path)
    except FileNotFoundError:
        return None


def kept_name(name, taken):
    """Types.hpp.mine, then .mine2: an earlier version of the user's is never replaced."""
    number = 1
    while True:
        result = name + KEPT + (str(number) if number > 1 else "")
        if result.casefold() not in taken:
            return result
        number += 1


def _move(source, destination):
    """Rename over what is there. Windows alone refuses for a moment, so only there it is tried again."""
    for left in reversed(range(TRIES if os.name == "nt" else 1)):
        try:
            os.replace(source, destination)
            return
        except PermissionError:
            if os.name == "nt" and _move_over_open_file(source, destination):
                return
            if not left:
                raise
            time.sleep(0.05)


def _move_over_open_file(source, destination):
    """Replace a file that is open in a program which allows its deletion, as editors and scanners do.

    os.replace cannot; Windows 10 has the rename for it (FileRenameInfoEx with
    POSIX semantics). False when the file is really locked.
    """
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.restype = wintypes.HANDLE
    kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                                   wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    kernel.SetFileInformationByHandle.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    name = str(destination)

    class RenameInformation(ctypes.Structure):
        _fields_ = [("flags", wintypes.DWORD), ("root", wintypes.HANDLE), ("bytes", wintypes.DWORD),
                    ("name", wintypes.WCHAR * (len(name.encode("utf-16-le")) // 2 + 1))]

    replace_and_posix, rename_ex, delete_access, share_all, open_existing = 3, 22, 0x10000, 7, 3
    handle = kernel.CreateFileW(str(source), delete_access, share_all, None, open_existing, 0, None)
    if handle == wintypes.HANDLE(-1).value:
        return False
    try:
        information = RenameInformation(replace_and_posix, None, len(name.encode("utf-16-le")), name)
        return bool(kernel.SetFileInformationByHandle(handle, rename_ex, ctypes.byref(information),
                                                      ctypes.sizeof(information)))
    finally:
        kernel.CloseHandle(handle)


def _remove(path):
    try:
        path.unlink(missing_ok=True)
    except PermissionError:
        os.chmod(path, stat.S_IWRITE | stat.S_IREAD)  # Windows does not delete a read-only file.
        path.unlink(missing_ok=True)


def _remove_tree(path):
    """Delete a folder of ours. False when something keeps a part of it; the next run tries again."""
    try:
        for root, folders, names in os.walk(path, topdown=False):
            for name in names:
                _remove(Path(root) / name)
            for name in folders:
                os.rmdir(Path(root) / name)
        if path.exists():
            os.rmdir(path)
        return True
    except OSError:
        return False


class Journal:
    """What a run began: one line before the first change, one before each later decision."""

    def __init__(self, output, stream):
        self.output, self.parent, self.stream = output, output.parent, stream
        self.path = self.path_of(output)
        self.begun, self.lines = None, set()

    @staticmethod
    def path_of(output):
        return output.parent / f".telemetry-codegen-{output.name}.journal"

    @classmethod
    @contextmanager
    def locked(cls, output):
        """Hold the journal: the lock ends with this process, however it ends."""
        path = cls.path_of(output)
        while True:
            stream = open(path, "a+b")
            try:
                cls._lock(stream)
            except OSError as error:
                stream.close()
                raise FolderHeld(error.errno, "another run is updating this folder", str(output)) from None
            if os.name == "nt" or os.fstat(stream.fileno()).st_nlink:
                break
            stream.close()  # Its last owner removed it between the open and the lock.
        journal = cls(output, stream)
        try:
            journal._read()
            yield journal
        finally:
            stream.close()

    @staticmethod
    def _lock(stream):
        for left in reversed(range(TRIES)):
            try:
                if os.name == "nt":
                    os.lseek(stream.fileno(), LOCK_AT, os.SEEK_SET)
                    msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
                return
            except OSError:
                if not left:
                    raise
                time.sleep(0.05)

    def _read(self):
        """A line that was cut has no end: what it announced had not begun."""
        self.stream.seek(0)
        for line in self.stream.read().split(b"\n")[:-1]:
            try:
                entry = json.loads(line)
            except ValueError:
                continue
            if not isinstance(entry, dict):
                continue
            if self.begun is None and self._valid(entry):
                self.begun = entry
            elif self.begun is not None and entry.get("next") in ("files", "undo", "clean"):
                self.lines.add(entry["next"])

    @staticmethod
    def _valid(entry):
        """Names from a file on the disk decide what is deleted, so they are checked like any input."""
        files, folders, left = entry.get("files"), entry.get("folders"), entry.get("left", [])
        if not isinstance(files, dict) or not isinstance(folders, list) or not isinstance(left, list):
            return False
        if entry.get("format") != JOURNAL or not all(
                re.fullmatch("[0-9a-f]{12}", str(token)) for token in (entry.get("token"), *left)):
            return False
        try:
            for name in (*files, *folders):
                portable(name)
        except ValueError:
            return False
        return all(isinstance(pair, list) and len(pair) == 2 and
                   all(value is None or re.fullmatch("[0-9a-f]{64}", str(value)) for value in pair)
                   for pair in files.values())

    def write(self, **entry):
        # Opened for each line, so that a line is one step which can be cut like any other.
        with open(self.path, "ab") as stream:
            stream.write(json.dumps(entry, ensure_ascii=True).encode("ascii") + b"\n")

    def begin(self, files, folders):
        """files: name -> [digest before, digest after]; None where there is no such file."""
        left = [token for token in self._tokens() if any(folder.exists() for folder in self._folders(token))]
        self.begun = dict(format=JOURNAL, token=uuid.uuid4().hex[:12], files=files, folders=folders, left=left)
        self.lines = set()
        self._empty()
        self.write(**self.begun)

    def decide(self, step):
        """files: the old copies are ready, go on file by file. undo: go back. clean: only leftovers remain."""
        self.write(next=step)
        self.lines.add(step)

    def note(self, step):
        """As decide, where the files alone say enough: a full disk must not stop what is left to do."""
        try:
            self.decide(step)
        except OSError:
            self.lines.add(step)

    def folder(self, kind, token=None):
        return self.parent / f".telemetry-codegen-{kind}-{token or self.begun['token']}"

    @property
    def stage(self):
        """The complete new folder."""
        return self.folder("stage")

    @property
    def copies(self):
        """Copies of the old files that are replaced one by one."""
        return self.folder("copies")

    @property
    def backup(self):
        """The old folder itself, renamed."""
        return self.folder("backup")

    def _tokens(self):
        """This update's, and those of earlier ones whose folders could not be removed."""
        return [self.begun["token"], *self.begun.get("left", [])] if self.begun else []

    def _folders(self, token):
        return [self.folder(kind, token) for kind in ("stage", "copies", "backup")]

    def leftovers(self):
        return [folder for token in self._tokens() for folder in self._folders(token)]

    def _empty(self):
        with open(self.path, "r+b") as stream:
            stream.truncate(0)

    def end(self):
        """Nothing is pending any more. Without its text a journal means nothing, even if it stays."""
        self._empty()
        if os.name != "nt":
            self.path.unlink(missing_ok=True)
        self.stream.close()
        if os.name == "nt":  # An open file cannot be deleted there.
            try:
                self.path.unlink(missing_ok=True)
            except OSError:
                pass  # Another run has opened it already and owns it now.


def _ordered(files):
    """The user's own versions first, the manifest last: it names the files that are there."""
    return sorted(files, key=lambda name: (name == MANIFEST, files[name][0] is not None, name))


def _is_copy(files, copy, name):
    """Whether the update keeps the user's version of the file `name` as `copy`."""
    return files[copy][0] is None and files[copy][1] == files[name][0] is not None and copy.startswith(name + KEPT)


def _copy_name(files, name):
    """Where the update keeps the user's version of this file, or None when it is not the user's."""
    return next((other for other in files if _is_copy(files, other, name)), None)


def _finish_files(journal, strict=False):
    """Every file as it should be after the update. strict: a file nobody expected stops it."""
    output, files = journal.output, journal.begun["files"]
    for name in _ordered(files):
        before, after = files[name]
        path = output / name
        now = _digest_there(path)
        if now == after:
            continue
        if now != before:
            if strict:
                raise FolderHeld(errno.EACCES, "this file was changed during the update", str(path))
            continue  # The user's work since the cut: the next plan names it.
        copy = _copy_name(files, name) if before is not None else None
        if copy is not None and _digest_there(output / copy) != before:
            # Another file has taken the name since: without its copy the user's version is not replaced.
            raise FolderHeld(errno.EEXIST, "the name for your version of a file is taken", str(output / copy))
        if after is None:
            if not (journal.copies / name).exists():
                # The copy is back in its place: a run was going back when it was stopped.
                raise FolderHeld(errno.ENOENT, "this file has no copy to go back to", str(path))
            _remove(path)
        else:
            _folder_for(path)
            _writable(path)
            _move(journal.stage / name, path)
    for name in _parents(name for name, (_, after) in files.items() if after is None):
        _remove_empty(output / name)


def _undo_files(journal):
    """Every file as it was before the update."""
    output, files = journal.output, journal.begun["files"]
    for name in reversed(_ordered(files)):
        before, after = files[name]
        path = output / name
        now = _digest_there(path)
        if now == before or now != after:
            continue
        if any(_is_copy(files, name, other) and _digest_there(output / other) != files[other][0] for other in files):
            continue  # The user has changed the new file, so the old one is not back: this copy is the only one.
        if before is None:
            _remove(path)
        elif now is not None or (journal.copies / name).exists():
            _folder_for(path)
            _move(journal.copies / name, path)
        # Else it was back in its place before, and the user has deleted it since.
    for name in journal.begun["folders"]:
        _remove_empty(output / name)


def _folder_for(path):
    if not path.parent.is_dir():
        path.parent.mkdir(parents=True, exist_ok=True)


def _writable(path):
    """Windows does not replace a read-only file, such as one a version control has locked."""
    if os.name == "nt" and path.exists():
        os.chmod(path, stat.S_IWRITE | stat.S_IREAD)


def _parents(names):
    """The folders above the names, the deepest first."""
    found = {str(parent) for name in names for parent in PurePosixPath(name).parents if str(parent) != "."}
    return sorted(found, key=lambda name: (-name.count("/"), name))


def _remove_empty(folder):
    try:
        os.rmdir(folder)
    except OSError:
        pass  # Not empty, not there, or a program stands in it.


def _bring_back(journal):
    """The old folder under its name again."""
    if not journal.output.exists():
        _move(journal.backup, journal.output)
        return
    # Somebody made the folder anew in between. What is there stays, the old files join it.
    for root, _, names in os.walk(journal.backup):
        for name in names:
            source = Path(root) / name
            target = journal.output / source.relative_to(journal.backup)
            if _digest_there(target) not in (None, digest_file(source)):
                target = target.with_name(kept_name(
                    target.name, {path.name.casefold() for path in target.parent.iterdir()}))
            _folder_for(target)
            _move(source, target)
    _remove_tree(journal.backup)


def _tidy(journal):
    """Nothing beside the folder any more. What cannot be removed now, the next run removes."""
    try:
        if all([_remove_tree(folder) for folder in journal.leftovers()]):
            journal.end()
    except OSError:
        pass


def recover(output):
    """Finish or undo what a stopped run began; nothing to do almost always."""
    if not Journal.path_of(output).exists():
        return
    with Journal.locked(output) as journal:
        _settle(journal)
        _tidy(journal)


def _refuse_links(journal):
    """A folder that became a link since the cut leads to files that are not ours: nothing goes through it."""
    files, backup = journal.begun["files"], journal.backup
    names = {*files, *_parents(files), *journal.begun["folders"],
             *(path.relative_to(backup).as_posix() for path in backup.rglob("*"))}
    if any(linked(journal.output / name) for name in names):
        raise ValueError(LINKED)


def _settle(journal):
    """The folder as it was or as it was to be, after a run that was stopped."""
    if journal.begun is None or "clean" in journal.lines:
        return
    _refuse_links(journal)
    if "files" in journal.lines:
        # The new files are complete, so going on is right; going back is for a file that is held now,
        # and for a file of the user's that has no copy yet.
        steps = [_undo_files]
        if "undo" not in journal.lines:
            steps.insert(0, _finish_files)
        for step in steps:
            if step is _undo_files:
                journal.note("undo")
            try:
                step(journal)
                break
            except OSError as error:
                held = error
        else:
            raise FolderHeld(held.errno, "an update of this folder was stopped and a file of it is in use",
                             str(held.filename or journal.output)) from held
        journal.note("clean")
    elif journal.backup.exists() and journal.stage.exists():
        _bring_back(journal)


def replace(output, files, existing, stale, kept):
    """Put files (name -> bytes) into output and remove the stale ones.

    existing: every file there (name -> path); all that is not named stays as
    it is. kept: name -> the name beside it that takes the user's version.
    A failure leaves the folder as it was and passes the reason on, with two
    notes on the exception: `replacing`, that the new files were ready and it
    failed while they were put in place, and `unchanged`, that every file was
    looked at afterwards and is the old one.
    """
    try:
        output.parent.mkdir(parents=True, exist_ok=True)
        _replace(output, files, existing, stale, kept)
    except OSError as error:
        if not hasattr(error, "unchanged"):  # It failed before anything was begun.
            error.replacing, error.unchanged = False, True
        raise


def _replace(output, files, existing, stale, kept):
    with Journal.locked(output) as journal:
        _settle(journal)
        changes = {copy: [None, digest_file(existing[name])] for name, copy in kept.items()}
        changes.update({name: [digest_file(existing[name]) if name in existing else None, digest(data)]
                        for name, data in files.items()})
        changes.update({name: [digest_file(existing[name]), None] for name in stale if name in existing})
        folders = [name for name in _parents(changes) if not (output / name).exists()]
        replacing = False
        try:
            journal.begin(changes, folders)
            _stage(journal, files, existing, stale, kept)
            replacing = True
            if not _replace_folder(journal):
                replacing = False
                _copy_old(journal, existing)
                journal.decide("files")
                replacing = True
                _finish_files(journal, strict=True)
                journal.note("clean")
        except BaseException as error:
            error.replacing = replacing
            error.unchanged = _undo(journal)
            raise
        _tidy(journal)


def _stage(journal, files, existing, stale, kept):
    """The complete new folder, beside the old one."""
    stage = journal.stage
    stage.mkdir()
    for name, path in existing.items():
        # Files of the user's come along without becoming the generator's.
        if name not in stale and name not in files:
            _copy(path, stage / name)
    for name, copy in kept.items():
        _copy(existing[name], stage / copy)
    for name, data in files.items():
        destination = stage / name
        _folder_for(destination)
        destination.write_bytes(data)


def _copy(source, destination):
    _folder_for(destination)
    shutil.copy2(source, destination)


def _copy_old(journal, existing):
    journal.copies.mkdir()
    for name, (before, after) in journal.begun["files"].items():
        if before is not None and before != after:
            _copy(existing[name], journal.copies / name)


def _replace_folder(journal):
    """False when Windows refuses the rename; then nothing has changed."""
    if not journal.output.exists():
        _move(journal.stage, journal.output)
        return True
    try:
        os.replace(journal.output, journal.backup)
    except PermissionError:
        return False
    try:
        os.replace(journal.stage, journal.output)
    except PermissionError:
        _bring_back(journal)
        return False
    return True


def _undo(journal):
    """After a failure: the old folder again. True when it was looked at and is the old one."""
    try:
        if "files" in journal.lines:
            journal.note("undo")
            _undo_files(journal)
            journal.note("clean")
        else:
            _settle(journal)
        _tidy(journal)
        return all(_digest_there(journal.output / name) == before
                   for name, (before, _) in journal.begun["files"].items())
    except (OSError, ValueError):
        return False  # The journal is still there: the next run goes on from it.

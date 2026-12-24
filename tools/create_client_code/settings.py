"""What the program remembers from one start to the next: a small JSON file of the user's own.

A file that cannot be read, or a part of it that is not what it should be, is as
good as none; one that cannot be written is only not remembered.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import json
import os
from pathlib import Path

ADDRESSES = 8


def place():
    base = os.environ.get("APPDATA") or os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config"
    return Path(base) / "Telemetry SDK" / "create-client-code.json"


def documents():
    """The user's Documents: on Windows it may stand in another place than under the home folder."""
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                            r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders") as key:
            return Path(os.path.expandvars(winreg.QueryValueEx(key, "Personal")[0]))
    except (ImportError, OSError):
        return Path.home() / "Documents"


def _is_text(value):
    """Half a surrogate pair is a string in JSON, but no file name, and it could not be written back."""
    return (isinstance(value, str) and len(value) < 4096
            and not any(letter == "\0" or "\ud800" <= letter <= "\udfff" for letter in value))


def _is_address(value):
    return isinstance(value, list) and len(value) == 2 and all(map(_is_text, value))


KINDS = {
    "source": lambda value: value in ("tcp", "serial", "file"),
    "addresses": lambda value: isinstance(value, list) and all(map(_is_address, value)),
    "port": _is_text, "baud": _is_text, "file": _is_text, "folder": _is_text,
    "folders": lambda value: isinstance(value, dict) and all(map(_is_text, value.values())),
    "languages": lambda value: isinstance(value, list) and all(map(_is_text, value)),
}


class Settings:
    def __init__(self, path=None):
        self.path = Path(path) if path else place()
        self.source = "tcp"
        self.addresses = []   # [address, port], the last one first
        self.port = ""        # the serial one
        self.baud = "115200"
        self.file = ""
        self.folder = str(documents() / "Telemetry code")
        self.folders = {}     # by the device's ID, or by its name when it has none
        self.languages = ["cpp"]
        try:
            stored = json.loads(self.path.read_text(encoding="utf-8"))
        except (OSError, ValueError, RecursionError):
            return
        if isinstance(stored, dict):
            for name, right in KINDS.items():
                if name in stored and right(stored[name]):
                    setattr(self, name, stored[name])

    def save(self):
        text = json.dumps({name: getattr(self, name) for name in KINDS}, ensure_ascii=False, indent=2) + "\n"
        beside = self.path.with_name(self.path.name + ".new")
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            beside.write_text(text, encoding="utf-8")
            os.replace(beside, self.path)
        except (OSError, ValueError):
            pass

    def answered(self, address, port):
        """A device was read there: it goes first in the list."""
        self.addresses = [[address, port], *(item for item in self.addresses if item[0] != address)][:ADDRESSES]

    def made(self, device, folder, languages):
        """Code was made. device: its ID, or its name; a device with neither has no folder of its own."""
        self.folder, self.languages = folder, list(languages)
        if device:
            self.folders[device] = folder

    def folder_of(self, device):
        return self.folders.get(device) or self.folder

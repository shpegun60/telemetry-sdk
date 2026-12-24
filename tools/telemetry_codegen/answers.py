"""What the generator answers to a program: one state by a fixed name, with its facts.

A window - this SDK's own or the Telemetry client's - shows a state in its own
words and language, but never decides which one it is. The names are a part of
the interface: tests hold them against the windows' and against the document.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import errno
import json
from pathlib import Path
import shutil
import socket
import struct

from . import publication
from .parser import InvalidDescriptor, Limits
from .resource import MissingPath, Refused, ResourceError
from .streams import Closed, NotTelemetry, SerialUnavailable

READS = "3.1"

# Reaching a device and reading it.
READING = ("device-busy", "no-answer", "nothing-on-port", "unknown-name", "not-telemetry", "no-descriptor",
           "port-in-use", "port-missing", "stopped", "read-failed", "read", "ports")
# What was read.
DESCRIPTION = ("descriptor-newer", "descriptor-older", "not-a-descriptor", "descriptor-damaged")
# The folder against the code to be made.
FOLDER = ("new", "device-changed", "options-changed", "up-to-date", "changed-by-hand", "another-device",
          "file-in-the-way", "no-target", "bad-namespace", "no-folder")
# Making it.
CREATING = ("disk-full", "not-permitted", "folder-held", "failed", "created")
STATES = (*READING, *DESCRIPTION, *FOLDER, *CREATING)

# For a person at the console; a window has its own words for every state.
WORDS = {
    "descriptor-newer": "This device is newer than this program. It describes itself in format {format}; "
                        "this program reads {reads}. Get the newer version of this program.",
    "descriptor-older": "This device's firmware is older than this program. It describes itself in format {format}; "
                        "this program reads {reads}. Build the firmware with Telemetry SDK 1.0 or newer.",
    "not-a-descriptor": "This file is not a device's description. Choose the file descriptor.bin that was saved "
                        "from a device.",
    "descriptor-damaged": "The description did not arrive whole. Read it from the device again.",
}


class Problem(ValueError):
    """A state that stops the work. The text is what the console says without --json, or `detail`."""

    def __init__(self, state, detail="", **facts):
        assert state in STATES
        super().__init__(detail or state)
        self.state, self.detail, self.facts = state, detail, facts

    def answer(self):
        return {"state": self.state, "facts": self.facts, "detail": self.detail}

    def words(self):
        """The state in a sentence, and the parser's own text for whoever knows it."""
        words = WORDS.get(self.state)
        if words is None:
            return self.detail or self.state
        return words.format(**self.facts) + (f" ({self.detail})" if self.detail else "")


def print_answer(answer, line=False):
    """ASCII only, so no code page of a pipe can change it."""
    print(json.dumps(answer, ensure_ascii=True, indent=None if line else 2), flush=True)


def _version(data):
    """The format a descriptor says it has, as (major, minor), or None when it does not look like one."""
    if len(data) >= 8 and data[:4] == b"TDS3":
        major, minor = struct.unpack_from("<HH", data, 4)
        return (major, minor) if major <= 99 and minor <= 99 else None
    if len(data) >= 4 and data[:3] == b"TDS" and data[3:4].isdigit():
        return int(data[3:4]), None
    return None


def description_problem(data, error, from_file):
    """Which of the four a refused descriptor is; the parser's own words stay as the detail."""
    version = _version(data)
    if version is not None:
        text = str(version[0]) if version[1] is None else f"{version[0]}.{version[1]}"
        if version[0] > 3 or version[0] == 3 and (version[1] or 0) > 1:
            return Problem("descriptor-newer", str(error), format=text, reads=READS)
        if version[0] < 3 or version[1] == 0:
            return Problem("descriptor-older", str(error), format=text, reads=READS)
    elif from_file and data[:3] != b"TDS":
        return Problem("not-a-descriptor", str(error))
    return Problem("descriptor-damaged", str(error), from_file=from_file)


def reading_problem(error, source, answered=False, progress=None):
    """What a failed conversation with a device means.

    source: the facts that name the device. answered: whether a reply had come
    before. progress: how much of the description was read, as (bytes, size).
    """
    facts = dict(source)
    detail = str(error)
    if isinstance(error, MissingPath):
        return Problem("no-descriptor", detail, **facts)
    if isinstance(error, SerialUnavailable):
        return Problem("read-failed", detail, reason=detail, **facts)
    if isinstance(error, UnicodeError):
        return Problem("unknown-name", detail, **facts)  # An address no name can have, such as "a..b".
    if isinstance(error, ValueError) and not isinstance(error, ResourceError):
        return Problem("read-failed", detail, reason=detail, **facts)
    if (answered or progress) and isinstance(error, (Closed, OSError)):
        read, size = progress or (0, 0)
        return Problem("stopped", detail, read=read, size=size, **facts)
    if isinstance(error, Closed):
        # Accepted and closed without a word: a device talks to one program at a time.
        return Problem("device-busy", detail, **facts)
    if isinstance(error, NotTelemetry):
        return Problem("not-telemetry", detail, **facts)
    if isinstance(error, Refused):
        return Problem("read-failed", detail, reason=detail, **facts)
    if isinstance(error, ResourceError):
        return Problem("descriptor-damaged", detail, from_file=False)
    if type(error).__name__ == "SerialException":
        # pyserial keeps the system's error only as text.
        if "PermissionError" in detail or getattr(error, "errno", None) in (errno.EACCES, errno.EBUSY):
            return Problem("port-in-use", detail, **facts)
        if "FileNotFoundError" in detail or getattr(error, "errno", None) == errno.ENOENT:
            return Problem("port-missing", detail, **facts)
        return Problem("read-failed", detail, reason=detail, **facts)
    if isinstance(error, socket.gaierror):
        return Problem("unknown-name", detail, **facts)
    if isinstance(error, ConnectionRefusedError):
        return Problem("nothing-on-port", detail, **facts)
    return Problem("no-answer", detail, **facts)


def _first_existing(path):
    while not path.exists() and path != path.parent:
        path = path.parent
    return path


def creating_problem(error, output, files):
    """Why the files could not be put in place. `unchanged` is a fact only when it was looked at."""
    output = Path(output).absolute()
    facts = {"output": str(output), "unchanged": getattr(error, "unchanged", False)}
    code, windows = getattr(error, "errno", None), getattr(error, "winerror", None)
    if code in (errno.ENOSPC, getattr(errno, "EDQUOT", errno.ENOSPC)) or windows in (39, 112):
        place = _first_existing(output)
        return Problem("disk-full", str(error), need=sum(map(len, files.values())),
                       free=shutil.disk_usage(place).free, disk=place.drive or str(place), **facts)
    sharing_violation = 32
    # A file that is there and cannot even be read is another program's at the moment.
    locked = isinstance(error, PermissionError) and isinstance(error.filename, str) and Path(error.filename).is_file()
    if isinstance(error, publication.FolderHeld) or windows == sharing_violation or locked or (
            isinstance(error, PermissionError) and getattr(error, "replacing", False)):
        return Problem("folder-held", str(error), **facts)
    if isinstance(error, PermissionError) or code in (errno.EACCES, errno.EROFS):
        return Problem("not-permitted", str(error), folder=str(_first_existing(output.parent)), **facts)
    return Problem("failed", str(error), reason=getattr(error, "strerror", None) or str(error), **facts)


def read_descriptor_file(path):
    """The bytes of a descriptor file; a file that cannot be one is said to be none."""
    limit = Limits().descriptor_bytes
    try:
        with open(path, "rb") as stream:
            data = stream.read(limit + 1)
    except OSError as error:
        raise Problem("not-a-descriptor", str(error)) from error
    if len(data) > limit:
        raise description_problem(data, InvalidDescriptor("descriptor budget"), True)
    return data

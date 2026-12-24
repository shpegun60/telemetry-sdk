"""What the window says for each state the generator can answer with.

Which state it is, is the generator's to decide (telemetry_codegen/answers.py);
here is only how it is said to a person. The table in README.md beside this file
holds the same words, and a check makes every state and compares the two.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import os
from typing import NamedTuple

TITLE = "Create client code"
LANGUAGES = (("cpp", "C++"), ("ts", "TypeScript"), ("js", "JavaScript"))
LABELS = {"open-file": "Open a file...", "how": "See how", "download": "Open the download page",
          "another": "Another device", "own-folder": "Use {folder}", "replace": "Replace it", "browse": "Browse..."}


class Message(NamedTuple):
    """A panel in the page. tone: problem, warning, plain or good; buttons: names of LABELS."""
    tone: str
    heading: str
    text: str
    buttons: tuple = ()


def files(count):
    return "1 file" if count == 1 else f"{count} files"


def listed(words):
    """a / a and b / a, b and c"""
    return " and ".join(filter(None, (", ".join(words[:-1]), words[-1]))) if words else ""


def kilobytes(size):
    return f"{size / 1024:.1f}"


def _megabytes(size):
    return f"{size / 1e6:.1f} MB" if size >= 5e4 else f"{size / 1e3:.0f} KB"


def path(name):
    """A path of the generator's answer as this system writes it."""
    return name.replace("/", os.sep)


def place(facts):
    """Where a device was looked for."""
    return facts["port"] if facts.get("link") == "serial" else f"{facts['host']}:{facts['port']}"


def _no_answer(facts, _):
    if facts["link"] == "serial":
        return Message("problem", f"No answer on {facts['port']}",
                       f"Is the device running, and at {facts['baud']:,} baud?")
    return Message("problem", f"No answer from {facts['host']}",
                   "Is the device on, and on the same network as this computer? Check the address, then press "
                   "Read device.", ("open-file",))


def _busy(facts, _):
    return Message("problem", "The device is busy with another program",
                   f"It answered at {place(facts)} and closed the connection at once: a device talks to one program "
                   "at a time. Disconnect the other program, then press Read device. Or save the file "
                   "telemetry/descriptor.bin from the Telemetry client and open it here.", ("open-file",))


def _not_telemetry(facts, _):
    return Message("problem", "Something answers there, but it is not a Telemetry device",
                   f"Check the port and the baud rate ({facts['baud']:,})." if facts["link"] == "serial"
                   else "Check the address and the port.")


def _stopped(facts, _):
    read = f"{kilobytes(facts['read'])} of {kilobytes(facts['size'])} KB were read. " if facts.get("size") else ""
    return Message("problem", "The device stopped answering", read + "Nothing was created.")


def _format(facts):
    return f"It describes itself in format {facts['format']}; this program reads {facts['reads']}. "


def _damaged(facts, _):
    return Message("problem", "The description did not arrive whole",
                   "Save it from the device again." if facts.get("from_file") else "Read the device again.",
                   ("open-file",) if facts.get("from_file") else ())


def _device_changed(facts, name):
    parts = []
    for count, state in ((facts["new"], "new"), (facts["gone"], "gone")):
        if count:
            noun = "" if parts else " value" if count == 1 else " values"
            parts.append(f"{count}{noun} {'is' if count == 1 else 'are'} {state}")
    return Message("plain", f"{name or 'This device'} has changed since this code was created",
                   ", ".join(parts) + "." if parts else
                   "The values are the same, but the device describes them differently.")


def _changed_by_hand(facts, _):
    if facts["count"] == 1:
        return Message("warning", "1 file here was changed by hand",
                       "The new file would replace it. Your version is kept beside the new one, with .mine added to "
                       "the name, so nothing you wrote is lost. Or choose another folder.")
    return Message("warning", f"{facts['count']} files here were changed by hand",
                   "The new files would replace them. Your versions are kept beside the new ones, with .mine added to "
                   "the name, so nothing you wrote is lost. Or choose another folder.")


def _another_device(facts, name):
    known = f"Only {facts['known']}" if facts["known"] else "None"
    verb = "is" if facts["known"] <= 1 else "are"
    return Message("warning", "This folder holds the code of another device",
                   f"{known} of its {facts['names']} names {verb} in {name or 'this device'}. Use a folder of its own, "
                   "or replace that code; it can be created again from the other device.", ("own-folder", "replace"))


def _unchanged(facts, words):
    """Said only when the generator looked: nothing in the folder was changed."""
    return " " + words if facts.get("unchanged") else ""


def _disk_full(facts, _):
    return Message("problem", "The disk is full",
                   f"The code needs {_megabytes(facts['need'])} and {facts['disk']} has {_megabytes(facts['free'])} "
                   "free." + _unchanged(facts, "Nothing in the folder was changed."), ("browse",))


def _folder_held(facts, _):
    return Message("problem", "Another program is using this folder",
                   "Often it is an editor or a terminal opened in it. Close it there, then press "
                   f"{facts.get('button', 'Create')} again."
                   + _unchanged(facts, "Nothing in the folder was changed."))


def _failed(facts, _):
    reason = (facts.get("reason") or "The generator gave no reason.").rstrip()
    return Message("problem", "The files could not be created", reason + ("" if reason.endswith(".") else ".")
                   + _unchanged(facts, "Nothing in the folder was changed."))


# A state that is no panel stands where the text says; the window has a place of its own for it.
SAYS = {
    "read": "the device's name in place of the form",
    "ports": "the list of serial ports",
    "device-busy": _busy,
    "no-answer": _no_answer,
    "nothing-on-port": lambda facts, _: Message(
        "problem", f"{facts['host']} is there, but nothing answers on port {facts['port']}",
        "Check the port. The device's firmware may also not have started its server yet."),
    "unknown-name": lambda facts, _: Message(
        "problem", f"No device is called {facts['host']} on this network",
        "Check the name, or type the device's address in numbers."),
    "not-telemetry": _not_telemetry,
    "no-descriptor": lambda *_: Message(
        "problem", "This device does not describe itself",
        "It answers, but has no file /telemetry/descriptor.bin, so no code can be made for it. Its firmware has to "
        "serve one.", ("how",)),
    "port-in-use": lambda facts, _: Message(
        "problem", f"{facts['port']} is in use by another program", "Close it there, then press Read device."),
    "port-missing": lambda facts, _: Message(
        "problem", f"There is no port {facts['port']} now", "Is the device plugged in?"),
    "stopped": _stopped,
    "read-failed": lambda facts, _: Message(
        "problem", "The device could not be read", facts.get("reason") or "The system gave no reason."),

    "descriptor-newer": lambda facts, _: Message(
        "problem", "This device is newer than this program", _format(facts) + "Get the newer version of this program.",
        ("download",)),
    "descriptor-older": lambda facts, _: Message(
        "problem", "This device's firmware is older than this program",
        _format(facts) + "Build the firmware with Telemetry SDK 1.0 or newer.", ("another",)),
    "not-a-descriptor": lambda *_: Message(
        "problem", "This file is not a device's description",
        "Choose the file descriptor.bin that was saved from a device.", ("open-file",)),
    "descriptor-damaged": _damaged,

    "new": "the list of files",
    "options-changed": "the list of files",
    "device-changed": _device_changed,
    "up-to-date": lambda facts, _: Message(
        "good", "This code is up to date", f"All {files(facts['count'])} are here already and are the same."),
    "changed-by-hand": _changed_by_hand,
    "another-device": _another_device,
    "file-in-the-way": lambda facts, _: Message(
        "problem", "A file of yours stands where the code goes",
        f"{path(facts['path'])} was not created by this program. Move it, or choose another folder.", ("browse",)),
    "no-target": "under the languages",
    "bad-namespace": "under the namespace",
    "no-folder": "under the folder",

    "disk-full": _disk_full,
    "not-permitted": lambda facts, _: Message(
        "problem", f"You may not create files in {facts['folder']}",
        "Choose another folder." + _unchanged(facts, "Nothing was changed."), ("browse",)),
    "folder-held": _folder_held,
    "failed": _failed,
    "created": "the finished page",
}

NO_ADDRESS = "Enter the device's address, for example 192.168.1.10."
NO_PORT = "The port is a number from 1 to 65535."
NO_SERIAL_PORT = "Choose the port the device is connected to."
NO_BAUD = "The baud rate is a number, for example 115200."
NO_LANGUAGE = "Choose at least one language."
NO_FOLDER = "Choose a folder for the code."
NO_NAME = "The device gives no name. Choose one for the code."

# Why a namespace is not possible, by the generator's reasons.
NAMESPACE = {
    "empty": "The code needs a name.",
    "letters": "Only Latin letters, digits and _ are possible.",
    "digit": "{word} begins with a digit.",
    "underscore": "A part of the name cannot begin with _ or hold two of them together.",
    "cpp-word": "{word} is a word of C++.",
    "js-word": "{word} is a word of JavaScript.",
    "taken": "{word} is a name the SDK uses itself.",
}

# What happens to a file, by the generator's row states.
ROWS = {"new": "new", "updated": "updated", "same": "the same", "removed": "removed",
        "changed by hand": "{becomes}; yours is kept as {kept_as}", "in the way": "yours, in the way"}


def message(answer, name=""):
    """The panel for an answer, or None when its state is shown elsewhere."""
    says = SAYS[answer["state"]]
    return None if isinstance(says, str) else says({"count": answer.get("count"), **answer.get("facts", {})}, name)


def namespace(facts):
    return NAMESPACE[facts["reason"]].format(word=facts["word"])


def row(item, manifest):
    """The two cells of a file."""
    words = ROWS[item["state"]]
    if "kept_as" in item:
        words = words.format(becomes=ROWS[item["becomes"]], kept_as=item["kept_as"].rpartition("/")[2])
    if item["path"] == manifest and item["state"] == "new":
        words = "new; the list of these files, keep it"
    return path(item["path"]), words


def read_from(source):
    return f"read from {source}"


def holds(summary):
    """72 Fields, 3 Commands and 1 Service / in measure, device, signals, control and demo"""
    counts = [f"{count} {kind}{'' if count == 1 else 's'}" for count, kind in
              ((summary["fields"], "Field"), (summary["commands"], "Command"), (summary["services"], "Service"))
              if count]
    groups = summary["groups"]
    inside = listed(groups if len(groups) <= 5 else [*groups[:5], f"{len(groups) - 5} more"])
    return listed(counts) or "No values", f"in {inside}" if groups else ""


def reading(progress):
    return (f"Reading the device's description: {kilobytes(progress['read'])} of {kilobytes(progress['size'])} KB"
            if progress.get("size") else "Reading the device's description...")


def left(seconds):
    if seconds >= 90:
        return f"about {round(seconds / 60)} min left"
    return f"about {max(5, 5 * round(seconds / 5))} s left"

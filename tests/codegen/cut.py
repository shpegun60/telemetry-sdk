"""Stops an update of an output folder at any one of its steps, or makes that step fail.

Python itself announces every file it opens, renames, copies or deletes (audit
events), so no hook in the program is needed and no step can be forgotten. A
step is one such event below the test's own folder.

    python cut.py PLAN.json STEP kill|half|count

runs cli.publish as PLAN.json says and ends its own process, with no chance to
tidy up, just before the step - `half` leaves the first bytes of the file that
the step was going to write. `count` prints how many steps there are.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import json
import os
from pathlib import Path
import signal
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.telemetry_codegen import cli  # noqa: E402

PATHS = {"os.rename": 2, "os.remove": 1, "os.rmdir": 1, "os.mkdir": 1, "os.chmod": 1,
         "shutil.copyfile": 2, "_winapi.CopyFile2": 2}
WRITING = os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_APPEND | os.O_TRUNC


class Step:
    """One change of the file system that is about to happen."""

    def __init__(self, event, arguments):
        self.event = event
        self.paths = [str(value) for value in arguments[:PATHS.get(event, 1)]]
        # The file the step fills, when it fills one.
        self.fills = self.paths[-1] if event in ("open", "shutil.copyfile", "_winapi.CopyFile2") else ""
        # Whether it needs room on the disk: a rename or a deletion does not.
        self.grows = event == "os.mkdir" or bool(self.fills) and "r+" not in str(arguments[1])

    def leave_half(self):
        with open(self.fills, "ab") as stream:
            stream.write(b'{"ha')


class Watch:
    """Calls act(number, step) before every step below folder while it is on. Audit hooks are for ever."""

    def __init__(self):
        self.folder, self.act, self.count, self.inside = None, None, 0, False
        sys.addaudithook(self._hook)

    def on(self, folder, act):
        self.folder, self.act, self.count = os.path.normcase(str(folder)), act, 0

    def off(self):
        self.act = None

    def _hook(self, event, arguments):
        if self.act is None or self.inside or not (event in PATHS or event == "open"):
            return
        if event == "open" and not (isinstance(arguments[2], int) and arguments[2] & WRITING):
            return
        step = Step(event, arguments)
        if not all(os.path.normcase(path).startswith(self.folder) for path in step.paths):
            return
        self.count += 1
        self.inside = True
        try:
            self.act(self.count, step)
        finally:
            self.inside = False


def refuse_folder(output):
    """As Windows does while a program watches the folder or stands in it: it cannot be renamed."""
    def act(_, step):
        if step.event == "os.rename" and os.path.normcase(step.paths[0]) == os.path.normcase(str(output)):
            raise PermissionError(13, "Access is denied", str(output))
    return act


def end():
    """No finally, no except, no handler at exit: what a killed process leaves behind."""
    os.kill(os.getpid(), signal.SIGTERM if os.name == "nt" else signal.SIGKILL)


def main():
    plan = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    at, how = int(sys.argv[2]), sys.argv[3]
    output = Path(plan["output"])
    refuse = refuse_folder(output) if plan["way"] == "files" else lambda number, step: None

    def act(number, step):
        if number == at and how != "count":
            if how == "half" and step.fills:
                step.leave_half()
            end()
        refuse(number, step)

    watch = Watch()
    watch.on(output.parent, act)
    cli.publish({name: text.encode("utf-8") for name, text in plan["files"].items()}, output,
                keep_changed=plan["keep_changed"])
    watch.off()
    if how == "count":
        print(watch.count)


if __name__ == "__main__":
    main()

"""Asks the generator, as a command in a process of its own, and gives its answers to the window.

The window never waits: each question runs in a thread, and the answers stand in
a queue until Tk's own thread takes them. To stop a question is to end its
process; what it may have been writing is whole either way (publication.py).
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import json
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading

SCRIPT = Path(__file__).resolve().parents[1] / "telemetry_codegen"


class Question:
    """One command. Its answers come out of the queue as (question, answer, whether it is the last)."""

    def __init__(self, arguments, answers):
        self.arguments, self.answers = arguments, answers
        self.process, self.stopped = None, False
        threading.Thread(target=self._run, daemon=True).start()

    def stop(self):
        """Returns at once; an answer that is on its way already is for the window to drop."""
        self.stopped = True
        self._end_if_stopped()

    def _end_if_stopped(self):
        # Asked by both threads, each after its own half - the wish, the process - so one of them sees both.
        if self.stopped and self.process is not None and self.process.poll() is None:
            self.process.kill()

    def _run(self):
        last = None
        with tempfile.TemporaryFile() as errors:
            try:
                # -I: neither the folder it starts in nor PYTHONPATH can put another module in the way.
                self.process = subprocess.Popen(
                    [sys.executable, "-I", str(SCRIPT), *self.arguments], stdin=subprocess.DEVNULL,
                    stdout=subprocess.PIPE, stderr=errors, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                self._end_if_stopped()
                last = self._listen(self.process.stdout)
                self.process.wait()
                errors.seek(0)
                said = errors.read().decode("utf-8", "replace").strip()
            except OSError as error:
                said = str(error)
        if last is None:
            # Not even a problem by its name: the last thing it said is all there is.
            last = {"state": "failed" if self.arguments[0] == "generate" else "read-failed",
                    "facts": {"reason": said.rpartition("\n")[2]}}
        self.answers.put((self, last, True))

    def _listen(self, stream):
        """fetch answers with a line for each step; every other command with one text."""
        with stream:
            if self.arguments[0] != "fetch":
                text = stream.read().decode("utf-8-sig", "replace")
                if "--json" not in self.arguments:
                    return {"text": text} if text else None
                return _answer(text)
            last = None
            for line in stream:
                answer = _answer(line)
                if answer is not None and "state" in answer:
                    last = answer
                elif answer is not None:
                    self.answers.put((self, answer, False))
            return last


def _answer(text):
    try:
        answer = json.loads(text)
    except ValueError:
        return None
    return answer if isinstance(answer, dict) else None


class Script:
    def __init__(self):
        self.answers = queue.SimpleQueue()

    def ask(self, *arguments):
        return Question(arguments, self.answers)

    def heard(self):
        """Every answer that has come since; never waits."""
        while True:
            try:
                yield self.answers.get_nowait()
            except queue.Empty:
                return

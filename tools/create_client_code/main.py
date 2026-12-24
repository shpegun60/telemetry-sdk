"""Opens the window. CreateClientCode.bat in the SDK's folder starts this file.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

# By this file's own path: it is started with -I, from any folder.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from create_client_code import words  # noqa: E402
from create_client_code.look import sharp_text  # noqa: E402
from create_client_code.settings import Settings  # noqa: E402
from create_client_code.window import Window  # noqa: E402


def main():
    import tkinter
    # A program that stands in the SDK's folder would keep it from being renamed or removed.
    os.chdir(Path.home())
    sharp_text()
    with tempfile.TemporaryDirectory(prefix="telemetry-client-code-", ignore_cleanup_errors=True) as temporary:
        root = tkinter.Tk()
        Window(root, Settings(), temporary)
        root.mainloop()


def open_window():
    """From a console, which then may close: the window is a process of its own, without one."""
    python = Path(sys.executable)
    without_console = python.with_name("pythonw.exe")
    subprocess.Popen([str(without_console if without_console.is_file() else python), "-I", str(Path(__file__))],
                     cwd=Path.home(), creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))


def say(error):
    """pythonw has nowhere to print to, and a program that only does not appear helps nobody."""
    text = f"The program could not start:\n\n{type(error).__name__}: {error}"
    if sys.platform == "win32" and sys.stderr is None:
        import ctypes
        ctypes.windll.user32.MessageBoxW(None, text, words.TITLE, 0x10)
    else:
        print(text, file=sys.stderr)


if __name__ == "open":
    open_window()
elif __name__ == "__main__":
    try:
        main()
    except Exception as failure:
        say(failure)
        raise SystemExit(1) from failure

"""CreateClientCode.bat: Python comes to this computer only after a Y, and only the expected file is started.

The file is run as a double click runs it, with nothing of this computer's
Python in sight: PATH, the folders of programs and TEMP are the test's own.
python.org is a small server here that counts what is asked of it, and Python's
installer is a stand-in that writes down its arguments. Only the two lines with
the address and the SHA-256 differ from the real file. Nothing is installed.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import re
import shutil
import string
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(HERE), str(ROOT / "tests/codegen")]
import desktop  # noqa: E402

if __name__ == "__main__":
    desktop.run_on_own_desktop()

import fake_device as fake  # noqa: E402

FILE = "CreateClientCode.bat"
SYSTEM = Path(os.environ["SystemRoot"]) / "System32"
# A folder as people have them.
STRANGE = "\u041c\u043e\u0457 \u043f\u0440\u043e\u0454\u043a\u0442\u0438 (2) & SDK 100%"
INSTALLER = r'''
import json, os, pathlib, shutil, sys
with open(os.environ["STAND_IN_LOG"], "w", encoding="utf-8") as log:
    json.dump(sys.argv[1:], log)
code = int(os.environ.get("STAND_IN_CODE", "0"))
if not code:
    python = pathlib.Path(os.environ["LOCALAPPDATA"], "Programs", "Python", "Python313")
    shutil.copytree(os.environ["STAND_IN_PYTHON"], python)
sys.exit(code)
'''
# In the place of the window: says which Python runs it.
PROGRAM = r'''
import json, os, sys
with open(os.environ["PROGRAM_LOG"], "w", encoding="utf-8") as log:
    json.dump([__name__, __file__, sys.executable, sys.flags.isolated], log)
'''


def stand_in_installer():
    """A Windows program without a console that runs INSTALLER: pip's own launcher does that for its scripts."""
    from pip._vendor import distlib
    text = io.BytesIO()
    with zipfile.ZipFile(text, "w") as archive:
        archive.writestr("__main__.py", INSTALLER)
    launcher = Path(distlib.__file__).with_name("w64.exe").read_bytes()
    return launcher + f'#!"{sys.executable}"\r\n'.encode() + text.getvalue()


class Server:
    """python.org's place: gives one file and counts how often it was asked."""

    def __init__(self, data):
        self.asked = []
        server = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                server.asked.append(self.path)
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *_):
                pass

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_port}/python-installer.exe"
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()


class StartFileTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.installer = stand_in_installer()
        temporary = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(temporary.cleanup)
        # A Python that is a folder of its own, as an installer leaves one.
        venv = Path(temporary.name, "venv")
        subprocess.run([sys.executable, "-m", "venv", "--without-pip", str(venv)], check=True)
        cls.python = Path(temporary.name, "python")
        shutil.copytree(venv / "Scripts", cls.python)
        shutil.copy2(venv / "pyvenv.cfg", cls.python)

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.server = Server(self.installer)
        self.addCleanup(self.server.close)
        self.sdk = self.root / STRANGE
        (self.sdk / "tools/create_client_code").mkdir(parents=True)
        (self.sdk / "tools/create_client_code/main.py").write_text(PROGRAM, encoding="utf-8")
        for name in ("bin", "temp", "local", "programs", "home", "roaming"):
            (self.root / name).mkdir()
        self.env = {"SystemRoot": os.environ["SystemRoot"], "ComSpec": str(SYSTEM / "cmd.exe"),
                    "PATHEXT": ".COM;.EXE;.BAT;.CMD", "PATH": f"{self.root / 'bin'};{SYSTEM}",
                    "TEMP": str(self.root / "temp"), "TMP": str(self.root / "temp"),
                    "LOCALAPPDATA": str(self.root / "local"), "ProgramFiles": str(self.root / "programs"),
                    "USERPROFILE": str(self.root / "home"), "APPDATA": str(self.root / "roaming"),
                    "STAND_IN_LOG": str(self.root / "installer.json"), "STAND_IN_PYTHON": str(self.python),
                    "PROGRAM_LOG": str(self.root / "program.json"), "TELEMETRY_DESKTOP": "telemetry-check"}
        self.write_file()

    def write_file(self, url=None, sha=None):
        """The real file with another address and another sum."""
        real = (ROOT / FILE).read_bytes().replace(b"\r\n", b"\n").decode("ascii")
        text = re.sub(r'(?m)^set "PYTHON_URL=.*"$', lambda _: f'set "PYTHON_URL={url or self.server.url}"', real)
        text = re.sub(r'(?m)^set "PYTHON_SHA256=.*"$', lambda _: 'set "PYTHON_SHA256='
                      + (sha or hashlib.sha256(self.installer).hexdigest()) + '"', text)
        changed = [line for line, other in zip(real.split("\n"), text.split("\n"), strict=True) if line != other]
        self.assertEqual(len(changed), 2)
        (self.sdk / FILE).write_bytes(text.replace("\n", "\r\n").encode("ascii"))

    def start(self, answer=b"", *arguments):
        """What a double click starts. The answer is what is typed; then the input ends."""
        line = f'"{SYSTEM / "cmd.exe"}" /d /s /c ""{self.sdk / FILE}" {" ".join(arguments)}"'
        done = subprocess.run(line, input=answer, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=self.env,
                              cwd=self.root, timeout=120)
        self.code, self.said = done.returncode, " ".join(done.stdout.decode("ascii", "replace").split())
        return self.said

    def log(self, name):
        path = self.root / (name + ".json")
        return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else None

    def assert_nothing_happened(self):
        self.assertEqual(self.server.asked, [])
        self.assertIsNone(self.log("installer"))
        self.assertIsNone(self.log("program"))
        for name in ("temp", "local", "programs", "home", "roaming"):
            self.assertEqual(list((self.root / name).iterdir()), [], name)

    def test_every_answer_but_y_downloads_nothing(self):
        for answer in (b"", b"\r\n", b"\n", b"\r\n\r\n\r\n", b"n", b"N\r\n", b"x\r\n", b" ", b"\x1b", b"\x03", b"\x1a",
                       b"1\r\n", b"q", b"0", b"nY", b"\xd0\x9d"):
            with self.subTest(answer=answer):
                said = self.start(answer)
                self.assertIn("This program needs Python 3.10 or newer, and this computer has none.", said)
                self.assertIn("Install Python 3.13 now?", said)
                self.assertNotEqual(self.code, 0)
                self.assert_nothing_happened()

    def test_closing_the_console_downloads_nothing(self):
        console = subprocess.Popen(f'"{SYSTEM / "conhost.exe"}" "{self.sdk / FILE}"', env=self.env, cwd=self.root,
                                   creationflags=subprocess.CREATE_NEW_CONSOLE)
        try:
            self.wait_for_the_question()
            window = [window for window, (_, kind) in desktop.windows().items() if kind == "ConsoleWindowClass"]
            self.assertEqual(len(window), 1, desktop.windows())
            wm_close = 0x10
            desktop.user32.PostMessageW(window[0], wm_close, 0, 0)
            console.wait(20)
        finally:
            if console.poll() is None:
                console.kill()
        self.assert_nothing_happened()

    def wait_for_the_question(self):
        """Until `choice` waits in the console of this test's own file."""
        ask = ("Get-CimInstance Win32_Process -Filter \"Name='choice.exe'\" | ForEach-Object { (Get-CimInstance "
               "Win32_Process -Filter \"ProcessId=$($_.ParentProcessId)\").CommandLine }")
        for _ in range(20):
            said = subprocess.run([str(SYSTEM / "WindowsPowerShell/v1.0/powershell.exe"), "-NoProfile", "-Command", ask],
                                  capture_output=True, timeout=60).stdout
            if self.root.name.encode() in said:
                return
            time.sleep(0.5)
        self.fail("the question was not asked")

    def test_y_installs_and_opens_the_program(self):
        said = self.start(b"y")
        self.assertEqual(self.server.asked, ["/python-installer.exe"])
        self.assertEqual(self.log("installer"), [
            "/passive", "InstallAllUsers=0", "PrependPath=0", "Include_launcher=0", "AssociateFiles=0",
            "Include_test=0", "Shortcuts=0"])
        self.assertIn("Python is installed. Opening the program...", said)
        name, file, python, isolated = self.log("program")
        self.assertEqual((name, Path(file), isolated), ("open", self.sdk / "tools/create_client_code/main.py", 1))
        self.assertEqual(Path(python), self.root / "local/Programs/Python/Python313/python.exe")
        self.assertEqual(list((self.root / "temp").iterdir()), [])  # The installer is not left behind.
        self.assertEqual(self.code, 0)
        # The second time it is simply there.
        said = self.start()
        self.assertNotIn("Install", said)
        self.assertEqual(len(self.server.asked), 1)

    def test_a_file_that_is_not_the_expected_one_is_not_started(self):
        self.write_file(sha="0" * 64)
        said = self.start(b"Y")
        self.assertEqual(len(self.server.asked), 1)
        self.assertIsNone(self.log("installer"))
        self.assertIn("The downloaded file is not the one expected, so it was not started. Start this file again.", said)
        self.assertEqual(list((self.root / "temp").iterdir()), [])

    def test_no_network(self):
        self.write_file(url=f"http://127.0.0.1:{fake.free_port()}/python-installer.exe")
        said = self.start(b"Y")
        self.assertIn("Python could not be downloaded: www.python.org does not answer. Connect to the internet and "
                      "start this file again, or install Python from a USB stick: any version from 3.10.", said)
        self.assertIsNone(self.log("installer"))

    def test_an_installer_that_was_cancelled(self):
        self.env["STAND_IN_CODE"] = "1602"
        said = self.start(b"Y")
        self.assertIn("Python was not installed: its installer ended with 1602.", said)
        self.assertIsNone(self.log("program"))

    def python_that_says(self, code, name="python"):
        """A command of that name in the path, as pyenv puts one there: a .bat."""
        (self.root / "bin" / (name + ".bat")).write_text(f"@exit /b {code}\r\n")

    def test_a_python_that_is_too_old(self):
        self.python_that_says(3108)
        said = self.start(b"n")
        self.assertIn("This computer has Python 3.8; this program needs 3.10 or newer. Install Python 3.13 beside it? "
                      "Nothing that uses 3.8 changes.", said)
        self.assert_nothing_happened()

    def test_a_python_that_is_none(self):
        """Windows' own python.exe that only opens the Store, a py without a Python, one that ends in an error."""
        for name, code in (("python", 9009), ("py", 103), ("python3", 1)):
            self.python_that_says(code, name)
        self.assertIn("this computer has none", self.start(b"n"))
        self.assert_nothing_happened()

    def test_a_python_without_tk(self):
        """The same version is not installed over the one that is there."""
        self.python_that_says(3213)
        said = self.start(b"Y")
        self.assertIn("This computer has Python 3.13, but without Tk", said)
        self.assert_nothing_happened()

    def test_a_python_that_is_there_is_used(self):
        """From the path, behind a .bat; or in the folder of an installer that was told to leave the path alone."""
        (self.root / "bin/python.bat").write_text(f'@"{self.python / "python.exe"}" %*\r\n')
        self.assertNotIn("Install", self.start())
        self.assertEqual(Path(self.log("program")[2]), self.python / "python.exe")
        (self.root / "bin/python.bat").unlink()
        folder = self.root / "programs/Python312"
        shutil.copytree(self.python, folder)
        self.start()
        self.assertEqual(Path(self.log("program")[2]), folder / "python.exe")
        self.assertEqual(self.server.asked, [])

    def test_for_another_program_only_python_is_seen_to(self):
        self.start(b"Y", "--python-only")
        self.assertEqual((self.code, self.log("program")), (0, None))
        self.assertIsNotNone(self.log("installer"))

    def test_the_file_alone_says_that_the_rest_is_missing(self):
        """Opened from inside a zip file, Windows unpacks only this one."""
        shutil.rmtree(self.sdk / "tools")
        said = self.start(b"Y")
        self.assertIn("Unpack the whole zip file into a folder first", said)
        self.assert_nothing_happened()

    def test_what_it_would_download(self):
        text = (ROOT / FILE).read_text(encoding="ascii")
        self.assertRegex(text, r'PYTHON_URL=https://www\.python\.org/ftp/python/3\.13\.\d+/python-3\.13\.\d+-amd64\.exe"')
        self.assertRegex(text, r'PYTHON_SHA256=[0-9a-f]{64}"')
        # py and python of Windows' newer Python would install one when they are only asked.
        self.assertIn('set "PYTHON_MANAGER_AUTOMATIC_INSTALL=false"', text)
        self.assertLess(text.index("AUTOMATIC_INSTALL"), text.index("call :look"))


class RealWindowTests(unittest.TestCase):
    """The whole program by its real start file, from folders that are not easy."""

    def copy_to(self, folder):
        for name in ("CreateClientCode.bat", "VERSION", "pyproject.toml"):
            folder.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / name, folder)
        for name in ("tools/create_client_code", "tools/telemetry_codegen", "tools/pyserial", "lib/client/web"):
            shutil.copytree(ROOT / name, folder / name, ignore=shutil.ignore_patterns("__pycache__"))
        return folder

    def opens(self, folder):
        """Starts it, finds the window, closes it as its X does."""
        python = folder.parent / "bin"
        python.mkdir(exist_ok=True)
        (python / "python.bat").write_text(f'@"{sys.executable}" %*\r\n')
        env = {**os.environ, "PATH": f"{python};{SYSTEM}", "APPDATA": str(folder.parent / "roaming")}
        before = sorted(str(path) for path in folder.rglob("*"))
        done = subprocess.run(f'"{SYSTEM / "cmd.exe"}" /d /s /c ""{folder / FILE}""', stdin=subprocess.DEVNULL, env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        self.assertEqual((done.returncode, done.stdout), (0, b""))
        end = time.monotonic() + 30
        found = []
        while not found and time.monotonic() < end:
            found = [window for window, (title, _) in desktop.windows().items() if title == "Create client code"]
            time.sleep(0.1)
        self.assertEqual(len(found), 1, desktop.windows())
        desktop.user32.PostMessageW(found[0], 0x10, 0, 0)
        while found[0] in desktop.windows() and time.monotonic() < end:
            time.sleep(0.1)
        self.assertNotIn(found[0], desktop.windows())
        return before == sorted(str(path) for path in folder.rglob("*"))

    def test_a_strange_folder_that_is_read_only(self):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temporary:
            folder = self.copy_to(Path(temporary) / STRANGE)
            who = os.environ["USERNAME"]
            denied = "(OI)(CI)(WD,AD,WEA,WA)"
            subprocess.run([str(SYSTEM / "icacls.exe"), str(folder), "/deny", f"{who}:{denied}"], check=True,
                           capture_output=True)
            try:
                with self.assertRaises(PermissionError):
                    (folder / "new").write_text("")
                self.assertTrue(self.opens(folder))
            finally:
                subprocess.run([str(SYSTEM / "icacls.exe"), str(folder), "/remove:d", who], capture_output=True)

    def test_a_folder_on_another_drive(self):
        import ctypes
        fixed = 3
        others = [f"{letter}:\\" for letter in string.ascii_uppercase if f"{letter}:" != os.environ["SystemDrive"]
                  and ctypes.windll.kernel32.GetDriveTypeW(f"{letter}:\\") == fixed]
        for drive in others:
            try:
                with tempfile.TemporaryDirectory(dir=drive, ignore_cleanup_errors=True) as temporary:
                    self.opens(self.copy_to(Path(temporary) / "Telemetry SDK"))
                return
            except PermissionError:
                continue
        self.skipTest("this computer has no other drive that can be written")


if __name__ == "__main__":
    unittest.main(verbosity=2)

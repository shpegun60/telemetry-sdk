# Create client code: checks

Checks of [the window and its start file](../../tools/create_client_code/README.md).
They run on Windows only, need Python 3.10 with Tk and nothing else, and no
device:

```bat
python tests\create_client_code\test_window.py
python tests\create_client_code\test_start_file.py
```

Both programs start themselves once more on a Windows desktop of their own
([desktop.py](desktop.py)). No window of theirs appears on the screen, nothing
takes the keyboard away, and no key or click is sent: the window is driven by
Tk's own calls, the console by what stands at its input.

- `test_window.py` makes every state of the window with a small device of its
  own, folders it writes and, for a full disk or a script that breaks off,
  [a stand-in for the generator](troubled_generator.py). Each state's heading,
  text and buttons are compared with the table in the tool's README. The names
  of states the window knows must be exactly those the generator can give.
- `test_start_file.py` runs `CreateClientCode.bat` with no Python in sight. A
  small server here is in python.org's place and counts what is asked of it; a
  stand-in is in the place of Python's installer. Every answer but Y, the end of
  the input and the closed console must leave the server unasked and the
  computer as it was. A file with another SHA-256 must not be started. The
  last tests open the real window from a folder with spaces, Cyrillic letters,
  a parenthesis and a percent sign, that is read-only, and from another drive
  where there is one. Nothing is installed or removed.

What the generator itself does, the update that is stopped at every step
included, is checked in [codegen](../codegen/README.md).

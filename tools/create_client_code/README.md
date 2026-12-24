# The window that makes client code

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

How to use it is told in [Create client code](../../doc/codegen/CreateClientCode.md). This page is for whoever
changes the program or writes another window over the same generator.

`CreateClientCode.bat` in the SDK's folder finds a Python and starts `main.py`. The rest is Python 3.10 with its own
Tk; [pyserial](../pyserial) comes with the SDK, so nothing else is ever downloaded.

| File | What is in it |
|---|---|
| `main.py` | Opens the window; `CreateClientCode.bat` runs it |
| `window.py` | The parts of the page, the focus, the keyboard |
| `words.py` | What is said for each state |
| `look.py` | Colours, letters, distances, the icon |
| `script.py` | Runs `tools/telemetry_codegen` as a process of its own and listens to it |
| `settings.py` | What is remembered between two starts |

## One generator

The window asks [the generator](../telemetry_codegen) and shows what it answers. Which folder, which name, what
happens to a file, whether a folder belongs to this device and what the example is, is decided there only:

```sh
python -I tools/telemetry_codegen fetch --link tcp --host 192.168.1.10 --port 5577 --identity --json --output D/descriptor.bin
python -I tools/telemetry_codegen generate D/descriptor.bin --plan --inside --json --client-runtime --output FOLDER
python -I tools/telemetry_codegen generate ...   # the arguments the plan gives as "create", and --json
```

Each question is a process, so the window goes on answering whatever the device or the disk does, and Cancel only has
to end that process. The answers are described in [Code generator](../../doc/codegen/CodeGenerator.md#answers-for-a-program).

## What it says

Every state the generator can answer with, and what a person reads. The Telemetry client's own window shows the same
states, so a word is changed here first. `tests/create_client_code` makes each state for real and compares the window
with this table; a state in the generator that has no row, or the other way round, fails there too.

| State | Heading | Words | Buttons |
|---|---|---|---|
| `device-busy` | The device is busy with another program | It answered at {host}:{port} and closed the connection at once: a device talks to one program at a time. Disconnect the other program, then press Read device. Or save the file telemetry/descriptor.bin from the Telemetry client and open it here. | Open a file... |
| `no-answer`, network | No answer from {host} | Is the device on, and on the same network as this computer? Check the address, then press Read device. | Open a file... |
| `no-answer`, serial | No answer on {port} | Is the device running, and at {baud} baud? | |
| `nothing-on-port` | {host} is there, but nothing answers on port {port} | Check the port. The device's firmware may also not have started its server yet. | |
| `unknown-name` | No device is called {host} on this network | Check the name, or type the device's address in numbers. | |
| `not-telemetry`, network | Something answers there, but it is not a Telemetry device | Check the address and the port. | |
| `not-telemetry`, serial | Something answers there, but it is not a Telemetry device | Check the port and the baud rate ({baud}). | |
| `no-descriptor` | This device does not describe itself | It answers, but has no file /telemetry/descriptor.bin, so no code can be made for it. Its firmware has to serve one. | See how |
| `port-in-use` | {port} is in use by another program | Close it there, then press Read device. | |
| `port-missing` | There is no port {port} now | Is the device plugged in? | |
| `stopped` | The device stopped answering | {read} of {size} KB were read. Nothing was created. | |
| `read-failed` | The device could not be read | {reason} | |
| `read` | in the page: the device takes the place of the form | | |
| `ports` | in the page: the list of serial ports | | |
| `descriptor-newer` | This device is newer than this program | It describes itself in format {format}; this program reads {reads}. Get the newer version of this program. | Open the download page |
| `descriptor-older` | This device's firmware is older than this program | It describes itself in format {format}; this program reads {reads}. Build the firmware with Telemetry SDK 1.0 or newer. | Another device |
| `not-a-descriptor` | This file is not a device's description | Choose the file descriptor.bin that was saved from a device. | Open a file... |
| `descriptor-damaged`, device | The description did not arrive whole | Read the device again. | |
| `descriptor-damaged`, file | The description did not arrive whole | Save it from the device again. | Open a file... |
| `new` | in the page: the list of files | | Create {count} files |
| `options-changed` | in the page: the list of files | | Update {count} files |
| `device-changed` | {name} has changed since this code was created | {new} values are new, {gone} is gone. | Update {count} files |
| `up-to-date` | This code is up to date | All {count} files are here already and are the same. | Open folder |
| `changed-by-hand` | {changed} files here were changed by hand | The new files would replace them. Your versions are kept beside the new ones, with .mine added to the name, so nothing you wrote is lost. Or choose another folder. | Update {count} files, keep mine |
| `another-device` | This folder holds the code of another device | Only {known} of its {names} names are in {name}. Use a folder of its own, or replace that code; it can be created again from the other device. | Use {folder} / Replace it |
| `file-in-the-way` | A file of yours stands where the code goes | {path} was not created by this program. Move it, or choose another folder. | Browse... |
| `no-target` | in the page: under the languages | Choose at least one language. | |
| `bad-namespace`, digit | in the page: under the namespace | {word} begins with a digit. | Use {suggested} |
| `bad-namespace`, cpp-word | in the page: under the namespace | {word} is a word of C++. | Use {suggested} |
| `bad-namespace`, letters | in the page: under the namespace | Only Latin letters, digits and _ are possible. | Use {suggested} |
| `bad-namespace`, js-word | in the page: under the namespace | {word} is a word of JavaScript. | Use {suggested} |
| `bad-namespace`, underscore | in the page: under the namespace | A part of the name cannot begin with _ or hold two of them together. | Use {suggested} |
| `bad-namespace`, taken | in the page: under the namespace | {word} is a name the SDK uses itself. | Use {suggested} |
| `bad-namespace`, empty | in the page: under the namespace | The code needs a name. | Use {suggested} |
| `no-folder` | in the page: under the folder | Choose a folder for the code. | |
| `disk-full` | The disk is full | The code needs {need} and {disk} has {free} free. Nothing in the folder was changed. | Browse... |
| `not-permitted` | You may not create files in {folder} | Choose another folder. Nothing was changed. | Browse... |
| `folder-held` | Another program is using this folder | Often it is an editor or a terminal opened in it. Close it there, then press Update again. Nothing in the folder was changed. | |
| `failed` | The files could not be created | {reason}. Nothing in the folder was changed. | |
| `created` | in the page: what to do next | {count} files created | Open folder |

"Nothing in the folder was changed" is said only when the generator looked and says so (`unchanged`).

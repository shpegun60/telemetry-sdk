"""The generator, with a trouble around it that cannot be made for real on every computer.

The window starts this in the generator's place. TELEMETRY_TROUBLE names what
the disk or the port does; the generator itself is the real one and finds out
as it always does. COM ports are never opened: the names here are invented.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import errno
import os
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "tests/codegen")]

import cut  # noqa: E402
from tools.telemetry_codegen import cli, publication, streams  # noqa: E402


def full(_, step):
    if step.grows:
        raise OSError(errno.ENOSPC, "No space left on device")


def forbidden(_, step):
    raise PermissionError(errno.EACCES, "Permission denied", step.paths[-1])


def broken(_, step):
    raise OSError(errno.EIO, "Input/output error")


def slow(number, _):
    if number == 1:
        time.sleep(3)


def port_that_says(text):
    class Port:
        def __init__(self, *_):
            raise streams.pyserial("serial").SerialException(text)
    return Port


def ports(*found):
    streams.serial_ports = lambda: [{"port": port, "description": text, "usb": usb} for port, text, usb in found]


def main():
    trouble = os.environ["TELEMETRY_TROUBLE"]
    ports(("COM3", "USB Serial Device", True), ("COM4", "Standard Serial over Bluetooth link", False))
    if trouble in ("full", "forbidden", "broken", "slow"):
        # Only while files are being made: the plan has to come through.
        if "--plan" not in sys.argv:
            folder = next(value for before, value in zip(sys.argv, sys.argv[1:]) if before == "--output")
            if trouble != "slow":
                publication.time.sleep = lambda _: None  # A held folder is asked for again and again.
            cut.Watch().on(Path(folder).parent, {"full": full, "forbidden": forbidden, "broken": broken,
                                                 "slow": slow}[trouble])
    elif trouble == "port-in-use":
        streams.SerialExchange = port_that_says(
            "could not open port 'COM3': PermissionError(13, 'Access is denied.', None, 5)")
    elif trouble == "port-missing":
        streams.SerialExchange = port_that_says(
            "could not open port 'COM3': FileNotFoundError(2, 'The system cannot find the file specified.', None, 2)")
    elif trouble == "port-broken":
        streams.SerialExchange = port_that_says("Cannot configure port, something went wrong.")
    elif trouble == "no-answer-at-all":
        raise SystemExit("the generator is not there")
    return cli.main()


if __name__ == "__main__":
    raise SystemExit(main())

"""The four texts of /telemetry/identity.bin: id, name, model and firmware.

The bytes and their limits are those of lib/wire/IdentityWire.hpp. A device
without the file, or with one this reader does not know, has no name here:
nothing else depends on it.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import re
import struct
from typing import NamedTuple

HEADER, LONGEST_FILE, LONGEST_TEXT = 12, 512, 64


class Identity(NamedTuple):
    id: str = ""
    name: str = ""
    model: str = ""
    firmware: str = ""


def parse_identity(data):
    """An Identity, or None when the bytes are not one."""
    if not HEADER <= len(data) <= LONGEST_FILE:
        return None
    magic, version, flags, total, count = struct.unpack_from("<4s4H", data)
    if magic != b"TID1" or version != 1 or flags or total != len(data) or count < 4:
        return None
    texts, offset = [], HEADER
    for _ in range(4):
        if offset + 2 > len(data):
            return None
        length, = struct.unpack_from("<H", data, offset)
        raw = data[offset + 2:offset + 2 + length]
        offset += 2 + length
        if len(raw) != length or length > LONGEST_TEXT:
            return None
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            return None
        if re.search("[\\x00-\\x1f\\x7f-\\x9f]", text):
            return None
        texts.append(text)
    if not re.fullmatch("[A-Za-z0-9][A-Za-z0-9._-]*", texts[0]):
        return None
    return Identity(*texts)

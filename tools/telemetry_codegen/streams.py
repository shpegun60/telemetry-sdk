"""Resource packets over TCP and over a serial port, as the SDK's devices speak them.

TCP carries the packets as they are: how long a reply is follows from the
request, which is why one request waits at a time. A serial port carries each
packet in a COBS frame with its length and a CRC-16; a damaged frame is dropped.
A device may also send what it pushes to its last client - TEQ1 packets - and
those are skipped. pyserial comes with the SDK as one pinned file, and is loaded
from there only when a serial port is asked for.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import hashlib
import importlib
from pathlib import Path
import socket
import struct
import sys
import time

from .resource import ResourceError

PYSERIAL = Path(__file__).resolve().parents[1] / "pyserial/pyserial-3.5-py2.py3-none-any.whl"
PYSERIAL_SHA256 = "c4451db6ba391ca6ca299fb3ec7bae67a5c55dde170964c7a14ceefec02f2cf0"
LIST, STAT, READ = 1, 2, 3
PUSH = b"TEQ1"
PUSH_HEADER = 32
# A serial packet's largest body, as lib/integration/serial/Profile.hpp has it.
SERIAL_BODY = 2048


class NotTelemetry(ResourceError):
    """Bytes came that are no reply to what was asked."""


class Closed(ResourceError):
    """The other side ended the connection; `answered` tells whether it had said anything."""

    def __init__(self, answered):
        super().__init__("the device closed the connection")
        self.answered = answered


class SerialUnavailable(ResourceError):
    """pyserial is not the file that belongs to this SDK, or is not there."""


def _reply_length(request, head):
    """Bytes of the whole reply as far as `head` tells, or how many it takes to tell."""
    if request[0] == STAT:
        return 6
    return 12 if len(head) < 12 else 12 + struct.unpack_from("<H", head, 10)[0]


def _begins_reply(request, head):
    """Whether these bytes can begin the reply. Its first is a status, and one that this program does not know is of a
    device made later; a refusal has no data and is not the last piece of anything."""
    if head[0] == PUSH[0]:
        return False
    return request[0] == STAT or len(head) < 12 or head[9] <= 1 and (head[0] == 0 or head[9:12] == bytes(3))


class TcpExchange:
    """One connection to a device; use as a context manager.

    timeout: for the connection, and for the device to go on with a reply.
    """

    def __init__(self, host, port, timeout=5.0):
        if not 1 <= port <= 65535 or not 0 < timeout <= 300:
            raise ValueError("a port is from 1 to 65535, a timeout from 0 to 300 seconds")
        self.host, self.port, self.timeout = host, port, timeout
        self.answered = False

    def __enter__(self):
        self.socket = socket.create_connection((self.host, self.port), self.timeout)
        self.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        return self

    def __exit__(self, *_):
        self.socket.close()

    def _receive(self, count):
        result = b""
        while len(result) < count:
            try:
                part = self.socket.recv(count - len(result))
            except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
                part = b""
            if not part:
                raise Closed(self.answered)
            self.answered = True
            result += part
        return result

    def __call__(self, request):
        try:
            self.socket.sendall(request)
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            raise Closed(self.answered) from None
        while True:
            head = self._receive(1)
            if head != PUSH[:1]:
                break
            head += self._receive(PUSH_HEADER - 1)
            if head[:4] != PUSH:
                raise NotTelemetry("the reply is not a Resource packet")
            self._skip(struct.unpack_from("<I", head, 20)[0])
        while len(head) < _reply_length(request, head):
            head += self._receive(_reply_length(request, head) - len(head))
            if not _begins_reply(request, head):
                raise NotTelemetry("the reply is not a Resource packet")
        return head

    def _skip(self, count):
        while count:
            count -= len(self._receive(min(count, 65536)))


def crc16(data):
    """CRC-16/MODBUS, the serial profile's."""
    result = 0xFFFF
    for byte in data:
        result ^= byte
        for _ in range(8):
            result = (result >> 1) ^ 0xA001 if result & 1 else result >> 1
    return result


def frame(packet):
    """COBS of u16 length, packet and CRC, ended by a zero; the length counts the CRC too."""
    body = struct.pack("<H", len(packet) + 2) + packet
    body += struct.pack("<H", crc16(packet))
    result = bytearray()
    for block in body.split(b"\0"):
        while len(block) >= 254:
            result += b"\xff" + block[:254]
            block = block[254:]
        result += bytes([len(block) + 1]) + block
    return bytes(result) + b"\0"


def unframe(data):
    """The packet of one frame without its zero, or None when it is damaged."""
    body, index = bytearray(), 0
    while index < len(data):
        code = data[index]
        if code == 0 or index + code > len(data):
            return None
        body += data[index + 1:index + code]
        index += code
        if code != 0xFF and index < len(data):
            body.append(0)
    if len(body) < 4 or struct.unpack_from("<H", body)[0] != len(body) - 2:
        return None
    packet = bytes(body[2:-2])
    return packet if crc16(packet) == struct.unpack_from("<H", body, len(body) - 2)[0] else None


def _answers(request, packet):
    """Whether a packet can be the reply: a push or a late reply to another client is not."""
    return bool(packet) and len(packet) == _reply_length(request, packet) and _begins_reply(request, packet)


def pyserial(name="serial"):
    """The pinned pyserial of the SDK; an installed one where the SDK is only the Python package."""
    if PYSERIAL.is_file():
        if hashlib.sha256(PYSERIAL.read_bytes()).hexdigest() != PYSERIAL_SHA256:
            raise SerialUnavailable(f"{PYSERIAL.name} is not the file that belongs to this program")
        if str(PYSERIAL) not in sys.path:
            sys.path.insert(0, str(PYSERIAL))
    try:
        return importlib.import_module(name)
    except ImportError as error:
        raise SerialUnavailable("a serial port needs pyserial 3.5: " + str(error)) from error


def serial_ports():
    """The ports of this computer, without opening one: name, description, whether it is USB."""
    found = pyserial("serial.tools.list_ports").comports()
    return [{"port": port.device, "description": _description(port), "usb": port.vid is not None}
            for port in sorted(found, key=lambda port: _natural(port.device))]


def _description(port):
    """Windows repeats the port in it: "USB Serial Device (COM3)"."""
    text = (port.description or "").removesuffix(f" ({port.device})")
    return "" if text in ("n/a", port.device) else text


def _natural(name):
    digits = "".join(char for char in name if char.isdigit())
    return name.rstrip("0123456789"), int(digits or 0)


class SerialExchange:
    """One serial port, 8N1; use as a context manager.

    timeout: how long the device may stay silent, beyond what the bytes take
    at this baud rate.
    """

    def __init__(self, port, baud=115200, timeout=2.0):
        if not 1200 <= baud <= 4000000 or not 0 < timeout <= 300:
            raise ValueError("a baud rate is from 1200 to 4000000, a timeout from 0 to 300 seconds")
        self.port, self.baud, self.timeout = port, baud, timeout
        self.answered = False  # A whole reply came.
        self.heard = False  # Any byte came.

    def __enter__(self):
        self.serial = pyserial().serial_for_url(self.port, baudrate=self.baud, timeout=0.05, write_timeout=self.timeout)
        # What an earlier program left unread or half sent is no part of this conversation.
        self.serial.reset_input_buffer()
        self.serial.write(b"\0")
        return self

    def __exit__(self, *_):
        self.serial.close()

    def __call__(self, request):
        self.serial.write(frame(request))
        end = time.monotonic() + self.timeout + (len(request) + SERIAL_BODY + 24) * 10 / self.baud
        received = bytearray()
        while time.monotonic() < end:
            received += self.serial.read(max(1, self.serial.in_waiting))
            self.heard = self.heard or bool(received)
            while b"\0" in received:
                data, _, received = received.partition(b"\0")
                packet = unframe(data)
                if packet is not None and _answers(request, packet):
                    self.answered = True
                    return packet
        if self.heard and not self.answered:
            raise NotTelemetry("bytes came, but no reply")
        raise socket.timeout("no reply")

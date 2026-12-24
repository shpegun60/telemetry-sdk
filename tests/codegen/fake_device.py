"""Devices that are none: small servers that behave as a device, or as something in its place, can.

Each one serves on a free port of this computer. `serial_url` reaches the
serial one through pyserial's own socket:// port, so no port of the computer is
touched. A real device answers one program at a time; so does this one.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from contextlib import contextmanager
from pathlib import Path
import socket
import struct
import sys
import threading

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.telemetry_codegen.streams import frame, unframe  # noqa: E402

DESCRIPTOR, IDENTITY = "/telemetry/descriptor.bin", "/telemetry/identity.bin"
REQUEST_BYTES = {1: 9, 2: 5, 3: 13}
PUSH = b"TEQ1" + bytes(16) + struct.pack("<I", 5) + bytes(8) + b"push!"


def identity(unit="MD-0042", name="Motor drive", model="MD7", firmware="1.4.2"):
    texts = b"".join(struct.pack("<H", len(text.encode())) + text.encode() for text in (unit, name, model, firmware))
    return struct.pack("<4s4H", b"TID1", 1, 0, 12 + len(texts), 4) + texts


class Files:
    """Answers LIST, STAT and READ as a device does, and notes every request it was given."""

    def __init__(self, files, chunk=600):
        self.files, self.chunk, self.requests = list(files.items()), chunk, []

    def __call__(self, packet):
        self.requests.append(packet)
        if packet[0] == 1:
            names = b"".join(struct.pack("<H", len(name)) + name.encode() for name, _ in self.files)
            return struct.pack("<BQBH", 0, len(self.files), 1, len(names)) + names
        index = struct.unpack_from("<I", packet, 1)[0]
        data = self.files[index][1]
        if packet[0] == 2:
            return struct.pack("<BIB", 0, len(data), 1)
        start = struct.unpack_from("<Q", packet, 5)[0]
        part = data[start:start + self.chunk]
        end = start + len(part)
        return struct.pack("<BQBH", 0, end, int(end == len(data)), len(part)) + part


@contextmanager
def server(serve):
    """serve(connection) for each connection, until the end of the block. Gives the port."""
    listener = socket.create_server(("127.0.0.1", 0))
    connections, ending = [], threading.Event()

    def accept():
        while not ending.is_set():
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            connections.append(connection)
            try:
                serve(connection)
            except OSError:
                pass

    thread = threading.Thread(target=accept, daemon=True)
    thread.start()
    try:
        yield listener.getsockname()[1]
    finally:
        ending.set()
        for connection in (listener, *connections):
            try:
                connection.shutdown(socket.SHUT_RDWR)  # On Linux a close alone wakes nobody who waits on it.
            except OSError:
                pass
            connection.close()
        thread.join(5)


def _whole(connection, count):
    data = b""
    while len(data) < count:
        part = connection.recv(count - len(data))
        if not part:
            raise ConnectionResetError
        data += part
    return data


def over_tcp(files, before=b"", replies=None):
    """A device on TCP. before: bytes it sends ahead of each reply; replies: how many it gives, then silence."""
    def serve(connection):
        given = 0
        while True:
            kind = _whole(connection, 1)
            packet = kind + _whole(connection, REQUEST_BYTES[kind[0]] - 1)
            if replies is None or given < replies:
                connection.sendall(before + files(packet))
            given += 1
    return serve


def over_serial(files, noise=b""):
    """A device on a serial line, which has said something to nobody before."""
    def serve(connection):
        received = b""
        while True:
            part = connection.recv(4096)
            if not part:
                return
            received += part
            while b"\0" in received:
                data, _, received = received.partition(b"\0")
                packet = unframe(data)
                if packet is not None:
                    connection.sendall(noise + frame(PUSH) + frame(files(packet)))
    return serve


def closing(connection):
    """Busy: a device closes a second connection at once."""
    connection.close()


def silent(connection):
    while connection.recv(4096):
        pass


def web_server(connection):
    connection.recv(4096)
    connection.sendall(b"HTTP/1.1 400 Bad Request\r\n\r\n")


def babble(connection):
    """A serial line at another baud rate: bytes, but no frame."""
    connection.recv(4096)
    connection.sendall(b"\x9c\x00\xf3\x80\x1c" * 20)


def serial_url(port):
    return f"socket://127.0.0.1:{port}"


def free_port():
    """A port nobody listens on."""
    with socket.create_server(("127.0.0.1", 0)) as listener:
        return listener.getsockname()[1]

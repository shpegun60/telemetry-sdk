"""Bounded Descriptor download over complete Resource protocol packets.

The exchange callback owns transport framing, timeouts and peer identity. UDP
is provided because a datagram already supplies one complete packet; the
streams, TCP and a serial port, are in streams.py. No RPC dependency is involved.
Only LIST, STAT and READ are ever sent: nothing is written to a device.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from dataclasses import dataclass
import socket
import struct
from typing import Callable

from .parser import Limits, parse


DESCRIPTOR_PATH = "/telemetry/descriptor.bin"
IDENTITY_PATH = "/telemetry/identity.bin"


class ResourceError(ValueError):
    """An invalid or unsuccessful Resource exchange."""


class MissingPath(ResourceError):
    """The device answers, but does not serve the file."""


class Refused(ResourceError):
    """The device answers in order and gives no file, or one past the limit: nothing was damaged on the way."""


# telemetry::resource::Status, lib/resource/Types.hpp.
STATUSES = ("Ok", "InvalidFile", "NotReadable", "NotWritable", "InvalidCursor", "CursorExpired", "BufferTooSmall",
            "InvalidData", "InternalError", "NoRoom", "Busy")


def _refused(status):
    if status >= len(STATUSES):  # A device made later than this program.
        return Refused(f"The device reported an error this program does not know (number {status}).")
    return Refused(f"The device refused: {STATUSES[status]} (Resource status {status}).")


def _chunk(data):
    if not isinstance(data, bytes) or len(data) < 12:
        raise ResourceError("short Resource chunk reply")
    status, cursor, eof, count = struct.unpack_from("<BQBH", data)
    if eof > 1 or len(data) != 12 + count:
        raise ResourceError("invalid Resource chunk reply")
    if status:
        raise _refused(status)
    return cursor, bool(eof), data[12:]


def _paths(payload):
    result = []
    offset = 0
    while offset < len(payload):
        if len(payload) - offset < 2:
            raise ResourceError("short LIST path length")
        length = struct.unpack_from("<H", payload, offset)[0]
        offset += 2
        if length < 2 or length > len(payload) - offset:
            raise ResourceError("invalid LIST path length")
        raw = payload[offset:offset + length]
        offset += length
        if (raw[:1] != b"/" or raw[-1:] == b"/" or b"\\" in raw or
                any(c < 32 or c == 127 for c in raw) or
                any(c in (b"", b".", b"..") for c in raw[1:].split(b"/"))):
            raise ResourceError("invalid LIST path")
        try:
            result.append(raw.decode("utf-8", errors="strict"))
        except UnicodeDecodeError as error:
            raise ResourceError("LIST path is not UTF-8") from error
    return result


class Files:
    """The files of one device: found by LIST, read by STAT and READ, within the packet budget."""

    def __init__(self, exchange: Callable[[bytes], bytes], max_files=65536, max_packets=65536):
        if (type(max_files) is not int or type(max_packets) is not int
                or not 1 <= max_files <= 65536 or not 1 <= max_packets <= 65536):
            raise ValueError("invalid Resource traversal limit")
        self._exchange, self._max_files, self._budget = exchange, max_files, max_packets

    def _request(self, packet):
        if self._budget == 0:
            raise ResourceError("Resource packet limit exceeded")
        self._budget -= 1
        return self._exchange(packet)

    def find(self, *wanted):
        """The index of each wanted path that the device lists. LIST cursors are file indexes."""
        cursor, index, seen, found = 0, 0, set(), {}
        while True:
            if cursor in seen:
                raise ResourceError("cyclic LIST cursor")
            seen.add(cursor)
            next_cursor, eof, payload = _chunk(self._request(struct.pack("<BQ", 1, cursor)))
            paths = _paths(payload)
            if next_cursor != index + len(paths) or next_cursor > self._max_files:
                raise ResourceError("LIST cursor/count mismatch or file limit exceeded")
            for offset, candidate in enumerate(paths):
                if candidate in wanted:
                    if candidate in found:
                        raise ResourceError("ambiguous descriptor path")
                    found[candidate] = index + offset
            index = next_cursor
            if eof:
                return found
            if not paths or next_cursor == cursor:
                raise ResourceError("LIST made no progress")
            cursor = next_cursor

    def read(self, index, min_bytes, max_bytes, progress=lambda read, size: None):
        """One file whole. READ cursors are opaque and are only checked for progress/cycles."""
        stat = self._request(struct.pack("<BI", 2, index))
        if not isinstance(stat, bytes) or len(stat) != 6:
            raise ResourceError("invalid STAT reply")
        status, size, flags = struct.unpack("<BIB", stat)
        if flags & ~7:
            raise ResourceError("invalid STAT reply")
        if status:
            raise _refused(status)
        if not flags & 1:
            raise Refused("The device lists the file as not readable.")
        if size > max_bytes:
            raise Refused(f"The file is {size:,} bytes, past the byte limit of {max_bytes:,}.")
        if size < min_bytes:
            raise ResourceError(f"The file is {size} bytes, too short to be one")
        progress(0, size)
        result, seen, cursor = bytearray(), set(), 0
        while True:
            if cursor in seen:
                raise ResourceError("cyclic READ cursor")
            seen.add(cursor)
            next_cursor, eof, payload = _chunk(self._request(struct.pack("<BIQ", 3, index, cursor)))
            if len(payload) > size - len(result):
                raise ResourceError("READ exceeds the advertised descriptor size")
            result.extend(payload)
            progress(len(result), size)
            if eof:
                if len(result) != size:
                    raise ResourceError("READ ended before the advertised descriptor size")
                return bytes(result)
            if not payload or next_cursor == cursor:
                raise ResourceError("READ made no progress")
            cursor = next_cursor


def _descriptor_limit(max_bytes):
    if type(max_bytes) is not int or not 64 <= max_bytes <= Limits().descriptor_bytes:
        raise ValueError("descriptor byte limit must tighten the production ceiling")
    return max_bytes


def fetch(exchange: Callable[[bytes], bytes], path=DESCRIPTOR_PATH, *,
          max_bytes=Limits().descriptor_bytes, max_files=65536, max_packets=65536):
    """Find an exact LIST path, STAT it, READ it, then validate wire v3 fully.

    The final descriptor fingerprint is validated by the one production parser.
    """
    max_bytes = _descriptor_limit(max_bytes)
    files = Files(exchange, max_files, max_packets)
    found = files.find(path)
    if path not in found:
        raise MissingPath(f"descriptor path not found: {path}")
    data = files.read(found[path], 64, max_bytes)
    parse(data)
    return data


def fetch_device(exchange: Callable[[bytes], bytes], path=DESCRIPTOR_PATH, progress=lambda read, size: None):
    """The descriptor's bytes, not yet validated, and the identity file's, or None without one.

    The identity only gives a name. A device whose identity cannot be read
    still describes itself, so what is wrong with it stops nothing here.
    """
    files = Files(exchange)
    found = files.find(path, IDENTITY_PATH)
    if path not in found:
        raise MissingPath(f"descriptor path not found: {path}")
    data = files.read(found[path], 0, Limits().descriptor_bytes, progress)
    identity = None
    if IDENTITY_PATH in found:
        try:
            identity = files.read(found[IDENTITY_PATH], 1, 512)
        except (ResourceError, OSError):
            pass
    return data, identity


@dataclass
class UdpExchange:
    """Connected datagram adapter; one request and one reply per exchange.

    The peer must implement Resource packets directly in UDP datagrams. This
    does not add retransmission or authentication and is unsuitable when that
    peer uses another framing protocol. Use as a context manager.
    """

    host: str
    port: int
    timeout: float = 2.0

    def __enter__(self):
        if not 1 <= self.port <= 65535 or not 0 < self.timeout <= 300:
            raise ValueError("invalid UDP port or timeout")
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            self.socket.settimeout(self.timeout)
            self.socket.connect((self.host, self.port))
        except BaseException:
            self.socket.close()
            raise
        return self

    def __call__(self, request):
        self.socket.send(request)
        # This exceeds the maximum IPv4 datagram payload, including its reply
        # header, so recv cannot silently truncate a valid UDP packet.
        return self.socket.recv(65548)

    def __exit__(self, *_):
        self.socket.close()

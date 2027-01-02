"""Reading a device over TCP and a serial line, and the name of everything that can go wrong.

The devices are small servers of this process (fake_device.py): no board, no
port of this computer and no network is used.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.path[:0] = [path for path in (str(HERE.parents[1]), str(HERE)) if path not in sys.path]

import fake_device as fake  # noqa: E402
from tools.telemetry_codegen import answers, cli, streams  # noqa: E402

MIXED = bytes.fromhex((HERE.parent / "core/descriptor/mixed.hex").read_text())


class FrameTests(unittest.TestCase):
    def test_the_frames_of_the_sdks_own_serial_client(self):
        """tests/serial_trace/trace.golden holds what the C++ client puts on the wire."""
        trace = (HERE.parent / "serial_trace/trace.golden").read_text(encoding="utf-8")
        for packet in (struct.pack("<BQ", 1, 0), struct.pack("<BI", 2, 0), struct.pack("<BIQ", 3, 0, 0)):
            self.assertIn("healthy wire " + streams.frame(packet).hex() + "\n", trace)

    def test_every_block_length_and_a_damaged_byte(self):
        for length in (1, 253, 254, 255, 508, 2048):
            for packet in (bytes(length), b"\x01" * length, bytes(index % 256 for index in range(length))):
                data = streams.frame(packet)
                self.assertEqual((data.count(0), data[-1]), (1, 0))
                self.assertEqual(streams.unframe(data[:-1]), packet)
                damaged = bytearray(data[:-1])
                damaged[len(damaged) // 2] ^= 0x41
                self.assertIsNone(streams.unframe(bytes(damaged)))
        for data in (b"", b"\x05ab", b"\x01", b"\x00"):
            self.assertIsNone(streams.unframe(data))


class ReadingTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.output = Path(temporary.name) / "descriptor.bin"

    def fetch(self, *arguments, timeout="0.4"):
        out, err = io.StringIO(), io.StringIO()
        with patch("sys.stdout", out), patch("sys.stderr", err):
            code = cli.main(["fetch", *arguments, "--timeout", timeout, "--output", str(self.output),
                             "--identity", "--json"])
        self.assertEqual(err.getvalue(), "")
        lines = [json.loads(line) for line in out.getvalue().splitlines()]
        self.assertTrue(all("progress" in line for line in lines[:-1]))
        self.assertEqual(code, 0 if lines[-1]["state"] == "read" else 1)
        self.assertIn(lines[-1]["state"], answers.READING + answers.DESCRIPTION)
        return lines[:-1], lines[-1]

    def tcp(self, port, host="127.0.0.1", **more):
        return self.fetch("--link", "tcp", "--host", host, "--port", str(port), **more)

    def serial(self, port):
        return self.fetch("--link", "serial", "--device", fake.serial_url(port), "--baud", "115200")

    def test_a_device_over_tcp_with_pushes_in_between(self):
        files = fake.Files({"/telemetry/session.bin": b"x", fake.DESCRIPTOR: MIXED,
                            fake.IDENTITY: fake.identity()}, 100)
        with fake.server(fake.over_tcp(files, before=fake.PUSH)) as port:
            progress, answer = self.tcp(port)
        self.assertEqual((answer["state"], answer["bytes"]), ("read", len(MIXED)))
        self.assertEqual(self.output.read_bytes(), MIXED)
        self.assertEqual(self.output.with_name("identity.bin").read_bytes(), fake.identity())
        self.assertEqual(progress[0], {"progress": "connecting"})
        read = [line["read"] for line in progress[1:]]
        self.assertEqual(read, sorted(read))
        self.assertEqual((read[0], read[-1], progress[-1]["size"]), (0, len(MIXED), len(MIXED)))
        # Nothing is written to a device: LIST, STAT and READ are all it was asked.
        self.assertEqual({packet[0] for packet in files.requests}, {1, 2, 3})

    def test_a_device_on_a_serial_line_with_noise(self):
        files = fake.Files({fake.IDENTITY: fake.identity(), fake.DESCRIPTOR: MIXED})
        with fake.server(fake.over_serial(files, noise=b"\x9c\x31\x00\x05ab\x00")) as port:
            _, answer = self.serial(port)
        self.assertEqual(answer["state"], "read", answer)
        self.assertEqual(self.output.read_bytes(), MIXED)
        self.assertEqual({packet[0] for packet in files.requests}, {1, 2, 3})

    def test_a_device_without_a_name_leaves_no_old_one(self):
        self.output.with_name("identity.bin").write_bytes(fake.identity())
        with fake.server(fake.over_tcp(fake.Files({fake.DESCRIPTOR: MIXED}))) as port:
            self.assertEqual(self.tcp(port)[1]["state"], "read")
        self.assertFalse(self.output.with_name("identity.bin").exists())

    def test_every_failure_has_its_name(self):
        good = fake.Files({fake.DESCRIPTOR: MIXED}, 100)
        cases = {
            "device-busy": fake.closing,
            "no-answer": fake.silent,
            "not-telemetry": fake.web_server,
            "no-descriptor": fake.over_tcp(fake.Files({"/config.bin": b"x"})),
            "stopped": fake.over_tcp(good, replies=5),
            "descriptor-damaged": fake.over_tcp(fake.Files({fake.DESCRIPTOR: MIXED[:-1] + b"?"})),
            "descriptor-older": fake.over_tcp(fake.Files({fake.DESCRIPTOR: MIXED[:6] + b"\0" + MIXED[7:]})),
            "descriptor-newer": fake.over_tcp(fake.Files({fake.DESCRIPTOR: MIXED[:6] + b"\2" + MIXED[7:]})),
        }
        for state, serve in cases.items():
            with self.subTest(state=state), fake.server(serve) as port:
                _, answer = self.tcp(port)
                self.assertEqual(answer["state"], state, answer)
                self.assertFalse(self.output.exists())
                if state == "stopped":
                    self.assertEqual((answer["facts"]["read"], answer["facts"]["size"]), (300, len(MIXED)))
                if state == "descriptor-newer":
                    self.assertEqual(answer["facts"], {"format": "3.2", "reads": "3.1"})
                    self.assertEqual(answer["detail"], "header version/flags")
                if state == "device-busy":
                    self.assertEqual(answer["facts"], {"link": "tcp", "host": "127.0.0.1", "port": port})
        # Windows asks three times before it says that nobody listens: two seconds.
        self.assertEqual(self.tcp(fake.free_port(), timeout="5")[1]["state"], "nothing-on-port")
        self.assertEqual(self.tcp(5577, "no-such-device.invalid")[1]["state"], "unknown-name")
        self.assertEqual(self.tcp(5577, "a..b")[1]["state"], "unknown-name")
        self.assertEqual(self.tcp(70000)[1]["state"], "read-failed")

    def test_a_refusal_of_the_device_is_told_as_one(self):
        """The bytes are whole, so reading again is no advice."""
        class Refusing(fake.Files):
            def __init__(self, kind, answer):
                super().__init__({fake.DESCRIPTOR: MIXED})
                self.kind, self.answer = kind, answer

            def __call__(self, packet):
                given = super().__call__(packet)
                return self.answer if packet[0] == self.kind else given

        statuses = ("InvalidFile", "NotReadable", "NotWritable", "InvalidCursor", "CursorExpired", "BufferTooSmall",
                    "InvalidData", "InternalError", "NoRoom", "Busy", "does not know (number 11)")
        cases = [(kind, struct.pack(layout, number, *rest), name) for number, name in enumerate(statuses, 1)
                 for kind, layout, rest in ((1, "<BQBH", (0, 0, 0)), (2, "<BIB", (0, 0)), (3, "<BQBH", (0, 0, 0)))]
        cases += [(2, struct.pack("<BIB", 0, len(MIXED), 0), "not readable"),
                  (2, struct.pack("<BIB", 0, 1 << 30, 1), f"{1 << 30:,} bytes")]
        for kind, reply, words in cases:
            with self.subTest(kind=kind, words=words), \
                    fake.server(fake.over_tcp(Refusing(kind, reply))) as port:
                _, answer = self.tcp(port)
                self.assertEqual(answer["state"], "read-failed", answer)
                self.assertIn(words, answer["facts"]["reason"])
                self.assertFalse(self.output.exists())

    def test_every_failure_of_a_serial_line_has_its_name(self):
        files = fake.Files({fake.DESCRIPTOR: MIXED})
        for state, serve in {"no-answer": fake.silent, "not-telemetry": fake.babble}.items():
            with self.subTest(state=state), fake.server(serve) as port:
                self.assertEqual(self.serial(port)[1]["state"], state)
        serial = streams.pyserial()
        for text, state in (("could not open port 'COM3': PermissionError(13, 'Access is denied.', None, 5)",
                             "port-in-use"),
                            ("could not open port 'COM3': FileNotFoundError(2, 'The system cannot find the file "
                             "specified.', None, 2)", "port-missing"),
                            ("could not open port 'COM3': OSError(22, 'The parameter is incorrect.', None, 87)",
                             "read-failed")):
            with self.subTest(state=state), \
                    patch.object(serial, "serial_for_url", side_effect=serial.SerialException(text)):
                answer = self.fetch("--link", "serial", "--device", "COM3")[1]
                self.assertEqual((answer["state"], answer["facts"]["port"], answer["facts"]["baud"]),
                                 (state, "COM3", 115200))
        self.assertEqual(files.requests, [])

    def test_a_pyserial_that_is_not_the_pinned_one_is_not_loaded(self):
        other = self.output.with_name("pyserial.whl")
        other.write_bytes(b"something else")
        with patch.object(streams, "PYSERIAL", other):
            answer = self.fetch("--link", "serial", "--device", "COM3")[1]
        self.assertEqual(answer["state"], "read-failed")
        self.assertIn("not the file that belongs to this program", answer["detail"])

    def test_the_ports_are_listed_by_the_shipped_pyserial(self):
        class Port:
            def __init__(self, device, description, vid):
                self.device, self.description, self.vid = device, description, vid
        ports = [Port("COM12", "Standard Serial over Bluetooth link (COM12)", None), Port("COM3", "n/a", None),
                 Port("COM7", "USB Serial Device (COM7)", 0x0483)]
        lister = streams.pyserial("serial.tools.list_ports")
        self.assertIn(streams.PYSERIAL.name, lister.__file__)
        with patch.object(lister, "comports", return_value=ports), patch("sys.stdout", io.StringIO()) as out:
            self.assertEqual(cli.main(["ports", "--json"]), 0)
        answer = json.loads(out.getvalue())
        self.assertEqual([(port["port"], port["description"]) for port in answer["ports"]],
                         [("COM3", ""), ("COM7", "USB Serial Device"),
                          ("COM12", "Standard Serial over Bluetooth link")])
        self.assertEqual(answer["suggested"], "COM7")


if __name__ == "__main__":
    unittest.main()

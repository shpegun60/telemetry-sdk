"""Declared units, ranges, steps and defaults: the inspect table and its CSV.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import contextlib
import csv
import io
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(Path(__file__).resolve().parent)]
import limits  # noqa: E402
import names  # noqa: E402
from tools.telemetry_codegen import cli, table  # noqa: E402
from tools.telemetry_codegen.schema import load_schema  # noqa: E402
from tools.telemetry_codegen.values import F32, F64, number_text  # noqa: E402

UNITS = ("\u00b0C", "\u00b5V", "\"\\\u03a9*/")
COLUMNS = ("path", "type", "access", "unit", "range", "step", "default")


def lf(data):
    """Committed text files check out with CRLF on Windows; generated output is LF."""
    return data.replace(b"\r\n", b"\n")


def listing(schema, whole=False):
    return {(row.path, row.access): row for row in table.rows(schema, whole)}


class NumberTests(unittest.TestCase):
    def test_shortest_text(self):
        """The client's form: the shortest decimal of the value's own width."""
        f32 = lambda value: struct.unpack("<f", struct.pack("<f", value))[0]  # noqa: E731
        for value, code, expected in (
                (f32(0.1), F32, "0.1"), (0.1, F64, "0.1"), (f32(0.1), F64, "0.10000000149011612"),
                (f32(-1.5), F32, "-1.5"), (-0.0, F32, "-0"), (0.0, F64, "0"), (1.0, F32, "1"),
                (f32(1e-4), F32, "0.0001"), (f32(1e-5), F32, "1e-05"), (f32(1.5e-5), F32, "1.5e-05"),
                (100000000.0, F32, "100000000"), (1e9, F32, "1e+09"), (1e16, F64, "10000000000000000"),
                (1e17, F64, "1e+17"), (5e-324, F64, "5e-324"), (f32(3.4028234663852886e38), F32, "3.4028235e+38"),
                (f32(1e-45), F32, "1e-45"), (2476376.75, F32, "2476376.8"),
                (float("nan"), F32, "NaN"), (float("inf"), F64, "inf"), (float("-inf"), F32, "-inf"),
                (True, 1, "true"), (False, 1, "false"), ((1 << 64) - 1, 8, "18446744073709551615"),
                (-(1 << 63), 9, "-9223372036854775808")):
            self.assertEqual(number_text(value, code), expected)


class TableTests(unittest.TestCase):
    def test_a_line_for_every_value(self):
        schema = load_schema(limits.device())
        rows = listing(schema)
        self.assertEqual(rows["adc/channel1/Gain", "read/write"][1:],
                         ("f32", "read/write", "V/V", "0 to 10", "0.25", "1"))
        self.assertEqual(rows["adc/channel1/Temperature", "read"][3:], ("\u00b0C", "", "", ""))
        self.assertEqual(rows["adc/channel1/Level", "read/write"][3:], ("", "0 to 200", "", ""))
        self.assertEqual(rows["adc/channel1/Mode", "read/write"][3:], ("", "Idle (0), Run (1), Fault (2)", "", "Run (1)"))
        self.assertEqual(rows["adc/channel1/Enabled", "read/write"][3:], ("", "", "", "false"))
        self.assertEqual(rows["adc/Config", "read/write"][1:], ("adc::Config", "read/write", "", "", "", ""))
        self.assertEqual(rows["adc/Config.counter", "read/write"][3:],
                         ("", "0 to 18446744073709551615", "", "9007199254740993"))
        self.assertEqual(rows["adc/Config.gains", "read/write"][1:],
                         ("f32[3]", "read/write", "V/V", "-1.5 to 10", "0.5", "[1, 2, 3]"))
        # The member's default for the whole struct, and the struct's own for each member: both.
        self.assertEqual(rows["adc/Config.window", "read/write"].default, "{size: 256, mode: Fault (2)}")
        self.assertEqual(rows["adc/Config.window.size", "read/write"].default, "512")
        # An array is a line; what its struct declares is said once for every element.
        self.assertEqual(rows["adc/Windows", "read/write"].type, "adc::Window[2]")
        self.assertEqual(rows["adc/Windows[].size", "read/write"].range, "1 to 4096")
        # The same struct in two Fields has the same limits; two structs of one shape have their own.
        for member in ("rateHz", "gains", "window.size"):
            self.assertEqual(rows[f"adc/Config.{member}", "read/write"][3:], rows[f"adc/Backup.{member}", "read"][3:])
        self.assertEqual((rows["adc/Trim.value", "read/write"].unit, rows["dac/Trim.value", "read/write"].unit),
                         ("V", "mV"))
        self.assertEqual(rows["adc/Measure", "service"].type, "(adc::Request) -> adc::Reading")
        self.assertEqual(rows["adc/Measure.delayMs", "request"].unit, "ms")
        self.assertEqual(rows["adc/Measure.voltage", "response"].unit, "V")
        self.assertEqual(rows["adc/Start.delayMs", "request"].range, "1 to 5000")
        self.assertEqual(rows["adc/Reset", "command"][1:], ("()", "command", "", "", "", ""))
        self.assertEqual(rows["status/Uptime", "read"][3:], ("", "", "", ""))
        self.assertEqual(len(rows), len(list(table.rows(schema))), "no path is said twice for one access")

    def test_undeclared_is_empty(self):
        """The same device without its limits: the same lines, and only the enums' names in the last cells."""
        declared, plain = (list(table.rows(load_schema(limits.device(on)))) for on in (True, False))
        self.assertEqual([row[:3] for row in declared], [row[:3] for row in plain])
        for row in plain:
            self.assertEqual((row.unit, row.step, row.default), ("", "", ""))
            self.assertIn(row.range, ("", "Idle (0), Run (1), Fault (2)"))

    def test_every_width(self):
        """Aligned, no wider than asked, and nothing lost when a cell goes on in the lines below."""
        for data in (limits.device(), limits.hostile(), names.fixture("tree"), names.fixture("empty")):
            rows = list(table.rows(load_schema(data)))
            for width in (79, 80, 100, 120, 159, 160):
                lines = table.text(rows, width).split("\n")
                self.assertEqual(lines.pop(), "")
                self.assertLessEqual(max(map(table._columns, lines)), width)
                self.assertTrue(all(line == line.rstrip() for line in lines))
                self.assertEqual(tuple(lines[0].split()), COLUMNS)
                starts = [match.start() for match in re.finditer("-+", lines[1])]
                self.assertEqual(starts, [lines[0].index(name) for name in COLUMNS])
                self.assertEqual("".join("".join(lines[2:]).split()) == "", not rows)
                for name, begin, end in zip(COLUMNS, starts, [*starts[1:], None]):
                    if all(len(line) == table._columns(line) for line in lines):
                        shown = "".join("".join(line[begin:end].split()) for line in lines[2:])
                        self.assertEqual(shown, "".join("".join(table.visible(getattr(row, name)).split())
                                                        for row in rows), (name, width))

    def test_numbers_stay_whole_at_80(self):
        """A number is cut only when nothing else is left to give; an ordinary device keeps all of them."""
        rows = [row for row in table.rows(load_schema(limits.device())) if "18446744073709551615" not in row.range
                and "9223372036854775808" not in row.range]
        words = set(table.text(rows, 79).split())
        for row in rows:
            for number in re.findall(r"-?\d[\d.e+-]*", row.range + " " + row.step):
                self.assertTrue(any(number in word for word in words), number)

    def test_a_name_cannot_move_the_cursor(self):
        text = table.text(table.rows(load_schema(limits.hostile())))
        self.assertIn("\\u000a", text)
        self.assertNotRegex(text, "[\\x00-\\x09\\x0b-\\x1f\\x7f-\\x9f]")

    def test_the_documented_table(self):
        """CodeGenerator.md shows lines of this very device, as the program prints them."""
        shown = ("adc/Config", "adc/Config.rateHz", "adc/Config.mode", "adc/Config.gains", "adc/Config.window",
                 "adc/Windows[].size", "adc/channel1/Gain", "adc/Measure", "adc/Measure.delayMs", "adc/Measure.voltage")
        rows = [row for row in table.rows(load_schema(limits.device())) if row.path in shown]
        document = lf((ROOT / "doc/codegen/CodeGenerator.md").read_bytes()).decode("utf-8")
        self.assertIn("```text\n" + table.text(rows) + "```\n", document)

    def test_goldens(self):
        for path, data in limits.goldens().items():
            self.assertEqual(lf(data), lf(path.read_bytes()), f"{path.name}; refresh with names.py write-goldens")


class CsvTests(unittest.TestCase):
    def test_reads_back_whole(self):
        """RFC 4180: a CRLF after every record, quotes doubled; long arrays in full."""
        for data in (limits.device(), limits.hostile()):
            rows = list(table.rows(load_schema(data), whole=True))
            text = table.csv_text(rows)
            self.assertEqual([tuple(row) for row in csv.reader(io.StringIO(text, newline=""), strict=True)],
                             [COLUMNS, *map(tuple, rows)])
            self.assertTrue(text.startswith(",".join(COLUMNS) + "\r\n") and text.endswith("\r\n"))
        text = table.csv_text(table.rows(load_schema(limits.device()), whole=True))
        self.assertIn('dac/Bias,f32,read/write,"""\\\u03a9*/",-0.1 to 0.1,0.01,0.1\r\n', text)
        self.assertIn('"[' + ", ".join(["0.5"] * 16) + ']"', text)


class CommandLineTests(unittest.TestCase):
    """The real program with a redirected output on a code page that has no ohm sign."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.descriptor = self.folder / "device.bin"
        self.descriptor.write_bytes(limits.device())
        self.schema = load_schema(limits.device())

    def run_cli(self, *options, encoding="cp1252"):
        env = dict(os.environ, PYTHONIOENCODING=encoding, PYTHONDONTWRITEBYTECODE="1")
        result = subprocess.run([sys.executable, "-m", "tools.telemetry_codegen", "inspect", str(self.descriptor),
                                 *options], cwd=ROOT, env=env, capture_output=True, timeout=60)
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        return result.stdout

    def test_redirected_table_is_utf8_on_any_code_page(self):
        expected = table.text(table.rows(self.schema)).encode("utf-8")
        for encoding in ("cp1252", "cp866", "ascii", "utf-8"):
            self.assertEqual(self.run_cli("--table", encoding=encoding), expected, encoding)
        for unit in UNITS:
            self.assertIn(unit.encode("utf-8"), expected)

    def test_csv_and_a_file(self):
        expected = b"\xef\xbb\xbf" + table.csv_text(table.rows(self.schema, whole=True)).encode("utf-8")
        self.assertEqual(self.run_cli("--csv"), expected)
        for options, data in ((("--csv",), expected), (("--table",), self.run_cli("--table")),
                              ((), self.run_cli().replace(b"\r\n", b"\n"))):
            output = self.folder / "inspect.out"
            self.assertRegex(self.run_cli(*options, "--output", str(output)).decode(), r"^Wrote \d+ bytes\s*$")
            self.assertEqual(output.read_bytes(), data, options)

    def test_a_terminal_without_the_character_gets_the_rest(self):
        class Terminal(io.TextIOWrapper):
            def isatty(self):
                return True

        for encoding, unit in (("cp1252", "\u00b0C"), ("ascii", "?C"), ("utf-8", "\u00b0C")):
            raw = io.BytesIO()
            stream = Terminal(raw, encoding=encoding, newline="")
            with contextlib.redirect_stdout(stream), unittest.mock.patch.dict(os.environ, COLUMNS="160"):
                self.assertEqual(cli.main(["inspect", str(self.descriptor), "--table"]), 0)
            stream.flush()
            lines = raw.getvalue().decode(encoding).split("\n")
            line = next(line for line in lines if line.startswith("adc/channel1/Temp"))
            self.assertIn(f"  {unit}", line)
            self.assertLess(max(map(len, lines)), 160)

    def test_json_stays_the_default(self):
        """No option: the JSON as before, the attribute areas as raw hexadecimal and nothing decoded beside them."""
        result = json.loads(self.run_cli())
        self.assertEqual(list(result), ["attributes", "bytes", "descriptor_fingerprint", "descriptor_sha256",
                                        "descriptor_wire_version", "endpoint_count", "endpoints", "group_tree",
                                        "symbols", "type_count", "type_names"])
        self.assertEqual({tuple(sorted(item)) for item in result["attributes"]}, {("class", "record", "tag", "value")})
        self.assertIn({"class": "advisory", "record": "field 0x00010001", "tag": "0x02", "value": "03000000c2b043"},
                      result["attributes"])
        self.assertIn("adc/Measure -> Service, 0x00000000, (adc::Request) -> adc::Reading", result["endpoints"])


if __name__ == "__main__":
    unittest.main()

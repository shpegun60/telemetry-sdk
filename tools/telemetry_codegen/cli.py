"""Offline CLI with deterministic receipts and guarded output publication.

Generation finishes in memory before touching output; publication.py then puts
the files in place so that a cut or a failure leaves the old ones. With --json
the same commands answer to a program: a state by name, its facts (answers.py).
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import argparse
from dataclasses import asdict
import hashlib
import importlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

from . import __version__, publication, table
from .answers import Problem, creating_problem, description_problem, print_answer, reading_problem
from .parser import InvalidDescriptor, Limits
from .schema import load_schema


MANIFEST = publication.MANIFEST
_linked = publication.linked
FORMAT = "telemetry-codegen-owned-output-v1"
TARGETS = ("cpp", "js", "ts")


def _json(value):
    return json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True, allow_nan=False) + "\n"


def _path(name):
    name = publication.portable(name)
    if name.casefold() == MANIFEST.casefold():
        raise ValueError("invalid generated output path: " + name)
    return name


def _targets(value):
    names = value.split(",") if isinstance(value, str) else list(value)
    if not names or any(name not in TARGETS for name in names):
        raise ValueError("targets must be a comma-separated selection of cpp,ts,js")
    return tuple(sorted(set(names)))


def symbol_mapping(schema):
    """Include identities for nested members and duplicate enum labels as well."""
    types = []
    for item in schema.types:
        record = {"type_id": item["id"], "canonical_name": f"Type_{item['id']}"}
        if item["kind"] == 3:
            record["members"] = [
                {"index": index, "type_id": child, "original_name": name,
                 "cpp_name": schema.member_names[item["id"]][index], "js_name": name}
                for index, (child, name) in enumerate(item["members"])]
        if item["kind"] == 2:
            record["enum_entries"] = [
                {"index": index, "code": str(code), "original_name": name,
                 "generated_name": schema.enum_names[item["id"]][index]}
                for index, (code, name) in enumerate(item["entries"])]
        symbol = schema.type_symbol(item["id"])
        if symbol:
            # The wire name and its public symbols; Type_N stays the canonical name.
            record.update(name=symbol.name, cpp_symbol=symbol.cpp, js_symbol=symbol.js)
        types.append(record)
    endpoints = [asdict(endpoint) for endpoint in schema.endpoints]
    # Every endpoint's path and its symbol in its group (the group form).
    for index, (record, endpoint) in enumerate(zip(endpoints, schema.endpoints)):
        record["path"] = schema.endpoint_path(endpoint)
        record["tree_symbol"] = schema.api_symbols[index]
    result = {"endpoints": endpoints, "types": types}
    if schema.groups is not None:
        result["groups"] = [{"index": group.index, "name": group.name, "path": group.path,
                             "depth": group.depth, "parent": group.parent, "symbol": group.symbol,
                             "cpp_symbol": group.qualified, "js_symbol": group.js}
                            for group in schema.groups]
    return result


def endpoint_listing(schema):
    """Every endpoint as `path -> kind, PackedId, type` in the section-15 path grammar."""
    rows = []
    for endpoint in schema.endpoints:
        of = (table.type_text(schema, endpoint.value_type) if endpoint.category == 1
              else table.signature(schema, endpoint))
        kind = ("", "Field", "Command", "Service")[endpoint.category]
        rows.append(f"{schema.endpoint_path(endpoint)} -> {kind}, 0x{endpoint.id:08x}, {of}")
    return rows


def attribute_listing(schema):
    """The raw attribute areas: record, tag and its class, value bytes in hex."""
    from .parser import attribute_tag_class
    rows = []
    for item in schema.attributes:
        record = item["record"]
        if record in ("field", "command", "service"):
            where = f"{record} 0x{item['id']:08x}"
        elif record == "catalog":
            where = f"catalog {item['category']} {item['id']}"
        else:
            where = f"{record} {item['id']}"
        rows.append({"record": where, "tag": f"0x{item['tag']:02x}",
                     "class": attribute_tag_class(item["tag"]), "value": item["value"].hex()})
    return rows


def render(schema, targets, client_runtime=False, structural_metadata=False, wire_editing=False, qt_session=False):
    """Import selected emitters lazily; no transport or compiler is required."""
    targets = _targets(targets)
    if client_runtime and not set(targets) & {"js", "ts"}:
        raise ValueError("--client-runtime requires a js or ts target")
    if qt_session and "cpp" not in targets:
        raise ValueError("--qt-session requires the cpp target")
    files, seen = {}, set()

    def append(result):
        if not isinstance(result, dict):
            raise ValueError("generator must return a relative-path/text dictionary")
        for name, content in result.items():
            name = _path(name)
            if name.casefold() in seen:
                raise ValueError("colliding generated output paths: " + name)
            if not isinstance(content, str):
                raise ValueError("generator output must be text")
            seen.add(name.casefold())
            files[name] = content.encode("utf-8")

    for target in targets:
        module = importlib.import_module(".generators." + ("cpp" if target == "cpp" else "web"), __package__)
        generate = getattr(module, "generate" if target == "cpp" else "generate_" + target)
        options = {}
        if target in ('js', 'ts') and client_runtime:
            options['client_runtime'] = True
        if wire_editing:
            options['wire_editing'] = True
        result = generate(schema, **options)
        append(result)
    if qt_session:
        from .generators.session import generate as typed_device
        append(typed_device(schema))
    if structural_metadata:
        from .generators.metadata import generate
        append(generate(schema, targets))
    hashes = {name: hashlib.sha256(data).hexdigest() for name, data in sorted(files.items())}
    manifest = dict(format=FORMAT, descriptor_sha256=schema.descriptor_sha256,
                    descriptor_fingerprint=f"0x{schema.fingerprint:016x}",
                    descriptor_wire_version=[3, schema.minor], generator_version=__version__,
                    options={"namespace": schema.namespace, "targets": list(targets)},
                    generated_files=hashes, generated_symbol_mapping=symbol_mapping(schema))
    if client_runtime:
        manifest["options"]["client_runtime"] = True
    if structural_metadata:
        manifest["options"]["structural_metadata"] = True
    if wire_editing:
        manifest['options']['wire_editing'] = True
    if qt_session:
        manifest["options"]["qt_session"] = True
    files[MANIFEST] = _json(manifest).encode("utf-8")
    return files


def safe_output(output):
    output = Path(output).absolute()
    if output == output.parent:
        raise ValueError("output cannot be a filesystem root")
    for path in (output, *output.parents):
        if _linked(path):
            raise ValueError("output paths cannot contain symlinks or junctions")
    if output.exists() and not output.is_dir():
        raise ValueError("output must be a directory")
    return output


def _inventory(output):
    files, folded = {}, set()
    if not output.exists():
        return files
    def unreadable(error):
        raise error
    for root, directories, names in os.walk(output, followlinks=False, onerror=unreadable):
        for name in directories + names:
            path = Path(root) / name
            if _linked(path):
                raise ValueError(publication.LINKED)
        for name in names:
            path = Path(root) / name
            if not path.is_file():
                raise ValueError("output tree must contain regular files")
            relative = path.relative_to(output).as_posix()
            if relative.casefold() in folded:
                raise ValueError("output contains case-colliding file paths")
            folded.add(relative.casefold())
            files[relative] = path
    return files


def _foreign_manifest(text):
    return Problem("file-in-the-way", text, path=MANIFEST, count=1)


def receipt(path):
    """The manifest an earlier run wrote, checked; a manifest.json of another program is refused."""
    if path.stat().st_size > 64 * 1024 * 1024:
        raise _foreign_manifest("existing generation manifest is too large")
    try:
        manifest = json.loads(path.read_text(encoding="utf-8"))
    except (ValueError, UnicodeError) as error:
        raise _foreign_manifest("existing manifest is not a generation ownership receipt") from error
    if not isinstance(manifest, dict) or manifest.get("format") != FORMAT:
        raise _foreign_manifest("existing manifest is not a generation ownership receipt")
    owned = manifest.get("generated_files")
    if not isinstance(owned, dict):
        raise _foreign_manifest("existing manifest has invalid generated_files")
    folded = set()
    for name, digest in owned.items():
        _path(name)
        if name.casefold() in folded or not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise _foreign_manifest("existing manifest has invalid output ownership")
        folded.add(name.casefold())
    return manifest


def _output_layout(names):
    """Require one portable spelling and kind for every output component."""
    components = {}
    for name in names:
        parts = name.split("/")
        for index in range(len(parts)):
            prefix = "/".join(parts[:index + 1])
            directory = index + 1 < len(parts)
            previous = components.setdefault(prefix.casefold(), (prefix, directory))
            if previous[0] != prefix:
                raise Problem("file-in-the-way", "case-colliding output path components: " + prefix,
                              path=previous[0], count=1)
            if previous[1] != directory:
                raise Problem("file-in-the-way", "file/directory output path conflict: " + prefix,
                              path=prefix, count=1)


class Folder:
    """The output folder against a set of files: what is there, whose it is, what would change."""

    def __init__(self, files, output):
        if MANIFEST not in files:
            raise ValueError("generation manifest is required")
        seen = set()
        for name, data in files.items():
            if name != MANIFEST:
                _path(name)
            if name.casefold() in seen or not isinstance(data, bytes):
                raise ValueError("invalid output publication plan")
            seen.add(name.casefold())
        self.files, self.output = files, safe_output(output)
        self.existing = _inventory(self.output)
        self.owned = (receipt(self.existing[MANIFEST])["generated_files"] if MANIFEST in self.existing else {})
        self.changed = [name for name, digest in self.owned.items()
                        if name in self.existing and publication.digest_file(self.existing[name]) != digest]
        folded = {name.casefold(): name for name in self.existing}
        there = ((name, folded.get(name.casefold())) for name in files)
        self.in_the_way = [other for name, other in there if other is not None
                           and (other != name or (name not in self.owned and name != MANIFEST))]
        self.stale = set(self.owned) - set(files)

    def refuse(self, keep_changed=False):
        """Keep modified/unowned application files intact, including stale outputs."""
        if self.changed and not keep_changed:
            raise Problem("changed-by-hand", "refusing to overwrite modified generated file: " + self.changed[0],
                          path=self.changed[0], count=len(self.changed))
        if self.in_the_way:
            raise Problem("file-in-the-way", "refusing to overwrite unowned output file: " + self.in_the_way[0],
                          path=self.in_the_way[0], count=len(self.in_the_way))
        # Stale owned files are removed, while unrelated application paths retain
        # their spelling. Check the resulting tree before creating a staging tree.
        kept = (name for name in self.existing if name not in self.stale and name not in self.files)
        _output_layout((*kept, *self.files))

    def same(self, name):
        return name in self.existing and self.existing[name].read_bytes() == self.files[name]

    def kept_names(self):
        """Where the user's version of each file changed by hand goes: Types.hpp.mine beside the new one."""
        if not self.changed:
            return {}
        # Folders too, empty ones as well: a name of theirs is no place for a file.
        there = (path.relative_to(self.output).as_posix() for path in self.output.rglob("*"))
        taken = {name.casefold() for name in (*there, *self.files)}
        result = {}
        for name in self.changed:
            result[name] = publication.kept_name(name, taken)
            taken.add(result[name].casefold())
        return result


def publish(files, output, check=False, keep_changed=False):
    """Replace the generated files of the output folder, or only compare them."""
    if not check:
        publication.recover(safe_output(output))
    try:
        folder = Folder(files, output)
    except OSError as error:
        error.unchanged = True  # It was only looked at.
        raise
    folder.refuse(keep_changed)
    if check:
        different = {name for name in files if not folder.same(name)}
        if folder.stale or different:
            raise ValueError("generated output is out of date: " + ", ".join(sorted(folder.stale | different)))
        return
    publication.replace(folder.output, files, folder.existing, folder.stale, folder.kept_names())


def _read_descriptor(path):
    with Path(path).open("rb") as stream:
        data = stream.read(Limits().descriptor_bytes + 1)
    if len(data) > Limits().descriptor_bytes:
        raise InvalidDescriptor("descriptor budget")
    return data


def _write_descriptor(data, output):
    """Replace an explicitly requested binary file only after full validation."""
    output = Path(output).absolute()
    for path in (output, *output.parents):
        if _linked(path):
            raise ValueError("descriptor output paths cannot contain symlinks or junctions")
    if output.exists() and not output.is_file():
        raise ValueError("descriptor output must be a regular file")
    output.parent.mkdir(parents=True, exist_ok=True)
    descriptor, staging = tempfile.mkstemp(prefix=".telemetry-descriptor-", dir=output.parent)
    staging = Path(staging)
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(data)
        os.replace(staging, output)
    finally:
        if staging.exists():
            staging.unlink()


def _inspect(schema, args):
    """The inspect result as text: the JSON, the table a person reads, or the same table as CSV."""
    if args.csv:
        return table.csv_text(table.rows(schema, whole=True))
    if args.table:
        # One column less than the console has: a line that fills it would leave an empty one below.
        console = sys.stdout.isatty() and not args.output
        width = max(80, min(160, shutil.get_terminal_size().columns)) - 1 if console else 160
        return table.text(table.rows(schema), width)
    return _json(dict(descriptor_sha256=schema.descriptor_sha256,
                      descriptor_fingerprint=f"0x{schema.fingerprint:016x}",
                      descriptor_wire_version=[3, schema.minor], bytes=schema.raw["total"],
                      type_count=len(schema.types), endpoint_count=len(schema.endpoints),
                      group_tree=schema.groups is not None,
                      endpoints=endpoint_listing(schema),
                      type_names={str(item["id"]): item["name"] for item in schema.types
                                  if item.get("name")},
                      attributes=attribute_listing(schema),
                      symbols=symbol_mapping(schema)))


def _print_text(text):
    """Names and units hold any character: what is redirected is UTF-8 on every code page.

    Windows gives a redirected stream the code page's encoding, which has no
    ohm sign, for one. A Windows console takes the text itself on any code
    page; a terminal that has no such character gets "?" and the rest.
    """
    stream = sys.stdout
    if stream.isatty() or not hasattr(stream, "buffer"):
        encoding = stream.encoding or "utf-8"
        stream.write(text.encode(encoding, "replace").decode(encoding))
        return
    stream.flush()
    stream.buffer.write(text.encode("utf-8"))
    stream.buffer.flush()


def _arguments(argv):
    parser = argparse.ArgumentParser(description="Offline Telemetry Descriptor v3 SDK generator")
    subcommands = parser.add_subparsers(dest="command", required=True)
    inspect = subcommands.add_parser("inspect", help="validate and describe a local binary descriptor")
    inspect.add_argument("descriptor")
    inspect.add_argument("--namespace", default="device_api")
    inspect.add_argument("--table", action="store_true",
                         help="a line for each value - type, access, unit, range, step, default, and where the device "
                              "says them its decimals and what is asked before a Command - instead of the JSON")
    inspect.add_argument("--csv", action="store_true", help="the same table for a spreadsheet, long arrays in full")
    inspect.add_argument("--output", help="write to this file, in UTF-8, instead of the console")
    generate = subcommands.add_parser("generate", help="generate owned SDK output without a device")
    generate.add_argument("descriptor")
    generate.add_argument("--targets", help="cpp, ts and js, separated by commas; all three by default, "
                                            "with --plan those of the folder")
    generate.add_argument("--client-runtime", action="store_true",
                          help="include optional JS/TS asynchronous FIFO client")
    generate.add_argument("--structural-metadata", action="store_true",
                          help="include optional wire type/catalog/endpoint metadata; declared units and "
                               "ranges are constants of the SDK without it")
    generate.add_argument('--wire-editing', action='store_true',
                          help='include optional C++/JS/TS codecs preserving original NaN wire bits')
    generate.add_argument("--qt-session", action="store_true",
                          help="C++ for a Qt program: <namespace>::Device, the device with its types over a "
                               "qt::ConnectionSession, and the description every connection is compared with")
    generate.add_argument("--namespace", help="device_api by default, with --plan the folder's or the device's name")
    generate.add_argument("--output", required=True)
    generate.add_argument("--check", action="store_true", help="compare without modifying any files")
    generate.add_argument("--keep-changed", action="store_true",
                          help="update files that were changed by hand too, and keep those versions beside the new "
                               "ones with .mine added to the name")
    generate.add_argument("--plan", action="store_true", help="say what would happen to every file, and do nothing")
    generate.add_argument("--inside", action="store_true",
                          help="with --plan: --output is the folder that gets the device's own folder")
    generate.add_argument("--device-name", help="with --plan: the name for that folder and the namespace; else "
                                                "identity.bin beside the descriptor gives it")
    generate.add_argument("--json", action="store_true", help="answer to a program: a state by name and its facts")
    # A serial port has no address; every other link needs one.
    over_serial = "serial" in argv or "--link=serial" in argv
    fetch = subcommands.add_parser("fetch", help="download using direct Resource UDP datagrams, TCP or a serial port")
    fetch.add_argument("--host", required=not over_serial)
    fetch.add_argument("--port", required=not over_serial, type=int)
    fetch.add_argument("--timeout", type=float, default=2.0)
    fetch.add_argument("--path", default="/telemetry/descriptor.bin")
    fetch.add_argument("--output", required=True, help="binary descriptor destination")
    fetch.add_argument("--link", choices=("udp", "tcp", "serial"), default="udp")
    fetch.add_argument("--device", help="the serial port, for example COM3")
    fetch.add_argument("--baud", type=int, default=115200)
    fetch.add_argument("--identity", action="store_true",
                       help="keep identity.bin beside the descriptor, so that the code is named after the device")
    fetch.add_argument("--json", action="store_true",
                       help="answer to a program, a line for each step and one for the end")
    names = subcommands.add_parser("names", help="for telemetry_device_types() in CMake: a program's files held "
                                                 "against the description of its device")
    names.add_argument("list", help="what the build wrote for this")
    ports = subcommands.add_parser("ports", help="list this computer's serial ports without opening one")
    ports.add_argument("--json", action="store_true", help="answer to a program")
    args = parser.parse_args(argv)
    if args.command == "generate":
        if args.plan and args.check:
            generate.error("--plan and --check are two different questions")
        if not args.plan and (args.inside or args.device_name is not None):
            generate.error("--inside and --device-name belong to --plan")
        if not args.plan:
            args.targets = "cpp,ts,js" if args.targets is None else args.targets
            args.namespace = "device_api" if args.namespace is None else args.namespace
    if args.command == "fetch" and args.link == "serial" and not args.device:
        fetch.error("--link serial needs --device")
    return args


def _exchange(args):
    """The connection of fetch."""
    if args.link == "serial":
        from .streams import SerialExchange
        return SerialExchange(args.device, args.baud, args.timeout)
    if args.link == "tcp":
        from .streams import TcpExchange
        return TcpExchange(args.host, args.port, args.timeout)
    from .resource import UdpExchange
    return UdpExchange(args.host, args.port, args.timeout)


def _read_device(args):
    """fetch with the device's identity, and every failure by its name."""
    from .plan import IDENTITY_FILE
    from .resource import fetch_device
    exchange, so_far = None, []
    source = ({"port": args.device, "baud": args.baud} if args.link == "serial"
              else {"host": args.host, "port": args.port})

    def progress(read, size):
        so_far[:] = [read, size]
        if args.json:
            print_answer({"progress": "reading", "read": read, "size": size}, line=True)

    try:
        if args.json:
            print_answer({"progress": "connecting"}, line=True)
        exchange = _exchange(args)
        with exchange as connected:
            data, identity = fetch_device(connected, args.path, progress)
    except (ValueError, OSError) as error:
        raise reading_problem(error, {"link": args.link, **source}, getattr(exchange, "answered", False),
                              tuple(so_far)) from error
    try:
        load_schema(data)
    except InvalidDescriptor as error:
        raise description_problem(data, error, False) from error
    _write_descriptor(data, args.output)
    beside = Path(args.output).with_name(IDENTITY_FILE)
    if identity is not None and args.identity:
        _write_descriptor(identity, beside)
    elif args.identity and beside.is_file():
        beside.unlink()  # Another device's name.
    return {"state": "read", "facts": source, "bytes": len(data), "output": str(Path(args.output).absolute())}


def _fetch(args):
    if args.json or args.identity or args.link != "udp":
        answer = _read_device(args)
        if args.json:
            print_answer(answer, line=True)
            return
        size = answer["bytes"]
    else:
        from .resource import UdpExchange, fetch as download
        with UdpExchange(args.host, args.port, args.timeout) as exchange:
            data = download(exchange, args.path)
        _write_descriptor(data, args.output)
        size = len(data)
    print("Fetched " + str(size) + " descriptor bytes")


def _ports(args):
    from .streams import SerialUnavailable, serial_ports
    try:
        found = serial_ports()
    except SerialUnavailable as error:
        raise reading_problem(error, {"link": "serial"}) from error
    if args.json:
        # The only USB port is most likely the device's.
        usb = [port["port"] for port in found if port["usb"]]
        print_answer({"state": "ports", "facts": {}, "ports": found, "suggested": usb[0] if len(usb) == 1 else None})
        return
    _print_text("".join("  ".join(filter(None, (port["port"], port["description"]))) + "\n" for port in found))


def _plan(args):
    from .plan import make_plan, plan_text
    targets = args.targets if args.targets is None else _targets(args.targets) if args.targets else ()
    answer = make_plan(args.descriptor, args.output, inside=args.inside, targets=targets, namespace=args.namespace,
                       device_name=args.device_name, client_runtime=args.client_runtime,
                       structural_metadata=args.structural_metadata, wire_editing=args.wire_editing,
                       qt_session=args.qt_session)
    if args.json:
        print_answer(answer)
    else:
        _print_text(plan_text(answer) + "\n")


def _generate(args):
    data = _read_descriptor(args.descriptor)
    try:
        schema = load_schema(data, args.namespace)
    except InvalidDescriptor as error:
        if not args.qt_session or args.json:
            raise
        # Read in the output of a build, by somebody who put the file there.
        raise ValueError(f"{args.descriptor}: {description_problem(data, error, True).words()}") from error
    files = render(schema, _targets(args.targets), client_runtime=args.client_runtime,
                   structural_metadata=args.structural_metadata, wire_editing=args.wire_editing,
                   qt_session=args.qt_session)
    updated = (Path(args.output) / MANIFEST).exists()
    try:
        publish(files, args.output, args.check, **({"keep_changed": True} if args.keep_changed else {}))
    except OSError as error:
        if args.json:
            raise creating_problem(error, args.output, files) from error
        raise
    if args.json:
        print_answer({"state": "created", "facts": {"count": len(files), "updated": updated},
                      "output": str(Path(args.output).absolute())})
    else:
        print(("Verified " if args.check else "Generated ") + str(len(files) - 1) + " files")


def _inspect_file(args):
    text = _inspect(load_schema(_read_descriptor(args.descriptor), args.namespace), args)
    # Excel takes a CSV without a byte order mark for the code page's text.
    mark = "\ufeff" if args.csv and (args.output or not sys.stdout.isatty()) else ""
    if args.output:
        _write_descriptor((mark + text).encode("utf-8"), args.output)
        print("Wrote " + str(len((mark + text).encode("utf-8"))) + " bytes")
    else:
        _print_text(mark + text)


def _names(args):
    from .names_in_code import main as told
    told(args.list)


def main(argv=None):
    args = _arguments(sys.argv[1:] if argv is None else argv)
    work = {"inspect": _inspect_file, "fetch": _fetch, "ports": _ports, "names": _names,
            "generate": _plan if getattr(args, "plan", False) else _generate}[args.command]
    as_answer = getattr(args, "json", False)
    try:
        work(args)
        return 0
    except (ValueError, TypeError, OSError, ImportError) as error:
        if as_answer:
            problem = error if isinstance(error, Problem) else Problem(
                "read-failed" if args.command in ("fetch", "ports") else "failed", str(error), reason=str(error))
            print_answer(problem.answer(), line=args.command == "fetch")
            return 1
        words = error.words() if isinstance(error, Problem) and work is not _generate else str(error)
        print("telemetry_codegen: " + words, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

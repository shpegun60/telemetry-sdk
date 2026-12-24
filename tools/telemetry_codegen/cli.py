"""Offline CLI with deterministic receipts and guarded output publication.

Generation finishes in memory before touching output. A sibling staging tree
preserves unowned files; directory publication rolls back on replacement failure.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import argparse
from dataclasses import asdict
import hashlib
import importlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import sys
import tempfile

from . import __version__, table
from .parser import InvalidDescriptor, Limits
from .schema import load_schema


MANIFEST = "manifest.json"
FORMAT = "telemetry-codegen-owned-output-v1"
TARGETS = ("cpp", "js", "ts")


def _json(value):
    return json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True, allow_nan=False) + "\n"


def _path(name):
    if not isinstance(name, str) or not name or "\\" in name or ":" in name:
        raise ValueError("generated paths must be portable relative paths")
    path = PurePosixPath(name)
    if (path.is_absolute() or any(part in ("", ".", "..") for part in name.split("/"))
            or path.as_posix() != name or name.casefold() == MANIFEST.casefold()):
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


def render(schema, targets, client_runtime=False, structural_metadata=False, wire_editing=False):
    """Import selected emitters lazily; no transport or compiler is required."""
    targets = _targets(targets)
    if client_runtime and not set(targets) & {"js", "ts"}:
        raise ValueError("--client-runtime requires a js or ts target")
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
    files[MANIFEST] = _json(manifest).encode("utf-8")
    return files


def _linked(path):
    if path.is_symlink():
        return True
    if hasattr(path, "is_junction"):
        return path.is_junction()
    # Path.is_junction() arrived in Python 3.12; Windows lstat has exposed
    # directory mount-point reparse tags since Python 3.8.
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    return getattr(info, "st_reparse_tag", 0) == getattr(stat, "IO_REPARSE_TAG_MOUNT_POINT", 0xa0000003)


def _safe_output(output):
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
                raise ValueError("output tree cannot contain symlinks or junctions")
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


def _digest_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def _ownership(existing):
    if MANIFEST not in existing:
        return {}
    path = existing[MANIFEST]
    if path.stat().st_size > 64 * 1024 * 1024:
        raise ValueError("existing generation manifest is too large")
    try:
        manifest = json.loads(path.read_text(encoding="utf-8"))
    except (ValueError, UnicodeError) as error:
        raise ValueError("existing manifest is not a generation ownership receipt") from error
    if not isinstance(manifest, dict) or manifest.get("format") != FORMAT:
        raise ValueError("existing manifest is not a generation ownership receipt")
    owned = manifest.get("generated_files")
    if not isinstance(owned, dict):
        raise ValueError("existing manifest has invalid generated_files")
    folded = set()
    for name, digest in owned.items():
        _path(name)
        if name.casefold() in folded or not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ValueError("existing manifest has invalid output ownership")
        folded.add(name.casefold())
    return owned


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
                raise ValueError("case-colliding output path components: " + prefix)
            if previous[1] != directory:
                raise ValueError("file/directory output path conflict: " + prefix)


def publish(files, output, check=False):
    """Keep modified/unowned application files intact, including stale outputs."""
    if MANIFEST not in files:
        raise ValueError("generation manifest is required")
    seen = set()
    for name, data in files.items():
        if name != MANIFEST:
            _path(name)
        if name.casefold() in seen or not isinstance(data, bytes):
            raise ValueError("invalid output publication plan")
        seen.add(name.casefold())
    output = _safe_output(output)
    existing = _inventory(output)
    owned = _ownership(existing)
    for name, digest in owned.items():
        if name in existing and _digest_file(existing[name]) != digest:
            raise ValueError("refusing to overwrite modified generated file: " + name)
    folded = {name.casefold(): name for name in existing}
    for name in files:
        other = folded.get(name.casefold())
        if other is not None and (other != name or (name not in owned and name != MANIFEST)):
            raise ValueError("refusing to overwrite unowned output file: " + other)
    stale = set(owned) - set(files)
    # Stale owned files are removed, while unrelated application paths retain
    # their spelling. Check the resulting tree before creating a staging tree.
    kept = (name for name in existing if name not in stale and name not in files)
    _output_layout((*kept, *files))
    if check:
        different = [name for name, data in files.items()
                     if name not in existing or existing[name].read_bytes() != data]
        if stale or different:
            raise ValueError("generated output is out of date: " + ", ".join(sorted(stale | set(different))))
        return
    output.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=".telemetry-codegen-stage-", dir=output.parent))
    backup = None
    try:
        # Copy unrelated regular files without making them owned by the generator.
        for name, path in existing.items():
            if name in stale or name in files:
                continue
            destination = staging / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(path, destination)
        for name, data in files.items():
            destination = staging / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes(data)
        if output.exists():
            backup = Path(tempfile.mkdtemp(prefix=".telemetry-codegen-backup-", dir=output.parent))
            backup.rmdir()
            os.replace(output, backup)
        try:
            os.replace(staging, output)
        except BaseException:
            if backup is not None:
                os.replace(backup, output)
                backup = None
            raise
        if backup is not None:
            shutil.rmtree(backup)
            backup = None
    finally:
        if staging.exists():
            shutil.rmtree(staging)
        # Retain an unexpected backup rather than deleting the only old output.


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


def _print_table(text):
    """Units hold characters such as a degree sign: a redirected table is UTF-8 on every code page.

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


def main(argv=None):
    parser = argparse.ArgumentParser(description="Offline Telemetry Descriptor v3 SDK generator")
    subcommands = parser.add_subparsers(dest="command", required=True)
    inspect = subcommands.add_parser("inspect", help="validate and describe a local binary descriptor")
    inspect.add_argument("descriptor")
    inspect.add_argument("--namespace", default="device_api")
    inspect.add_argument("--table", action="store_true",
                         help="a line for each value - type, access, unit, range, step, default - instead of the JSON")
    inspect.add_argument("--csv", action="store_true", help="the same table for a spreadsheet, long arrays in full")
    inspect.add_argument("--output", help="write to this file, in UTF-8, instead of the console")
    generate = subcommands.add_parser("generate", help="generate owned SDK output without a device")
    generate.add_argument("descriptor")
    generate.add_argument("--targets", default="cpp,ts,js")
    generate.add_argument("--client-runtime", action="store_true", help="include optional JS/TS asynchronous FIFO client")
    generate.add_argument("--structural-metadata", action="store_true",
                          help="include optional wire type/catalog/endpoint metadata; declared units and "
                               "ranges are constants of the SDK without it")
    generate.add_argument('--wire-editing', action='store_true',
                          help='include optional C++/JS/TS codecs preserving original NaN wire bits')
    generate.add_argument("--namespace", default="device_api")
    generate.add_argument("--output", required=True)
    generate.add_argument("--check", action="store_true", help="compare without modifying any files")
    fetch = subcommands.add_parser("fetch", help="download using direct Resource UDP datagrams")
    fetch.add_argument("--host", required=True)
    fetch.add_argument("--port", required=True, type=int)
    fetch.add_argument("--timeout", type=float, default=2.0)
    fetch.add_argument("--path", default="/telemetry/descriptor.bin")
    fetch.add_argument("--output", required=True, help="binary descriptor destination")
    args = parser.parse_args(argv)
    try:
        if args.command == "fetch":
            from .resource import UdpExchange, fetch as download
            with UdpExchange(args.host, args.port, args.timeout) as exchange:
                data = download(exchange, args.path)
            _write_descriptor(data, args.output)
            print("Fetched " + str(len(data)) + " descriptor bytes")
            return 0
        schema = load_schema(_read_descriptor(args.descriptor), args.namespace)
        if args.command == "inspect":
            text = _inspect(schema, args)
            # Excel takes a CSV without a byte order mark for the code page's text.
            mark = "\ufeff" if args.csv and (args.output or not sys.stdout.isatty()) else ""
            if args.output:
                _write_descriptor((mark + text).encode("utf-8"), args.output)
                print("Wrote " + str(len((mark + text).encode("utf-8"))) + " bytes")
            elif args.csv or args.table:
                _print_table(mark + text)
            else:
                print(text, end="")
        else:
            files = render(schema, _targets(args.targets), client_runtime=args.client_runtime,
                           structural_metadata=args.structural_metadata, wire_editing=args.wire_editing)
            publish(files, args.output, args.check)
            print(("Verified " if args.check else "Generated ") + str(len(files) - 1) + " files")
        return 0
    except (ValueError, TypeError, OSError, ImportError) as error:
        print("telemetry_codegen: " + str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

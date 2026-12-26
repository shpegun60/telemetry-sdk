"""What `generate` would do, told before it is done: `generate ... --plan`.

A window shows the answer and, when the user agrees, runs the command that the
answer holds. So whatever is decided - the folder, the namespace, what happens
to a file, whether a folder belongs to this device - is decided here only. A
plan changes nothing in the folder, except that it first finishes or undoes an
update an earlier run was stopped in (publication.py).
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from pathlib import Path
import re

from . import cli, publication
from .answers import Problem, creating_problem, description_problem, read_descriptor_file
from .device_names import namespace_problem, safe_name
from .example import example
from .identity import parse_identity
from .parser import InvalidDescriptor
from .schema import load_schema

IDENTITY_FILE = "identity.bin"
# A browser or a person adds a number to a second copy of descriptor.bin.
PLAIN_FILE = r"descriptor[ _-]*\(?\d*\)?"
# What happens to a file of the folder.
ROW_STATES = ("new", "updated", "same", "removed", "changed by hand", "in the way")


def device_of(path, name=None):
    """Who the description is of: the caller's word, the identity beside the file, or the file's name."""
    identity = None
    try:
        with open(Path(path).with_name(IDENTITY_FILE), "rb") as stream:
            identity = parse_identity(stream.read(513))
    except OSError:
        pass
    device = dict(identity._asdict()) if identity else {"id": "", "name": "", "model": "", "firmware": ""}
    if name is not None:
        device["name"] = name
    elif not device["name"] and identity is None and not re.fullmatch(PLAIN_FILE, Path(path).stem, re.IGNORECASE):
        device["name"] = Path(path).stem
    return device


def summary(schema):
    counts = [sum(endpoint.category == kind for endpoint in schema.endpoints) for kind in (1, 2, 3)]
    return {"fields": counts[0], "commands": counts[1], "services": counts[2],
            "groups": [group.name for group in schema.api_groups if group.parent is None],
            "fingerprint": f"0x{schema.fingerprint:016x}"}


class Receipt:
    """The manifest an earlier run left in a folder: the choices made then, and the device's names."""

    def __init__(self, manifest):
        options = manifest.get("options")
        self.options = options if isinstance(options, dict) else {}
        targets = self.options.get("targets")
        self.targets = tuple(name for name in targets if name in cli.TARGETS) if isinstance(targets, list) else ()
        namespace = self.options.get("namespace")
        self.namespace = namespace if isinstance(namespace, str) else None
        self.descriptor = manifest.get("descriptor_sha256")
        mapping = manifest.get("generated_symbol_mapping")
        endpoints = mapping.get("endpoints") if isinstance(mapping, dict) else None
        self.names = {item["path"] for item in endpoints if isinstance(item, dict) and isinstance(item.get("path"), str)
                      } if isinstance(endpoints, list) else set()

    @classmethod
    def of(cls, folder):
        """None when the folder holds no code of this program. A run that was stopped is settled first."""
        publication.recover(cli.safe_output(folder))
        path = Path(folder) / cli.MANIFEST
        try:
            return cls(cli.receipt(path)) if path.is_file() else None
        except ValueError:
            return None  # Another program's manifest.json; Folder says so where it is in the way.

    def same_device(self, names):
        """Half of the old names or more are still there: the same device, with newer firmware."""
        return not self.names or 2 * len(self.names & names) >= len(self.names)


def choose_folder(inside, base, names):
    """The folder of this device's code within the one the user chose, its receipt, and a free one if it is taken."""
    # The root of a drive is never the code's own folder; a folder in it may be.
    receipt = Receipt.of(inside) if inside != inside.parent else None
    # The chosen folder is the code's own folder: no motor_drive in motor_drive.
    first, parent = (inside, inside.parent) if receipt else (inside / base, inside)
    if receipt is None:
        receipt = Receipt.of(first)
    if receipt is None or receipt.same_device(names):
        return first, receipt, None
    number = 1
    while True:
        candidate = parent / (base + (f"_{number}" if number > 1 else ""))
        number += 1
        if candidate == first or publication.linked(candidate) or candidate.exists() and not candidate.is_dir():
            continue
        other = Receipt.of(candidate)
        if other is not None and other.same_device(names):
            return candidate, other, None
        if not candidate.exists():
            return first, receipt, candidate


def file_rows(folder):
    """Every file with what happens to it; the user's own changes first, the manifest last."""
    kept = folder.kept_names()
    rows = []
    for name in {*folder.files, *folder.stale, *folder.in_the_way}:
        there = name in folder.existing
        if name in folder.in_the_way:
            rows.append({"path": name, "state": "in the way"})
            continue
        becomes = ("removed" if name not in folder.files else "new" if not there else
                   "same" if folder.same(name) else "updated")
        if name in kept:
            rows.append({"path": name, "state": "changed by hand", "becomes": becomes, "kept_as": kept[name]})
        elif there or becomes == "new":
            rows.append({"path": name, "state": becomes})
    order = {"in the way": 0, "changed by hand": 1}
    return sorted(rows, key=lambda row: (row["path"] == cli.MANIFEST, order.get(row["state"], 2), row["path"]))


def _state(folder, receipt, schema, names, rows):
    if receipt is not None and not receipt.same_device(names):
        return "another-device", {"known": len(receipt.names & names), "names": len(receipt.names)}
    if folder.changed:
        return "changed-by-hand", {"count": len(folder.changed), "path": folder.changed[0]}
    if receipt is None:
        return "new", {}
    if all(row["state"] == "same" for row in rows):
        return "up-to-date", {}
    if receipt.descriptor == schema.descriptor_sha256:
        return "options-changed", {}
    return "device-changed", {"new": len(names - receipt.names) if receipt.names else 0,
                              "gone": len(receipt.names - names)}


def make_plan(descriptor, output, *, inside=False, targets=None, namespace=None, device_name=None,
              client_runtime=False, structural_metadata=False, wire_editing=False, qt_session=False):
    """The answer as a dict: its state, the files, and the command that makes them.

    inside: `output` is the folder the user chose for the code of any device.
    What is None is taken from the folder's own manifest, else from the device.
    A folder that cannot be used is a state too: who the device is, is told anyway.
    """
    data = read_descriptor_file(descriptor)
    try:
        schema = load_schema(data)
    except InvalidDescriptor as error:
        raise description_problem(data, error, True) from error
    device = device_of(descriptor, device_name)
    base = safe_name(device["name"])
    answer = {"state": "", "facts": {}, "device": device, "summary": summary(schema), "suggested_namespace": base,
              "output": "", "from_folder": False, "targets": list(targets or ()), "namespace": namespace or base,
              "files": [], "count": 0, "manifest": cli.MANIFEST}
    if not str(output).strip():
        return {**answer, "state": "no-folder"}
    target = Path(output).absolute()
    try:
        _plan_folder(answer, data, schema, str(Path(descriptor).absolute()), target, inside, targets, namespace,
                     {"client_runtime": client_runtime, "structural_metadata": structural_metadata,
                      "wire_editing": wire_editing, "qt_session": qt_session})
    except Problem as problem:
        answer.update(problem.answer())
    except OSError as error:
        answer.update(creating_problem(error, answer["output"] or target, {}).answer())
    except ValueError as error:  # A symlink on the way, a file where the folder goes.
        answer.update(Problem("failed", str(error), reason=str(error)).answer())
    return answer


def _plan_folder(answer, data, schema, descriptor, target, inside, targets, namespace, options):
    """The part of the plan that looks at the folder; fills in the answer."""
    names = {schema.endpoint_path(endpoint) for endpoint in schema.endpoints}
    free = None
    if inside:
        target, receipt, free = choose_folder(target, answer["suggested_namespace"], names)
    else:
        receipt = Receipt.of(target)
    ours = receipt is not None and receipt.same_device(names)
    if targets is None:
        targets = receipt.targets if ours and receipt.targets else ("cpp",)
    if namespace is None:
        namespace = receipt.namespace if ours and receipt.namespace else answer["suggested_namespace"]
    # What the command line once added to this folder stays: without it the update would remove those files.
    options = {name: wanted or (ours and receipt.options.get(name) is True) for name, wanted in options.items()}
    options["client_runtime"] = options["client_runtime"] and bool({"js", "ts"} & set(targets))
    options["qt_session"] = options["qt_session"] and "cpp" in targets
    answer.update(output=str(target), from_folder=ours, targets=list(targets), namespace=namespace)
    if not targets:
        answer["state"] = "no-target"
        return
    problem = namespace_problem(namespace)
    if problem:
        answer.update(state="bad-namespace", facts={"reason": problem[0], "word": problem[1]})
        return
    schema = load_schema(data, namespace)
    files = cli.render(schema, targets, **options)
    answer["count"] = len(files)
    # Those of the web begin with the handles, which only the client runtime brings.
    answer["examples"] = {name: {**example(schema, name), "path": str(target / name)} for name in targets
                          if name == "cpp" or options["client_runtime"]}
    folder = cli.Folder(files, target)
    answer["files"] = rows = file_rows(folder)
    folder.refuse(keep_changed=True)
    answer["state"], answer["facts"] = _state(folder, receipt, schema, names, rows)
    if free is not None:
        answer["alternative"] = {"output": str(free), "namespace": free.name, "folder": free.name}
    if answer["state"] != "up-to-date":
        answer["create"] = ["generate", descriptor, "--output", str(target), "--targets", ",".join(targets),
                            "--namespace", namespace,
                            *("--" + name.replace("_", "-") for name, wanted in options.items() if wanted),
                            *(["--keep-changed"] if folder.changed else [])]


def plan_text(answer):
    """The plan for a person at the console."""
    lines = [f"{answer['state']}: {answer['output']}"]
    for row in answer["files"]:
        state = row["state"]
        if "kept_as" in row:
            state = f"{row['becomes']}; yours is kept as {row['kept_as'].rpartition('/')[2]}"
        lines.append(f"  {row['path']}  {state}")
    return "\n".join(lines)

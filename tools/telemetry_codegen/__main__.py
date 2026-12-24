"""Command-line entry point; importing the package performs no I/O.

`python -m tools.telemetry_codegen` starts it in the SDK's folder. Another
program starts it from anywhere by the folder's path:
`python -I <sdk>/tools/telemetry_codegen`.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

if __package__:
    from .cli import main
else:
    from pathlib import Path
    import sys
    # The folder itself stands first in the path, and its modules are not to be found by bare names.
    sys.path[0] = str(Path(__file__).resolve().parents[1])
    from telemetry_codegen.cli import main

raise SystemExit(main())

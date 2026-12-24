# H7S build support

Authors: Ruslan Kovtun (shpegun60), codexAi. MIT.

`build.py` is the device-independent builder shared by the descriptor,
values-resource and optional protocol benches. It builds the selected fixture
against a captured LF source tree and a separate copy of a supplied Cube
scaffold. It never opens a serial port or invokes a programmer.

The scaffold must already contain the bench hooks, UART3 setup and 600 MHz
clock configuration. The builder uses CubeIDE ARM GCC 14.3.1, C++20,
Cortex-M7 hard float, no exceptions/RTTI, section GC and O2/Os without LTO.
Both complete images must fit the 64 KiB internal Flash range starting at
`0x08000000`. Image hashes, compiler identity, actual captured Git HEAD/dirty
state, source/scaffold hashes, objects, flags, maps, disassembly and individual
stack reports remain in the requested fresh artifact directory. Recorded
compiler frames are not summed call-chain or interrupt-stack measurements.

The tools run in the artifact directory and name its files relative to it, and
the runners write them so: `images.json` and `receipt.json` hold
`Current/O2/benchmark.elf` and `-Iinputs/lib`, and an image that embeds its
`__FILE__` holds `inputs/...`. The compiler, which is not in the directory, is
the one full path, `compiler_path`: verification of the artifacts opens it.
[relative_paths.py](relative_paths.py) checks this for all six H7S benches, with
stand-ins for the compiler, the programmer and the port and the retained
receipts' UART lines as the device's answers:

```sh
python tests/h7s_support/relative_paths.py
python tests/h7s_support/relative_paths.py --report build/mcu-host/report.json
```

The second form reads a report that a runner wrote, here the offline
[mcu/run.py](../core/mcu/run.py): its compiler is a name, its stack frames are
named from the repository root and a compiler's own header from `<compiler>/`.

[compile.py](compile.py) keeps the benches compiling. It finds every
`tests/**/h7s`, lets its `run.py` build with its own sources and flags, and runs
only the compiler for real: the HAL headers are ST's package, the project's own
headers are stand-ins, so neither the scaffold nor 14.3.1 is needed. It also puts
each image's objects together once, so a library source missing from a bench's
list is found. It makes no image for a board and says nothing about size or time.
CI runs it in the Cortex-M7 job:

```sh
python tests/h7s_support/compile.py --arm-cxx arm-none-eabi-g++ --cube-root <STM32CubeH7RS>
```

Each bench owns its protocol parser, correctness/timing coverage and optional
device session. Its `--run` requires an explicit programmer, adapter serial
and serial port, after both images have built. The session takes a fresh full
internal Flash backup, identifies the requested board, restores in `finally`
and verifies the complete read-back hash. No option bytes or external memory
are part of these sessions. Retained receipts in the bench folders describe
their historical source snapshots; this shared builder does not update them.
They were written before the reports were relative, and their full paths are
[neutral ones](../resources/evidence/README.md#neutral-paths).

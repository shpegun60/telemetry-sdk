#!/usr/bin/env python3
"""Compile every H7S bench for the Cortex-M7 without its board project.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
A bench needs a Cube project that is not in this repository and one exact
compiler, so CI cannot build its image, and two benches stopped compiling for a
month unseen. Here every tests/**/h7s/run.py builds as it does by hand, with its
own sources and flags, but of its commands only two kinds run for real: the
bench's sources are compiled, and its objects are put together once to see that
none misses a part of this library. The HAL headers are ST's package, the
project's own three headers are stand-ins. No image is made that a board could
take, and no port or programmer is touched.
"""
import argparse
import contextlib
import io
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import relative_paths  # noqa: E402  the stand-ins for everything that does not run

NUCLEO = ROOT / 'examples/nucleo_h7s3l8'
# What the benches use of the Cube project's own headers.
USART = '#pragma once\n#include "main.h"\n'
UART_BENCH = '''#pragma once
#include <stdint.h>
typedef struct { uint64_t total; uint32_t max; uint32_t calls; } BenchCounter;
#ifdef __cplusplus
extern "C" {
#endif
extern BenchCounter g_bench_usart_irq, g_bench_rx_dma_irq, g_bench_tx_dma_irq;
void bench_init(void);
void bench_loop(void);
#ifdef __cplusplus
}
#endif
'''
# Names a bench must find in its own objects; the rest is HAL and the C library.
OWN = re.compile(r'\b(telemetry|resource|example|tiny|boost)::|\bbench_(init|loop)\b|\btelemetry_')


def scaffold(folder, cube_root):
    """The project a bench is given: relative_paths' few files and the real HAL headers."""
    relative_paths.scaffold(folder)
    include = folder / 'Boot/Core/Inc'
    for name in ('main.h', 'stm32h7rsxx_hal_conf.h'):
        shutil.copyfile(NUCLEO / name, include / name)
    (include / 'usart.h').write_text(USART, encoding='utf-8')
    (include / 'uart_bench.h').write_text(UART_BENCH, encoding='utf-8')
    for relative in ('STM32H7RSxx_HAL_Driver/Inc', 'CMSIS/Device/ST/STM32H7RSxx/Include', 'CMSIS/Include'):
        shutil.copytree(cube_root / 'Drivers' / relative, folder / 'Drivers' / relative)
    return folder


class Tools:
    """The run() of a bench: real for its own sources, a stand-in for the rest."""

    def __init__(self, compiler):
        self.compiler, self.compiled, self.linked = compiler, 0, 0

    def real(self, command, log, cwd):
        result = subprocess.run(list(map(str, command)), cwd=cwd, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=900)
        Path(log).write_text(result.stdout, encoding='utf-8')
        if result.returncode:
            raise RuntimeError(f'{Path(log).name}: exit {result.returncode}\n{result.stdout[-6000:]}')
        return result.stdout

    def __call__(self, command, log, timeout=180, cwd=None):
        command = list(map(str, command))
        source = command[command.index('-c') + 1] if '-c' in command else ''
        if source.startswith('inputs/'):
            self.compiled += 1
            return self.real(command, log, cwd)
        text = relative_paths.stand_in(command, log, timeout, cwd)
        if '-Wl,--gc-sections' in command:
            self.link(command, log, cwd)
        return text

    def link(self, command, log, cwd):
        """What the image would keep of the bench's objects names no missing part of the library."""
        objects = [item for item in command if item.endswith('.o') and not item.startswith('common/')]
        whole = Path(log).with_name('whole.o')
        self.real([self.compiler, *(item for item in command if item.startswith('-m')), '-nostdlib', '-r',
                   '-Wl,--gc-sections', '-Wl,-e,bench_loop', '-Wl,-u,bench_init', *objects, '-o', whole],
                  Path(log).with_name('whole.log'), cwd)
        nm = Path(self.compiler).with_name(Path(self.compiler).name.replace('g++', 'nm'))
        missing = self.real([nm, '-u', '-C', whole], Path(log).with_name('missing.log'), cwd)
        found = [line.split(None, 1)[1] for line in missing.splitlines() if OWN.search(line)]
        if found:
            raise RuntimeError('The bench does not compile a source it needs: ' + '; '.join(found[:5]))
        self.linked += 1


def bench(run_py, cube, compiler, output):
    """One bench's own main(), up to the point where it would touch a board."""
    namespace = runpy.run_path(str(run_py))['main'].__globals__
    tools = Tools(compiler)
    for name in ('H7', 'SUPPORT'):
        if name in namespace:
            namespace[name]['build'].__globals__['run'] = tools
            namespace[name]['run'] = tools
    namespace['run'] = tools
    if 'CHECK' in namespace:
        # It reads the sections of a real image; there is none here.
        namespace['CHECK'].update(verify_build=lambda *_, **__: None, artifact_self_test=lambda *_: None)
    argv, sys.argv = sys.argv, ['run.py', '--cube', str(cube), '--arm-cxx', str(compiler), '--output', str(output)]
    try:
        # What it prints of an image's size is a stand-in's.
        with contextlib.redirect_stdout(io.StringIO()):
            namespace['main']()
    finally:
        sys.argv = argv
    # O2 and Os at least, or this check has looked at nothing.
    if tools.linked < 2 or tools.compiled < 2 * tools.linked:
        raise RuntimeError(f'only {tools.compiled} sources and {tools.linked} images were built')
    return tools


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--arm-cxx', default='arm-none-eabi-g++')
    parser.add_argument('--cube-root', type=Path, required=True,
                        help="ST's STM32CubeH7RS package; only its driver headers are read")
    parser.add_argument('--bench', action='append', help='only this directory, such as tests/core/mcu/h7s')
    args = parser.parse_args()
    compiler = shutil.which(args.arm_cxx)
    if not compiler:
        parser.error('no such compiler: ' + args.arm_cxx)
    benches = sorted(path for path in (ROOT / 'tests').rglob('h7s') if path.is_dir())
    without = [path.relative_to(ROOT).as_posix() for path in benches if not (path / 'run.py').is_file()]
    if without or not benches:
        raise SystemExit('A bench without run.py: ' + ', '.join(without or ['none found']))
    if args.bench:
        benches = [path for path in benches if path.relative_to(ROOT).as_posix() in args.bench]
        if len(benches) != len(args.bench):
            parser.error('not a bench: ' + ', '.join(args.bench))
    failed = []
    with tempfile.TemporaryDirectory(prefix='h7s-compile-') as temporary:
        folder = Path(temporary).resolve()
        cube = scaffold(folder / 'cube', args.cube_root.resolve())
        for path in benches:
            name = path.relative_to(ROOT).as_posix()
            start = time.monotonic()
            try:
                tools = bench(path / 'run.py', cube, Path(compiler).resolve(), folder / name.replace('/', '-'))
                print(f'{name}: {tools.compiled} sources, {tools.linked} images, '
                      f'{time.monotonic() - start:.0f} s', flush=True)
            except RuntimeError as error:
                failed.append(name)
                print(f'{name}: FAILED\n{error}', flush=True)
    if failed:
        raise SystemExit('Benches that do not build: ' + ', '.join(failed))
    print(f'H7S benches: {len(benches)} compile; no port, programmer or board used')


if __name__ == '__main__':
    main()

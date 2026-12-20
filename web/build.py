#!/usr/bin/env python3
"""Strictly compile every TypeScript source of the web runtime outside the checkout;
verify, or with --update publish, its committed JavaScript and declarations. MIT.

The sources are lib/client/web/Client.ts and web/{telemetry,DynamicClient,push,
WebSocketTransport,WebSocketConnection,Session}.ts. Each emits <name>.js and <name>.d.ts
beside itself; those emitted files stay committed because telemetry-ux installs this
package from git. The output mirrors the repository layout (OUTPUT/web/..., OUTPUT/lib/...).
"""
import argparse
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
MODULES = ('lib/client/web/Client', 'web/telemetry', 'web/DynamicClient', 'web/push',
           'web/WebSocketTransport', 'web/WebSocketConnection', 'web/Session')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--node', required=True)
    parser.add_argument('--tsc', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--update', action='store_true',
                        help='publish JS/declarations after strict compilation')
    args = parser.parse_args()
    output = Path(args.output).resolve()
    if output == ROOT or ROOT in output.parents:
        parser.error('compilation output must be outside the repository')
    output.mkdir(parents=True, exist_ok=True)
    subprocess.run([args.node, args.tsc, *(str(ROOT / (name + '.ts')) for name in MODULES),
                    '--strict', '--noUnusedLocals', '--noUnusedParameters', '--target', 'ES2022',
                    '--module', 'ES2022', '--declaration', '--newLine', 'lf',
                    '--rootDir', str(ROOT), '--outDir', str(output)], check=True)
    stale = []
    for name in MODULES:
        for extension in ('js', 'd.ts'):
            emitted = output / (name + '.' + extension)
            published = ROOT / (name + '.' + extension)
            canonical = emitted.read_text(encoding='utf8').replace('\r\n', '\n').encode('utf8')
            if args.update:
                published.write_bytes(canonical)
            elif not published.exists() or published.read_bytes() != canonical:
                stale.append(str(published))
    if stale:
        raise RuntimeError('emitted web runtime is stale; run web/build.py --update:\n' +
                           '\n'.join(stale))
    print('web runtime TypeScript: strict JS/declarations match for %d modules (LF)' % len(MODULES))


if __name__ == '__main__':
    main()

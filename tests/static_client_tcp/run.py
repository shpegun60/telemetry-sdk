#!/usr/bin/env python3
"""Build and run examples/static_client_tcp: a device model, the SDK generated from its
own descriptor, and the generated Static client reaching a DeviceServer over TCP on
127.0.0.1. No board, no other address. Authors: Ruslan Kovtun (shpegun60), codexAi. MIT."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
EXAMPLE = ROOT / "examples/static_client_tcp"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--qt-prefix", required=True)
    parser.add_argument("--cxx", default="g++")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--ninja", default="ninja")
    parser.add_argument("--python", default=sys.executable)
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or ROOT in out.parents:
        parser.error("Use a build directory outside the checkout")
    if out.exists() and any(out.iterdir()):
        parser.error("Use a fresh empty build directory; nothing is deleted")
    out.mkdir(parents=True, exist_ok=True)
    qt = Path(args.qt_prefix)
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    env["PATH"] = os.pathsep.join([str(Path(shutil.which(args.cxx) or args.cxx).parent), str(qt / "bin"), env["PATH"]])
    env["LD_LIBRARY_PATH"] = os.pathsep.join([str(qt / "lib"), env.get("LD_LIBRARY_PATH", "")])
    env["QT_QPA_PLATFORM"] = "offscreen"
    exe = ".exe" if os.name == "nt" else ""

    def run(name, command, cwd=out, timeout=900):
        result = subprocess.run(list(map(str, command)), env=env, cwd=cwd, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=timeout)
        (out / (name + ".log")).write_text(result.stdout, encoding="utf-8")
        if result.returncode:
            raise RuntimeError(name + " failed:\n" + result.stdout[-6000:])
        print(name + ": passed", flush=True)
        return result.stdout

    common = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_COMPILER=" + args.cxx,
              "-DCMAKE_MAKE_PROGRAM=" + args.ninja]
    prefix = out / "prefix"
    run("sdk-configure", [args.cmake, "-S", ROOT, "-B", out / "sdk", *common, "-DCMAKE_PREFIX_PATH=" + str(qt),
                          "-DTELEMETRY_COMPONENTS=device;host;qt_device_server;qt_tcp_transport",
                          "-DCMAKE_INSTALL_PREFIX=" + str(prefix)])
    run("sdk-install", [args.cmake, "--build", out / "sdk", "--target", "install"])
    sdk = out / "pump-sdk"
    consumer = [args.cmake, "-S", EXAMPLE, "-B", out / "app", *common,
                "-DCMAKE_PREFIX_PATH=" + str(prefix) + ";" + str(qt), "-DPUMP_API_DIR=" + str(sdk / "cpp")]
    run("app-configure", consumer)
    run("emulator-build", [args.cmake, "--build", out / "app", "--target", "emulator"])
    # The generator's input is the descriptor the device itself serves.
    descriptor = out / "pump.bin"
    run("descriptor", [out / "app" / ("emulator" + exe), "--descriptor", descriptor])
    run("generate", [args.python, "-m", "tools.telemetry_codegen", "generate", descriptor, "--targets", "cpp",
                     "--namespace", "pump_api", "--output", sdk], cwd=ROOT)
    run("client-build", [args.cmake, "--build", out / "app", "--target", "static_client"])

    device = subprocess.Popen([str(out / "app" / ("emulator" + exe))], env=env, text=True, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT)
    try:
        banner = device.stdout.readline()
        port = re.fullmatch(r"listening on 127\.0\.0\.1:(\d+)\s*", banner)
        if not port:
            raise RuntimeError("The emulator did not start: " + banner)
        client = run("client", [out / "app" / ("static_client" + exe), port[1]], timeout=60)
        found = re.findall(r"Static client over TCP: (\d+) checks, 0 failures", client)
        if len(found) != 1 or int(found[0]) < 10:
            raise RuntimeError("The client did not report its checks:\n" + client)
        rest = device.communicate(timeout=30)[0]
        if "Prime ran for 2500 ms, setpoint 8.0 bar" not in rest:
            raise RuntimeError("The device did not see the client's writes:\n" + rest)
    finally:
        if device.poll() is None:
            device.terminate()
    print("Static client over TCP: %s checks, the device saw its writes" % found[0])


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))

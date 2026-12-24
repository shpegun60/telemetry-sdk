"""Whole programs around the lines the generator gives for the finished screen.

The lines are put in unchanged. What they say the user has - `device` in C++,
`client` in JavaScript and TypeScript - is here in the least form that is real:
the SDK's own client, which was shown the device's header, and an object that
answers a read. A user puts the includes on top and the rest where it belongs;
cpp_source does just that.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""


def cpp_source(code, namespace, descriptor):
    lines = code.splitlines(keepends=True)
    includes = "".join(line for line in lines if line.startswith("#include"))
    body = "".join(line for line in lines if not line.startswith("#include"))
    header = ", ".join(f"std::byte{{{byte}}}" for byte in descriptor[:64])
    # The last line stands at the left as the others do: GCC warns of a deeper one after their last `if`.
    sent = "return sent ? 0 : 2;" if "const auto sent" in body else "return 0;"
    return (includes + "#include <integration/encoded/Backend.hpp>\n#include <array>\n#include <cstddef>\n"
            "#include <cstdint>\n\nnamespace {\n"
            f"constexpr std::array header{{{header}}};\n"
            "std::array<std::byte, 4096> output{}, input{};\n"
            "telemetry::client::Clock now{nullptr, +[](void*) noexcept { return std::uint32_t{0}; }};\n"
            "telemetry::integration::encoded::EncodedBackend backend{output, input, now};\n"
            f"{namespace}::client::DeviceClient<4, 4096> connection{{backend, now}};\n"
            f"[[maybe_unused]] {namespace}::client::Device device{{connection}};\n"
            "} // namespace\n\nint main() {\n"
            "if (connection.admit(header, 1) != telemetry::client::Status::Ok)\n"
            "    return 1;\n" + body + sent + "\n}\n")


def js_source(code):
    return "const client = {read: async () => ({value: 230.1})};\n" + code


def ts_source(code):
    return "import type {DeviceClient} from './ts/client.js';\ndeclare const client: DeviceClient;\n" + code


def js_output(made, unit):
    """What the JavaScript lines print when the read gives 230.1."""
    return f"{made['reads']} = 230.1" + (" " + unit if unit else "") if made["reads"] else ""

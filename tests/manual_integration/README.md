# Projects without CMake: the generated file list

[`run.py`](run.py) checks the list that CMake installs as
`share/telemetry/manual-integration/manual-integration.json` and that
[the STM32CubeIDE guide](../../doc/ManualIntegration.md) tells a person to follow.

It installs the SDK with every component that does not need Qt, then, with no CMake, compiles and
links the `device` program ([`tests/component_sets/Device.cpp`](../component_sets/Device.cpp)) for
Cortex-M7 with `arm-none-eabi-g++` from that list alone, and checks that:

- every component has a usable entry whose files exist, and no Qt component is listed for a
  microcontroller;
- the program builds and links from the `device` entry alone;
- leaving out one source makes the link fail for each source the program uses, and leaving out any
  one include directory makes the compile fail (the run reports which sources the program does not
  call);
- [`lib/telemetry/DeviceSources.cpp`](../../lib/telemetry/DeviceSources.cpp) includes exactly the
  sources the generated list gives `device`.

```sh
python3 -B tests/manual_integration/run.py --build-dir /external/manual-integration
```

`--list-file damaged.json` uses a hand-changed copy of the JSON in place of the installed one, to
show that the check fails when the list loses a file. It needs `cmake`, `ninja` and
`arm-none-eabi-g++`; it runs in the Cortex-M7 CI job.

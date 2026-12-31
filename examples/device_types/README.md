# A Qt program with the types of its device

[`Heating.hpp`](Heating.hpp) is a class of a Qt program that uses its device as `device.room.Limit`, with types made from
[`device/descriptor.bin`](device) by one line in [`CMakeLists.txt`](CMakeLists.txt). [The page](../../doc/user/DeviceTypes.md)
explains it and shows the same code; `tests/device_types/run.py` compares the two and does what stands below.

```sh
cmake -S examples/device_types -B build/device-types -DCMAKE_PREFIX_PATH="/path/to/sdk;/path/to/Qt"
cmake --build build/device-types
```

Python 3.10 or newer makes the types. Two more programs are built, the same thermostat in two firmwares. Start the first in one
window and the program in another:

```
> firmware_1 5577                > thermostat 127.0.0.1 5577
listening 5577                   connected
                                 21.5 degC
                                 done
                                 7
```

Now stop it and start `firmware_2`, where the limit is in kelvin and the temperature has another name:

```
> firmware_2 5577                > thermostat 127.0.0.1 5577
listening 5577                   This program was built for another firmware. Connected: Thermostat, kitchen, firmware 2.0
                                   room/Temperature is gone
                                   room/Limit is in K now, was in degC
                                   room/Limit has the range 278 to 303 now, was 5 to 30
                                   room/AirTemperature is new
```

The program did not read or write anything of it. Take the new description and build again:

```sh
firmware_2 --descriptor examples/device_types/device/descriptor.bin
cmake --build build/device-types
```

The compiler stops at `device_.room.Temperature`, and the build names the two places that use the limit.

This thermostat is a program on a computer, so its ID, `TH-0042`, is a constant. A real device takes its chip's own number and
never a constant: [which device it is](../../doc/user/GettingStarted.md#step-11-say-which-device-it-is).

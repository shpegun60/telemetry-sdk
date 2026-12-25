# A Qt program that works by name

[`Heating.hpp`](Heating.hpp) is a class of a Qt program that reads a value, changes it, writes it back, calls a
Service and a Command, all by their names. [The page](../../doc/user/QtByName.md) explains it and shows the
same code; `tests/device_files/run.py` compares the two, builds the program and runs it.

```sh
cmake -S examples/qt_by_name -B build/by-name -DCMAKE_PREFIX_PATH="/path/to/sdk;/path/to/Qt"
cmake --build build/by-name
build/by-name/qt_by_name                     # a thermostat of its own, on this computer
build/by-name/qt_by_name 192.168.1.10 5577   # a device that has these names
```

The first prints:

```
connected
done
7
restarting
```

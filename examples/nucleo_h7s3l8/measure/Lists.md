# A list agreed once, 2 January 2027

What the image [`scalars`](README.md) gave on a NUCLEO-H7S3L8 through its own ST-LINK with the pushes that SDK 1.8.0 has, and with those
of 1.7.0, one after the other. [How the pushes of a list work](../../../doc/DevicePushedValues.md).

| | |
| --- | --- |
| Before | the sources of SDK 1.7.0, commit `a6e7ff1`, with the `Loop.hpp` of the other, so that the meters are the same. SHA-256 of the image `63c01adcfce136d9...` |
| A list | commit `84f88f6`; `05808dd` with what was on `main` by then gives the same image, byte for byte. SHA-256 of the image `060be4021cf93302...` |
| Both | `-Os` with LTO, STM32CubeIDE's GCC 14.3.1; 600 MHz, instruction and data cache on |
| The computer | Windows 11, Qt 6.12.0, MinGW; the same `wire_cost --port` for both, which speaks to a device of before in its form, with `--runs 30` |
| When | 2 January 2027, 14:05 to 14:17, 30 s for each run |

24 runs, no value under another's name. How to read the columns is on the pages of [the meters](README.md#the-meters) and of
[the program](../../../tests/wire_cost/README.md#a-board-that-says-what-it-cost-it).

- **The count was right.** At 115,200 baud 50 values were counted to come 46.6 times a second and 300 9.2 times: 46.5 and 9.2. Ten could come
  132 times; 100 is what a shortest period of 10 ms allows.
- **Reading is what it was**, within 1 %.
- To make a push takes the processor less, too: 19 µs for 50 values where it was 36; 101 for 300 where it was 118 for 167. What is sent is
  shorter, and so is `Send`.
- The most of `Answer` beside the pushes of 300 values is 66 µs, where the lease of 167 took 996.

## Times

| The device | Baud | Values | Each is | They come | Times | Median, ms | 95 of 100 | 99 of 100 | Times a second | Spread of a push's age, ms | False | |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| before | 115200 | 10 | a Field | read | 1403 | 21.38 | 21.47 | 21.59 | 46.8 |  | 0 |  |
| before | 115200 | 10 | a Field | pushed | 2154 | 13.89 | 14.04 | 14.09 | 72.0 | 1.1 | 0 |  |
| before | 115200 | 50 | a Field | read | 355 | 84.50 | 84.68 | 85.03 | 11.8 |  | 0 |  |
| before | 115200 | 50 | a Field | pushed | 537 | 55.64 | 55.79 | 56.02 | 18.0 | 1.2 | 0 |  |
| before | 115200 | 300 | a Field | read | 61 | 492.19 | 492.51 | 492.93 | 2.0 |  | 0 |  |
| before | 115200 | 300 | a Field | 167 pushed every 440 ms, 133 read | 67 | 440.01 | 461.06 | 463.98 | 2.3 | 1.2 | 0 | pushes every 440.0 ms |
| before | 921600 | 10 | a Field | read | 9729 | 3.08 | 3.18 | 3.29 | 324.3 |  | 0 |  |
| before | 921600 | 10 | a Field | pushed | 2998 | 10.00 | 10.07 | 10.17 | 100.0 | 0.4 | 0 |  |
| before | 921600 | 50 | a Field | read | 2613 | 11.48 | 11.58 | 11.75 | 87.1 |  | 0 |  |
| before | 921600 | 50 | a Field | pushed | 2998 | 10.00 | 10.06 | 10.15 | 100.0 | 0.4 | 0 |  |
| before | 921600 | 300 | a Field | read | 454 | 66.16 | 66.53 | 66.98 | 15.1 |  | 0 |  |
| before | 921600 | 300 | a Field | 167 pushed every 58 ms, 133 read | 512 | 57.99 | 60.86 | 61.00 | 17.2 | 1.1 | 0 | pushes every 58.0 ms |
| a list | 115200 | 10 | a Field | read | 1403 | 21.38 | 21.46 | 21.56 | 46.8 |  | 0 |  |
| a list | 115200 | 10 | a Field | pushed | 2999 | 10.00 | 10.05 | 10.09 | 100.0 | 0.4 | 0 |  |
| a list | 115200 | 50 | a Field | read | 355 | 84.50 | 84.68 | 84.89 | 11.8 |  | 0 |  |
| a list | 115200 | 50 | a Field | pushed | 1395 | 21.50 | 21.55 | 21.61 | 46.5 | 1.2 | 0 |  |
| a list | 115200 | 300 | a Field | read | 61 | 492.15 | 492.40 | 492.64 | 2.0 |  | 0 |  |
| a list | 115200 | 300 | a Field | pushed | 275 | 108.49 | 108.56 | 108.61 | 9.2 | 1.2 | 0 |  |
| a list | 921600 | 10 | a Field | read | 9741 | 3.08 | 3.17 | 3.29 | 324.8 |  | 0 |  |
| a list | 921600 | 10 | a Field | pushed | 2999 | 10.00 | 10.08 | 10.21 | 100.0 | 0.4 | 0 |  |
| a list | 921600 | 50 | a Field | read | 2611 | 11.49 | 11.63 | 11.77 | 87.1 |  | 0 |  |
| a list | 921600 | 50 | a Field | pushed | 2999 | 10.00 | 10.08 | 10.17 | 100.0 | 0.4 | 0 |  |
| a list | 921600 | 300 | a Field | read | 453 | 66.27 | 66.88 | 67.75 | 15.1 |  | 0 |  |
| a list | 921600 | 300 | a Field | pushed | 2174 | 13.77 | 13.91 | 13.96 | 72.6 | 1.2 | 0 |  |

## The processor

Microseconds, the mean and the most of each.

| The device | Baud | Values | Each is | They come | Take | Answer | Push | Send | Turn | Turnaround |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| before | 115200 | 10 | a Field | read | 8.87 / 8.9 | 15.86 / 18.3 |  | 17.73 / 17.8 | 0.30 / 18.5 | 131.84 / 134.1 |
| before | 115200 | 10 | a Field | pushed | 7.83 / 9.5 | 10.17 / 13.0 | 9.41 / 10.6 | 17.73 / 17.8 | 0.31 / 18.0 | 1568.72 / 4486.7 |
| before | 115200 | 50 | a Field | read | 15.28 / 18.3 | 28.32 / 35.5 |  | 37.08 / 46.2 | 0.29 / 46.5 | 170.11 / 189.4 |
| before | 115200 | 50 | a Field | pushed | 19.21 / 26.6 | 72.56 / 105.8 | 36.40 / 42.2 | 69.01 / 69.4 | 0.32 / 106.0 | 17431.97 / 51966.9 |
| before | 115200 | 300 | a Field | read | 17.55 / 18.5 | 32.79 / 36.2 |  | 43.74 / 46.5 | 0.29 / 46.8 | 183.51 / 190.8 |
| before | 115200 | 300 | a Field | 167 pushed every 440 ms, 133 read | 16.39 / 77.8 | 34.65 / 996.1 | 117.89 / 122.5 | 64.47 / 221.4 | 0.30 / 996.3 | 26704.40 / 175253.5 |
| before | 921600 | 10 | a Field | read | 8.88 / 8.9 | 15.86 / 16.4 |  | 17.74 / 17.8 | 0.31 / 18.4 | 55.94 / 56.7 |
| before | 921600 | 10 | a Field | pushed | 7.83 / 9.5 | 9.99 / 12.4 | 9.30 / 10.5 | 17.74 / 17.8 | 0.32 / 18.0 | 34.62 / 38.0 |
| before | 921600 | 50 | a Field | read | 15.29 / 18.4 | 28.35 / 36.4 |  | 37.12 / 46.2 | 0.31 / 46.5 | 94.25 / 114.3 |
| before | 921600 | 50 | a Field | pushed | 19.21 / 26.6 | 72.06 / 105.7 | 36.14 / 41.7 | 69.30 / 69.4 | 0.32 / 105.9 | 1239.39 / 3542.3 |
| before | 921600 | 300 | a Field | read | 17.56 / 18.5 | 32.81 / 36.4 |  | 43.80 / 46.5 | 0.31 / 46.8 | 107.67 / 114.4 |
| before | 921600 | 300 | a Field | 167 pushed every 58 ms, 133 read | 16.16 / 77.8 | 30.80 / 995.9 | 118.05 / 124.3 | 64.54 / 223.1 | 0.32 / 996.1 | 3434.89 / 22535.4 |
| a list | 115200 | 10 | a Field | read | 8.84 / 8.9 | 14.51 / 16.9 |  | 17.73 / 17.8 | 0.29 / 18.1 | 130.46 / 133.0 |
| a list | 115200 | 10 | a Field | pushed | 8.61 / 17.6 | 7.26 / 12.2 | 6.36 / 7.4 | 10.05 / 10.1 | 0.30 / 20.2 | 1094.66 / 3056.9 |
| a list | 115200 | 50 | a Field | read | 15.25 / 18.4 | 27.26 / 34.8 |  | 37.08 / 46.3 | 0.29 / 46.5 | 169.01 / 188.4 |
| a list | 115200 | 50 | a Field | pushed | 25.77 / 69.0 | 16.09 / 38.7 | 19.39 / 19.6 | 27.97 / 28.1 | 0.31 / 61.6 | 1512.04 / 4240.9 |
| a list | 115200 | 300 | a Field | read | 17.52 / 18.5 | 32.02 / 35.2 |  | 43.75 / 46.5 | 0.29 / 46.8 | 182.72 / 189.6 |
| a list | 115200 | 300 | a Field | pushed | 68.03 / 112.4 | 38.84 / 66.1 | 100.90 / 102.1 | 136.98 / 140.0 | 0.31 / 140.2 | 13271.06 / 78599.2 |
| a list | 921600 | 10 | a Field | read | 8.85 / 8.9 | 14.50 / 14.9 |  | 17.74 / 17.8 | 0.30 / 18.1 | 54.54 / 55.1 |
| a list | 921600 | 10 | a Field | pushed | 8.61 / 17.6 | 6.85 / 10.9 | 6.36 / 6.5 | 10.06 / 10.1 | 0.32 / 18.6 | 76.23 / 154.7 |
| a list | 921600 | 50 | a Field | read | 15.27 / 18.3 | 27.25 / 34.6 |  | 37.12 / 46.2 | 0.30 / 46.9 | 93.12 / 112.8 |
| a list | 921600 | 50 | a Field | pushed | 25.76 / 69.0 | 16.11 / 38.6 | 19.32 / 19.4 | 28.00 / 28.1 | 0.32 / 60.0 | 627.03 / 1737.7 |
| a list | 921600 | 300 | a Field | read | 17.54 / 18.5 | 31.99 / 35.0 |  | 43.81 / 46.6 | 0.30 / 47.2 | 106.83 / 113.6 |
| a list | 921600 | 300 | a Field | pushed | 68.03 / 112.4 | 38.80 / 66.0 | 100.83 / 101.6 | 139.50 / 140.0 | 0.32 / 140.2 | 326.65 / 1312.8 |

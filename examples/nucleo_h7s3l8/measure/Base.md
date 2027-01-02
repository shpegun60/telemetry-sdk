# The base, 1 January 2027

What the [images of this folder](README.md) gave on a NUCLEO-H7S3L8 through its own ST-LINK, a change of the protocol is held against it.

| | |
| --- | --- |
| The firmware | the sources of commit `35ac435` but for what it changed in `Loop::speak()` ([#176](https://github.com/shpegun60/telemetry-sdk/pull/176)): SDK 1.6.0 and what was on its way to the next. `-Os` with LTO, STM32CubeIDE's GCC 14.3.1; 600 MHz, instruction and data cache on |
| The images | SHA-256 `a12a39f7d7ec272a...` (`scalars`), `5a47d8dad687e6b7...` (`blocks`) |
| The computer | Windows 11, the SDK's client of the same state in a program that never sleeps, Qt 6.12.0, MinGW 15.1; `wire_cost --port` with `--runs 30` |
| When | 1 January 2027, 23:27 to 23:50, 30 s for each run |

36 runs, no value under another's name, no lost answer. How to read the columns is on the pages of [the meters](README.md#the-meters) and of
[the program](../../../tests/wire_cost/README.md#a-board-that-says-what-it-cost-it). *Here and there* was asked for with one request a value, the worst
way; [with the gaps read along](#with-the-gaps-read-along) it ran two hours later.

## Times

| Baud | Values | Each is | They come | Times | Median, ms | 95 of 100 | 99 of 100 | Times a second | Spread of a push's age, ms | False | |
| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 115200 | 10 | a Field | read | 1383 | 21.57 | 22.42 | 23.06 | 46.4 |  | 0 |  |
| 115200 | 10 | a Field | pushed | 2154 | 13.91 | 14.19 | 14.46 | 71.9 | 1.3 | 0 |  |
| 115200 | 50 | a Field | read | 354 | 84.87 | 85.50 | 86.42 | 11.8 |  | 0 |  |
| 115200 | 50 | a Field | pushed | 537 | 55.65 | 55.85 | 56.01 | 18.0 | 1.2 | 0 |  |
| 115200 | 300 | a Field | read | 61 | 496.05 | 497.66 | 499.77 | 2.0 |  | 0 |  |
| 115200 | 300 | a Field | 167 pushed every 442 ms, 133 read | 66 | 442.02 | 464.10 | 464.30 | 2.3 | 1.0 | 0 | pushes every 442.0 ms |
| 921600 | 10 | a Field | read | 8528 | 3.42 | 4.13 | 4.75 | 292.7 |  | 0 |  |
| 921600 | 10 | a Field | pushed | 2998 | 10.01 | 10.63 | 11.26 | 99.9 | 1.3 | 0 |  |
| 921600 | 50 | a Field | read | 2236 | 13.19 | 15.45 | 17.78 | 75.8 |  | 0 |  |
| 921600 | 50 | a Field | pushed | 2998 | 10.00 | 10.35 | 10.61 | 100.0 | 0.8 | 0 |  |
| 921600 | 300 | a Field | read | 402 | 74.19 | 79.30 | 86.29 | 13.5 |  | 0 |  |
| 921600 | 300 | a Field | 167 pushed every 63 ms, 133 read | 470 | 63.06 | 66.86 | 67.63 | 15.9 | 1.4 | 0 | pushes every 63.1 ms |
| 115200 | 10 | a member of a struct of 16 | read | 2211 | 13.19 | 15.36 | 16.35 | 75.8 |  | 0 |  |
| 115200 | 50 | a member of a struct of 16 | read | 810 | 36.91 | 37.33 | 37.77 | 27.1 |  | 0 |  |
| 115200 | 300 | a member of a struct of 16 | read | 205 | 146.61 | 147.60 | 148.05 | 6.8 |  | 0 |  |
| 115200 | 10 | an element of `float[500]` | read | 166 | 181.05 | 181.34 | 181.71 | 5.5 |  | 0 |  |
| 115200 | 50 | an element of `float[500]` | read | 166 | 181.03 | 181.30 | 181.97 | 5.5 |  | 0 |  |
| 115200 | 300 | an element of `float[500]` | read | 166 | 181.00 | 181.48 | 182.87 | 5.5 |  | 0 |  |
| 115200 | 10 | in a row of registers | Modbus RTU | 3578 | 8.37 | 8.57 | 8.94 | 119.5 |  | 0 |  |
| 115200 | 50 | in a row of registers | Modbus RTU | 1346 | 22.27 | 22.49 | 22.76 | 44.9 |  | 0 |  |
| 115200 | 300 | in a row of registers | Modbus RTU | 233 | 129.20 | 129.87 | 130.27 | 7.7 |  | 0 |  |
| 115200 | 10 | here and there, one request a value | Modbus RTU | 572 | 52.49 | 53.43 | 54.23 | 19.0 |  | 0 |  |
| 115200 | 50 | here and there, one request a value | Modbus RTU | 112 | 267.77 | 280.49 | 284.83 | 3.7 |  | 0 |  |
| 115200 | 300 | here and there, one request a value | Modbus RTU | 19 | 1596.50 | 1659.85 | 1659.85 | 0.6 |  | 0 |  |
| 921600 | 10 | a member of a struct of 16 | read | 7716 | 3.22 | 8.39 | 11.16 | 310.4 |  | 0 |  |
| 921600 | 50 | a member of a struct of 16 | read | 4650 | 6.28 | 7.73 | 8.22 | 159.4 |  | 0 |  |
| 921600 | 300 | a member of a struct of 16 | read | 1502 | 19.86 | 20.85 | 21.70 | 50.4 |  | 0 |  |
| 921600 | 10 | an element of `float[500]` | read | 1207 | 24.68 | 26.53 | 28.07 | 40.5 |  | 0 |  |
| 921600 | 50 | an element of `float[500]` | read | 1167 | 25.54 | 28.70 | 30.23 | 39.2 |  | 0 |  |
| 921600 | 300 | an element of `float[500]` | read | 1183 | 25.09 | 27.36 | 28.52 | 39.9 |  | 0 |  |
| 921600 | 10 | in a row of registers | Modbus RTU | 6495 | 4.57 | 5.12 | 5.44 | 218.8 |  | 0 |  |
| 921600 | 50 | in a row of registers | Modbus RTU | 4648 | 6.22 | 7.47 | 8.03 | 160.7 |  | 0 |  |
| 921600 | 300 | in a row of registers | Modbus RTU | 890 | 33.89 | 34.83 | 35.43 | 29.5 |  | 0 |  |
| 921600 | 10 | here and there, one request a value | Modbus RTU | 721 | 41.51 | 42.61 | 43.56 | 24.1 |  | 0 |  |
| 921600 | 50 | here and there, one request a value | Modbus RTU | 143 | 208.67 | 219.29 | 230.82 | 4.8 |  | 0 |  |
| 921600 | 300 | here and there, one request a value | Modbus RTU | 25 | 1242.64 | 1301.48 | 1302.46 | 0.8 |  | 0 |  |

## The processor

Microseconds, the mean and the most of each; 600 cycles are one.

| Baud | Values | Each is | They come | Take | Answer | Push | Send | Turn | Turnaround |
| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 115200 | 10 | a Field | read | 8.87 / 8.9 | 15.84 / 17.9 |  | 17.73 / 17.8 | 0.30 / 18.1 | 131.84 / 133.6 |
| 115200 | 10 | a Field | pushed | 7.83 / 9.6 | 11.59 / 15.0 | 9.41 / 10.5 | 17.73 / 17.8 | 0.31 / 18.0 | 2209.97 / 6408.0 |
| 115200 | 50 | a Field | read | 15.28 / 18.3 | 28.20 / 35.8 |  | 37.08 / 46.2 | 0.30 / 46.5 | 170.00 / 189.7 |
| 115200 | 50 | a Field | pushed | 19.21 / 26.6 | 122.99 / 182.1 | 36.69 / 37.9 | 69.01 / 69.4 | 0.32 / 182.2 | 18329.92 / 54585.7 |
| 115200 | 300 | a Field | read | 17.55 / 18.5 | 32.80 / 35.9 |  | 43.75 / 46.5 | 0.30 / 46.8 | 183.53 / 190.5 |
| 115200 | 300 | a Field | 167 pushed every 442 ms, 133 read | 16.39 / 77.8 | 38.96 / 1886.1 | 118.66 / 120.6 | 64.40 / 221.4 | 0.31 / 1886.3 | 26500.34 / 175867.6 |
| 921600 | 10 | a Field | read | 8.88 / 8.9 | 15.84 / 17.6 |  | 17.74 / 17.8 | 0.31 / 18.4 | 55.94 / 57.6 |
| 921600 | 10 | a Field | pushed | 7.84 / 9.6 | 11.34 / 14.3 | 9.27 / 9.7 | 17.73 / 17.8 | 0.34 / 18.0 | 36.08 / 40.2 |
| 921600 | 50 | a Field | read | 15.29 / 18.3 | 28.32 / 35.8 |  | 37.12 / 46.2 | 0.31 / 46.9 | 94.23 / 114.0 |
| 921600 | 50 | a Field | pushed | 19.23 / 26.7 | 122.95 / 182.0 | 36.53 / 37.7 | 69.31 / 69.4 | 0.33 / 182.2 | 1903.24 / 5457.9 |
| 921600 | 300 | a Field | read | 17.56 / 18.5 | 32.80 / 40.5 |  | 43.80 / 46.5 | 0.31 / 47.0 | 107.67 / 119.1 |
| 921600 | 300 | a Field | 167 pushed every 63 ms, 133 read | 16.16 / 77.8 | 31.51 / 1886.2 | 118.59 / 121.7 | 64.96 / 223.1 | 0.33 / 1886.4 | 3333.93 / 22561.9 |
| 115200 | 10 | a member of a struct of 16 | read | 4.47 / 4.5 | 8.52 / 9.2 |  | 11.85 / 12.0 | 0.30 / 12.3 | 114.32 / 115.0 |
| 115200 | 50 | a member of a struct of 16 | read | 8.10 / 8.2 | 47.80 / 52.0 |  | 38.82 / 39.0 | 0.30 / 52.1 | 184.18 / 188.4 |
| 115200 | 300 | a member of a struct of 16 | read | 20.79 / 20.9 | 172.37 / 173.7 |  | 164.38 / 165.3 | 0.29 / 174.0 | 447.07 / 449.3 |
| 115200 | 10 | an element of `float[500]` | read | 4.51 / 4.5 | 34.12 / 34.5 |  | 225.05 / 226.4 | 0.29 / 226.8 | 353.16 / 355.0 |
| 115200 | 50 | an element of `float[500]` | read | 4.51 / 4.6 | 34.12 / 34.5 |  | 225.05 / 226.4 | 0.29 / 226.8 | 353.16 / 355.1 |
| 115200 | 300 | an element of `float[500]` | read | 4.51 / 4.5 | 34.11 / 34.5 |  | 225.04 / 226.4 | 0.29 / 226.8 | 353.13 / 355.0 |
| 115200 | 10 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 19.91 / 23.8 |  | 0.68 / 0.8 | 0.15 / 25.1 | 1770.87 / 1775.0 |
| 115200 | 50 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 99.90 / 100.4 |  | 0.80 / 0.8 | 0.14 / 101.6 | 1850.98 / 1851.5 |
| 115200 | 300 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 120.11 / 124.9 |  | 0.81 / 0.9 | 0.14 / 126.2 | 1871.20 / 1876.0 |
| 115200 | 10 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.70 / 34.3 |  | 0.66 / 0.7 | 0.16 / 36.0 | 1783.64 / 1785.3 |
| 115200 | 50 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.71 / 33.3 |  | 0.66 / 0.7 | 0.16 / 34.7 | 1783.65 / 1784.2 |
| 115200 | 300 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.71 / 33.1 |  | 0.66 / 0.7 | 0.16 / 34.7 | 1783.65 / 1784.1 |
| 921600 | 10 | a member of a struct of 16 | read | 4.47 / 4.6 | 8.51 / 9.0 |  | 11.86 / 12.0 | 0.31 / 12.6 | 38.39 / 39.1 |
| 921600 | 50 | a member of a struct of 16 | read | 8.11 / 8.2 | 47.83 / 48.4 |  | 38.85 / 39.0 | 0.31 / 48.6 | 108.32 / 109.1 |
| 921600 | 300 | a member of a struct of 16 | read | 20.85 / 20.9 | 173.05 / 173.9 |  | 165.06 / 165.3 | 0.31 / 174.1 | 372.53 / 373.7 |
| 921600 | 10 | an element of `float[500]` | read | 4.50 / 4.6 | 34.25 / 34.5 |  | 226.19 / 226.4 | 0.30 / 227.1 | 278.49 / 279.1 |
| 921600 | 50 | an element of `float[500]` | read | 4.51 / 4.6 | 34.24 / 34.5 |  | 226.18 / 226.4 | 0.30 / 226.8 | 278.48 / 279.2 |
| 921600 | 300 | an element of `float[500]` | read | 4.51 / 4.6 | 34.25 / 34.5 |  | 226.19 / 226.4 | 0.30 / 227.1 | 278.50 / 279.3 |
| 921600 | 10 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 19.91 / 20.5 |  | 0.68 / 0.7 | 0.17 / 21.7 | 1770.85 / 1771.4 |
| 921600 | 50 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 99.90 / 100.2 |  | 0.80 / 0.8 | 0.16 / 101.5 | 1850.96 / 1851.3 |
| 921600 | 300 | in a row of registers | Modbus RTU | 0.17 / 0.2 | 120.11 / 124.9 |  | 0.81 / 0.9 | 0.15 / 126.2 | 1871.19 / 1876.0 |
| 921600 | 10 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.70 / 33.5 |  | 0.66 / 0.7 | 0.17 / 34.7 | 1783.63 / 1784.6 |
| 921600 | 50 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.71 / 33.2 |  | 0.66 / 0.7 | 0.17 / 34.4 | 1783.63 / 1784.2 |
| 921600 | 300 | here and there, one request a value | Modbus RTU | 0.17 / 0.2 | 32.71 / 33.1 |  | 0.66 / 0.7 | 0.17 / 34.7 | 1783.64 / 1784.1 |

## With the gaps read along

`blocks` once more on 2 January 2027, until 02:05, by the same board and computer: the firmware and the computer's program of commit `f02627f`, the image's SHA-256 `6d1acd3ee2247984...`. 30 runs,
no value under another's name, no lost answer. Every second value of an array, and a request reads 31 of them with what lies between:

| Baud | Values | Each is | They come | Times | Median, ms | 95 of 100 | 99 of 100 | Times a second | Spread of a push's age, ms | False | |
| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 115200 | 10 | here and there, the gaps read along | Modbus RTU | 2581 | 11.53 | 12.14 | 12.46 | 86.8 |  | 0 |  |
| 115200 | 50 | here and there, the gaps read along | Modbus RTU | 683 | 43.91 | 44.31 | 44.79 | 22.8 |  | 0 |  |
| 115200 | 300 | here and there, the gaps read along | Modbus RTU | 118 | 254.38 | 255.63 | 255.82 | 3.9 |  | 0 |  |
| 921600 | 10 | here and there, the gaps read along | Modbus RTU | 6347 | 4.73 | 4.81 | 4.95 | 211.3 |  | 0 |  |
| 921600 | 50 | here and there, the gaps read along | Modbus RTU | 2469 | 12.13 | 12.33 | 12.52 | 82.4 |  | 0 |  |
| 921600 | 300 | here and there, the gaps read along | Modbus RTU | 461 | 65.23 | 65.66 | 66.00 | 15.3 |  | 0 |  |

| Baud | Values | Each is | They come | Take | Answer | Push | Send | Turn | Turnaround |
| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 115200 | 10 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 56.52 / 58.0 |  | 0.70 / 0.7 | 0.14 / 59.2 | 1807.51 / 1809.0 |
| 115200 | 50 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 96.42 / 113.0 |  | 0.78 / 0.8 | 0.14 / 114.4 | 1847.48 / 1864.2 |
| 115200 | 300 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 109.94 / 112.8 |  | 0.81 / 0.8 | 0.14 / 114.1 | 1861.04 / 1863.9 |
| 921600 | 10 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 56.52 / 57.4 |  | 0.70 / 0.8 | 0.17 / 58.8 | 1807.49 / 1808.5 |
| 921600 | 50 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 96.42 / 112.8 |  | 0.78 / 0.8 | 0.16 / 114.2 | 1847.46 / 1864.0 |
| 921600 | 300 | here and there, the gaps read along | Modbus RTU | 0.17 / 0.2 | 109.94 / 112.8 |  | 0.81 / 0.8 | 0.15 / 114.4 | 1861.00 / 1864.0 |

**How far two runs lie apart.** The other 24 runs are those of above again, two hours later. At 115,200 baud the times a second differ by 5 % at the most. At 921,600
they do by up to 20 %, both ways: 50 elements of a `float[500]` came 31.5 times a second for 39.2, ten registers in a row 233 for 219. The board's own times, `Answer`,
`Send` and `Turnaround`, are the same within 1 %, so the difference is not the board's; what it is was not looked into. A change of the protocol that gives less than that
at 921,600 baud is not seen in one run's times a second; the bytes and the board's own times show it.

## One by one

At 115,200 baud, with the image `scalars`: `--times 100 --write line/Echo --command meter/Hold`. 300 values pushed are 167 here and the rest is
not read.

| What | Times | Median, ms | 95 of 100, ms | 99 of 100, ms | |
| --- | ---: | ---: | ---: | ---: | --- |
| From Connect to the first value | 10 | 919.9 | 932.8 | 932.8 | description of 9 317 bytes, 303 Fields of one value of 4 bytes |
| 10 values read, one round | 100 | 22.2 | 22.4 | 22.7 | 45.1 a second |
| 10 values pushed, from one to the next | 100 | 13.9 | 14.2 | 14.2 | 71.9 a second, 10 of the values |
| 50 values read, one round | 100 | 86.1 | 86.8 | 87.6 | 11.6 a second |
| 50 values pushed, from one to the next | 100 | 55.6 | 56.1 | 56.4 | 18.0 a second, 50 of the values |
| 300 values read, one round | 100 | 502.3 | 534.6 | 537.7 | 2.0 a second |
| 300 values pushed, from one to the next | 100 | 177.7 | 177.9 | 178.1 | 5.6 a second, 167 of the values |
| A value written | 100 | 7.6 | 8.5 | 8.7 |  |
| A Command | 100 | 8.1 | 8.6 | 9.4 |  |
| A value written, beside 300 values read | 100 | 31.6 | 55.9 | 60.4 |  |
| A Command, beside 300 values read | 100 | 30.7 | 54.1 | 58.2 |  |

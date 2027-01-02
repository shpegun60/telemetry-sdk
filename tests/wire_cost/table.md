# What the protocol costs on the wire

Written by [run.py](README.md) with `--record`, and compared with in every run: a change of the protocol, of the client or of the device's side that costs a byte more or less fails until this file is renewed with it.

Counted between the SDK's own Qt client and its own device server, every byte each way with the framing of the line, without what TCP/IP or USB add. Only columns named *reckoned*, and the parts that say so, are not counted: 10 bits a byte at 115 200 baud, each way by itself, and 1.5 ms beside them for each exchange. That was measured on a NUCLEO-H7S3L8 through its ST-LINK with SDK 1.6.0, 1 January 2027 ([ReadCost](../../doc/ReadCost.md)).

## Values watched, serial line

| Values | Each is | They come | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is values | Reckoned ms | Times a second |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | a Field | read | 80 | 160 | 1 | 0 | 17 % | 22 | 44.8 |
| 50 | a Field | read | 280 | 680 | 2 | 0 | 21 % | 86 | 11.6 |
| 300 | a Field | read | 1 600 | 4 000 | 10 | 0 | 21 % | 501 | 2.0 |
| 10 | a Field | pushed | 0 | 87 | 0 | 1 | 46 % | 8 | 132.4 |
| 50 | a Field | pushed | 0 | 247 | 0 | 1 | 81 % | 21 | 46.6 |
| 300 | a Field | pushed | 0 | 1 247 | 0 | 1 | 96 % | 108 | 9.2 |
| 10 | a member of a struct of 16 | read | 38 | 102 | 1 | 0 | 29 % | 14 | 73.2 |
| 50 | a member of a struct of 16 | read | 72 | 344 | 1 | 0 | 48 % | 38 | 26.6 |
| 300 | a member of a struct of 16 | read | 192 | 1 484 | 1 | 0 | 72 % | 147 | 6.8 |
| 10 | a member of a struct of 16 | pushed | 0 | 87 | 0 | 1 | 46 % | 8 | 132.4 |
| 50 | a member of a struct of 16 | pushed | 0 | 247 | 0 | 1 | 81 % | 21 | 46.6 |
| 300 | a member of a struct of 16 | pushed | 0 | 1 247 | 0 | 1 | 96 % | 108 | 9.2 |
| 10 | an element of `float[1024]` | pushed | 0 | 87 | 0 | 1 | 46 % | 8 | 132.4 |
| 50 | an element of `float[1024]` | pushed | 0 | 247 | 0 | 1 | 81 % | 21 | 46.6 |
| 300 | an element of `float[1024]` | pushed | 0 | 1 247 | 0 | 1 | 96 % | 108 | 9.2 |

An element of the array is not read here, for its Field has 4 096 bytes and a frame of this line takes a value of 2 016. Pushed, it is cut out on the device.

## Values watched, TCP

| Values | Each is | They come | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is values |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 10 | a Field | read | 74 | 154 | 1 | 0 | 18 % |
| 50 | a Field | read | 268 | 668 | 2 | 0 | 21 % |
| 300 | a Field | read | 1 540 | 3 940 | 10 | 0 | 22 % |
| 10 | a Field | pushed | 0 | 81 | 0 | 1 | 49 % |
| 50 | a Field | pushed | 0 | 241 | 0 | 1 | 83 % |
| 300 | a Field | pushed | 0 | 1 241 | 0 | 1 | 97 % |
| 10 | a member of a struct of 16 | read | 32 | 96 | 1 | 0 | 31 % |
| 50 | a member of a struct of 16 | read | 66 | 338 | 1 | 0 | 50 % |
| 300 | a member of a struct of 16 | read | 186 | 1 478 | 1 | 0 | 72 % |
| 10 | a member of a struct of 16 | pushed | 0 | 81 | 0 | 1 | 49 % |
| 50 | a member of a struct of 16 | pushed | 0 | 241 | 0 | 1 | 83 % |
| 300 | a member of a struct of 16 | pushed | 0 | 1 241 | 0 | 1 | 97 % |
| 10 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 1 % |
| 50 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 5 % |
| 300 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 29 % |
| 10 | an element of `float[1024]` | pushed | 0 | 81 | 0 | 1 | 49 % |
| 50 | an element of `float[1024]` | pushed | 0 | 241 | 0 | 1 | 83 % |
| 300 | an element of `float[1024]` | pushed | 0 | 1 241 | 0 | 1 | 97 % |

## One request, alone and beside 300 values read

Beside values it is sent when the request of a portion has just gone, and everything on the line until its last answer is counted.

| Request | Beside it | Line | Bytes to the device | Bytes from it | Exchanges | Reckoned ms |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| A value written and read back | nothing | serial | 80 | 80 | 2 | 17 |
| A value written and read back | 300 values read | serial | 416 | 928 | 4 | 123 |
| A Command | nothing | serial | 38 | 38 | 1 | 8 |
| A Command | 300 values read | serial | 206 | 462 | 2 | 61 |
| A Batch of 20 writes | nothing | serial | 280 | 280 | 1 | 50 |
| A Batch of 20 writes | 300 values read | serial | 448 | 704 | 2 | 103 |
| A value written and read back | nothing | TCP | 68 | 68 | 2 |  |
| A value written and read back | 300 values read | TCP | 392 | 904 | 4 |  |
| A Command | nothing | TCP | 32 | 32 | 1 |  |
| A Command | 300 values read | TCP | 194 | 450 | 2 |  |
| A Batch of 20 writes | nothing | TCP | 274 | 274 | 1 |  |
| A Batch of 20 writes | 300 values read | TCP | 436 | 692 | 2 |  |

## How long a person waits beside 300 values, serial line

Reckoned: from the press to the last answer, at a hundred chance moments. Ten pushes of 300 values a second are more than the line carries.

| Request | Beside it | Middle, ms | Most, ms |
| --- | --- | ---: | ---: |
| A value written and read back | 300 values read | 96 | 122 |
| A value written and read back | 300 pushed every 200 ms | 46 | 122 |
| A value written and read back | 300 pushed every 100 ms | 179 | 230 |
| A Command | 300 values read | 35 | 61 |
| A Command | 300 pushed every 200 ms | 36 | 112 |
| A Command | 300 pushed every 100 ms | 66 | 116 |
| A Batch of 20 writes | 300 values read | 77 | 103 |
| A Batch of 20 writes | 300 pushed every 200 ms | 50 | 156 |
| A Batch of 20 writes | 300 pushed every 100 ms | 98 | 158 |

## What pushed values cost beside their pushes

The list of them is written once, a long one in pieces. Its lease is renewed every 5.0 s, as measured on a shorter lease, unless the program asks for another than one of 10 s.

| What | Line | Bytes to the device | Bytes from it | Exchanges | Reckoned ms |
| --- | --- | ---: | ---: | ---: | ---: |
| the list of 10 | serial | 162 | 20 | 1 | 17 |
| the list of 50 | serial | 642 | 20 | 1 | 59 |
| the list of 300 | serial | 3 708 | 80 | 4 | 335 |
| its lease once more | serial | 34 | 20 | 1 | 6 |
| the list of 10 | TCP | 156 | 14 | 1 |  |
| the list of 50 | TCP | 636 | 14 | 1 |  |
| the list of 300 | TCP | 3 684 | 56 | 4 |  |

## A file of 64 KiB

| Way | Beside it | Line | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is the file | Times the values came | Reckoned ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| from the device | nothing | serial | 638 | 66 279 | 34 | 0 | 98 % | 0 | 5 860 |
| from the device | 50 values read, in turn with it | serial | 5 398 | 77 839 | 68 | 0 | 79 % | 17 | 7 294 |
| from the device | 50 values pushed every 100 ms | serial | 638 | 74 183 | 34 | 32 | 88 % | 32 | 6 468 |
| to the device | nothing | serial | 67 080 | 1 292 | 65 | 0 | 96 % | 0 | 6 033 |
| to the device | 50 values read, in turn with it | serial | 76 208 | 23 476 | 130 | 0 | 66 % | 32 | 8 795 |
| to the device | 50 values pushed every 100 ms | serial | 67 080 | 16 853 | 65 | 63 | 78 % | 63 | 6 325 |
| from the device | nothing | TCP | 122 | 65 650 | 10 | 0 | 100 % | 0 |  |
| from the device | 50 values read, in turn with it | TCP | 1 462 | 68 990 | 20 | 0 | 93 % | 5 |  |
| to the device | nothing | TCP | 66 565 | 902 | 65 | 0 | 97 % | 0 |  |
| to the device | 50 values read, in turn with it | TCP | 75 303 | 22 696 | 130 | 0 | 67 % | 32 |  |

## From Connect to the first value

| Fields | Modbus map | Line | Description, bytes | Bytes to the first value | Exchanges to it | Reckoned ms to it | Bytes until all is read | Exchanges until then | Reckoned ms until then |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | no | serial | 4 052 | 4 650 | 11 | 420 | 4 837 | 14 | 441 |
| 100 | yes | serial | 4 052 | 4 673 | 11 | 422 | 8 189 | 17 | 736 |
| 1 000 | no | serial | 37 082 | 38 309 | 28 | 3 367 | 38 496 | 31 | 3 388 |
| 1 000 | yes | serial | 37 082 | 38 332 | 28 | 3 369 | 71 166 | 48 | 6 250 |
| 100 | no | TCP | 4 052 | 4 492 | 10 |  | 4 643 | 13 |  |
| 100 | yes | TCP | 4 052 | 4 515 | 10 |  | 7 934 | 15 |  |
| 1 000 | no | TCP | 37 082 | 37 622 | 14 |  | 37 773 | 17 |  |
| 1 000 | yes | TCP | 37 082 | 37 645 | 14 |  | 69 939 | 22 |  |

A device the program has seen before costs the same: every row was counted for the first connection and for the second, and the two are equal.

## What the opening is made of

| Fields | Modbus map | Line | The list of files and their sizes | The description | The session and what the device offers | The identity | The map | The value |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | no | serial | 299 in 6 | 4 126 in 2 | 233 in 4 | 99 in 1 |  | 80 in 1 |
| 100 | yes | serial | 345 in 7 | 4 126 in 2 | 233 in 4 | 99 in 1 | 3 306 in 2 | 80 in 1 |
| 1 000 | no | serial | 299 in 6 | 37 785 in 19 | 233 in 4 | 99 in 1 |  | 80 in 1 |
| 1 000 | yes | serial | 345 in 7 | 37 785 in 19 | 233 in 4 | 99 in 1 | 32 624 in 16 | 80 in 1 |
| 100 | no | TCP | 226 in 6 | 4 077 in 1 | 185 in 4 | 87 in 1 |  | 68 in 1 |
| 100 | yes | TCP | 260 in 7 | 4 077 in 1 | 185 in 4 | 87 in 1 | 3 257 in 1 | 68 in 1 |
| 1 000 | no | TCP | 226 in 6 | 37 207 in 5 | 185 in 4 | 87 in 1 |  | 68 in 1 |
| 1 000 | yes | TCP | 260 in 7 | 37 207 in 5 | 185 in 4 | 87 in 1 | 32 132 in 4 | 68 in 1 |

## 50 values on a line that damages bytes

An order of size and no more: any change of the traffic moves every damage after it. A false value would be one that came and is not what the device holds.

| One byte in | Values | Bytes on the line | Bytes damaged | Times the values came | Times they did not | Answers asked for again | Connections ended | False values |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 000 | read | 3 000 458 | 31 | 3 112 | 0 | 30 | 0 | 0 |
| 100 000 | pushed | 3 705 000 | 37 | 14 963 | 37 | 0 | 0 | 0 |
| 1 000 000 | read | 10 000 049 | 7 | 10 414 | 0 | 7 | 0 | 0 |
| 1 000 000 | pushed | 11 115 000 | 6 | 44 994 | 6 | 0 | 0 | 0 |

## What stands still after one damaged reply

Measured by the clock, in whole seconds, with the limits a program has that sets none; the gap of the pushes by the device's own clock.

| Damaged | A reading stands still, s | Pushed values stand still, s | Then the connection |
| --- | ---: | ---: | ---: |
| the reply of the reading | under 1 |  | stays |
| the reply of a lease's renewal before it | under 1 | 0 | stays |
| a push, 10 a second | 0 | 0.2 | stays |

## What a lost answer costs, 50 values read

Reckoned for 115 200 baud from the likelihood and the bytes of a round, not from the seed above. The answer is doubted after 302 ms, asked after and asked for again: 671 bytes in 2 exchanges. An answer lost three times in a row ends the connection.

| One byte in | Rounds of the values | An answer lost every, s | The values late by, ms | Share of the time without values | Three in a row, once in so many |
| --- | --- | ---: | ---: | ---: | ---: |
| 100 000 | one after the other | 9.0 | 363 | 3.9 % | 4 900 000 |
| 100 000 | one a second | 104.7 | 363 | 0.35 % | 4 900 000 |
| 1 000 000 | one after the other | 90.0 | 363 | 0.40 % | 4 800 000 000 |
| 1 000 000 | one a second | 1042.2 | 363 | 0.03 % | 4 800 000 000 |

## The same for 50 values pushed, 10 times a second

Reckoned from a push and a renewal as they were counted. A lost push is gone, and the next one comes. A lost renewal of the lease is asked for again like a reading, long before the lease is over, and the pushes go on meanwhile.

| One byte in | Bytes of a push | Bytes of a renewal | Renewed every, s | A push is lost every, s | A renewal is asked for again every, s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 100 000 | 247 | 54 | 5.0 | 40.5 | 9261.7 |
| 1 000 000 | 247 | 54 | 5.0 | 404.9 | 92595.0 |

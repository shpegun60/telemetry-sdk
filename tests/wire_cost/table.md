# What the protocol costs on the wire

Written by [run.py](README.md) with `--record`, and compared with in every run: a change of the protocol, of the client or of the device's side that costs a byte more or less fails until this file is renewed with it.

Counted between the SDK's own Qt client and its own device server, every byte each way with the framing of the line, without what TCP/IP or USB add. Only columns named *reckoned*, and the parts that say so, are not counted: 10 bits a byte at 115 200 baud, each way by itself, and 1.5 ms beside them for each exchange. That was measured on a NUCLEO-H7S3L8 through its ST-LINK with SDK 1.6.0, 1 January 2027 ([ReadCost](../../doc/ReadCost.md)).

## Values watched, serial line

| Values | Each is | They come | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is values | Reckoned ms | Times a second |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | a Field | read | 80 | 160 | 1 | 0 | 17 % | 22 | 44.8 |
| 50 | a Field | read | 280 | 680 | 2 | 0 | 21 % | 86 | 11.6 |
| 300 | a Field | read | 1 600 | 4 000 | 10 | 0 | 21 % | 501 | 2.0 |
| 10 | a Field | pushed | 0 | 160 | 0 | 1 | 25 % | 14 | 72.0 |
| 50 | a Field | pushed | 0 | 640 | 0 | 1 | 31 % | 56 | 18.0 |
| 300 | a Field | 167 pushed every 400 ms, 133 read | 732 | 3 840 | 5 | 1 | 26 % | 400 | 2.5 |
| 10 | a member of a struct of 16 | read | 38 | 102 | 1 | 0 | 29 % | 14 | 73.2 |
| 50 | a member of a struct of 16 | read | 72 | 344 | 1 | 0 | 48 % | 38 | 26.6 |
| 300 | a member of a struct of 16 | read | 192 | 1 484 | 1 | 0 | 72 % | 147 | 6.8 |

Pushes and readings share the line, which sends and receives at once: of 300 values the period is the shortest, in steps of 50 ms, at which every push comes and the rest is read as often.

Not possible today: a member or an element pushed, for a push carries whole scalar Fields; and an element of the array at all, for its Field has 4 096 bytes and a frame of this line takes a value of 2 016.

## Values watched, TCP

| Values | Each is | They come | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is values |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 10 | a Field | read | 74 | 154 | 1 | 0 | 18 % |
| 50 | a Field | read | 268 | 668 | 2 | 0 | 21 % |
| 300 | a Field | read | 1 540 | 3 940 | 10 | 0 | 22 % |
| 10 | a Field | pushed | 0 | 154 | 0 | 1 | 26 % |
| 50 | a Field | pushed | 0 | 634 | 0 | 1 | 32 % |
| 300 | a Field | pushed | 0 | 3 634 | 0 | 1 | 33 % |
| 10 | a member of a struct of 16 | read | 32 | 96 | 1 | 0 | 31 % |
| 50 | a member of a struct of 16 | read | 66 | 338 | 1 | 0 | 50 % |
| 300 | a member of a struct of 16 | read | 186 | 1 478 | 1 | 0 | 72 % |
| 10 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 1 % |
| 50 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 5 % |
| 300 | an element of `float[1024]` | read | 32 | 4 128 | 1 | 0 | 29 % |

Not possible today: a member or an element pushed, for a push carries whole scalar Fields.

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

Reckoned: from the press to the last answer, at a hundred chance moments. Ten pushes of 167 values a second are more than the line carries.

| Request | Beside it | Middle, ms | Most, ms |
| --- | --- | ---: | ---: |
| A value written and read back | 300 values read | 96 | 122 |
| A value written and read back | 167 pushed every 400 ms, 133 read | 128 | 297 |
| A value written and read back | 167 pushed every 100 ms, 133 read | 686 | 788 |
| A Command | 300 values read | 35 | 61 |
| A Command | 167 pushed every 400 ms, 133 read | 35 | 229 |
| A Command | 167 pushed every 100 ms, 133 read | 293 | 396 |
| A Batch of 20 writes | 300 values read | 77 | 103 |
| A Batch of 20 writes | 167 pushed every 400 ms, 133 read | 86 | 265 |
| A Batch of 20 writes | 167 pushed every 100 ms, 133 read | 314 | 417 |

## What a subscription costs beside its pushes

Written once to begin it, and the same again to renew its lease: every 5.0 s, as measured on a shorter lease, unless the program asks for another than one of 10 s.

| Values | Line | Bytes to the device | Bytes from it | Reckoned ms |
| --- | --- | ---: | ---: | ---: |
| 10 | serial | 86 | 20 | 11 |
| 50 | serial | 246 | 20 | 25 |
| 167 | serial | 714 | 20 | 65 |
| 10 | TCP | 80 | 14 |  |
| 50 | TCP | 240 | 14 |  |
| 300 | TCP | 1 240 | 14 |  |

## A file of 64 KiB

| Way | Beside it | Line | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is the file | Times the values came | Reckoned ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| from the device | nothing | serial | 638 | 66 279 | 34 | 0 | 98 % | 0 | 5 860 |
| from the device | 50 values read, in turn with it | serial | 5 398 | 77 839 | 68 | 0 | 79 % | 17 | 7 294 |
| from the device | 50 values pushed every 100 ms | serial | 638 | 86 759 | 34 | 32 | 75 % | 32 | 7 556 |
| to the device | nothing | serial | 67 080 | 1 292 | 65 | 0 | 96 % | 0 | 6 033 |
| to the device | 50 values read, in turn with it | serial | 76 208 | 23 476 | 130 | 0 | 66 % | 32 | 8 795 |
| to the device | 50 values pushed every 100 ms | serial | 67 080 | 41 612 | 65 | 63 | 60 % | 63 | 6 359 |
| from the device | nothing | TCP | 122 | 65 650 | 10 | 0 | 100 % | 0 |  |
| from the device | 50 values read, in turn with it | TCP | 1 462 | 68 990 | 20 | 0 | 93 % | 5 |  |
| to the device | nothing | TCP | 66 565 | 902 | 65 | 0 | 97 % | 0 |  |
| to the device | 50 values read, in turn with it | TCP | 75 303 | 22 696 | 130 | 0 | 67 % | 32 |  |

## From Connect to the first value

| Fields | Modbus map | Line | Description, bytes | Bytes to the first value | Exchanges to it | Reckoned ms to it | Bytes until all is read | Exchanges until then | Reckoned ms until then |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | no | serial | 4 052 | 4 650 | 11 | 420 | 4 833 | 14 | 441 |
| 100 | yes | serial | 4 052 | 4 673 | 11 | 422 | 8 185 | 17 | 736 |
| 1 000 | no | serial | 37 082 | 38 309 | 28 | 3 367 | 38 492 | 31 | 3 388 |
| 1 000 | yes | serial | 37 082 | 38 332 | 28 | 3 369 | 71 162 | 48 | 6 249 |
| 100 | no | TCP | 4 052 | 4 492 | 10 |  | 4 639 | 13 |  |
| 100 | yes | TCP | 4 052 | 4 515 | 10 |  | 7 930 | 15 |  |
| 1 000 | no | TCP | 37 082 | 37 622 | 14 |  | 37 769 | 17 |  |
| 1 000 | yes | TCP | 37 082 | 37 645 | 14 |  | 69 935 | 22 |  |

A device the program has seen before costs the same: every row was counted for the first connection and for the second, and the two are equal.

## What the opening is made of

| Fields | Modbus map | Line | The list of files and their sizes | The description | The session and what the device offers | The identity | The map | The value |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | no | serial | 299 in 6 | 4 126 in 2 | 229 in 4 | 99 in 1 |  | 80 in 1 |
| 100 | yes | serial | 345 in 7 | 4 126 in 2 | 229 in 4 | 99 in 1 | 3 306 in 2 | 80 in 1 |
| 1 000 | no | serial | 299 in 6 | 37 785 in 19 | 229 in 4 | 99 in 1 |  | 80 in 1 |
| 1 000 | yes | serial | 345 in 7 | 37 785 in 19 | 229 in 4 | 99 in 1 | 32 624 in 16 | 80 in 1 |
| 100 | no | TCP | 226 in 6 | 4 077 in 1 | 181 in 4 | 87 in 1 |  | 68 in 1 |
| 100 | yes | TCP | 260 in 7 | 4 077 in 1 | 181 in 4 | 87 in 1 | 3 257 in 1 | 68 in 1 |
| 1 000 | no | TCP | 226 in 6 | 37 207 in 5 | 181 in 4 | 87 in 1 |  | 68 in 1 |
| 1 000 | yes | TCP | 260 in 7 | 37 207 in 5 | 181 in 4 | 87 in 1 | 32 132 in 4 | 68 in 1 |

## 50 values on a line that damages bytes

An order of size and no more: any change of the traffic moves every damage after it. Ten seeds, this one among them, run by hand on 1 January 2027, ended 22 to 38 connections at one byte in 100 000 and 6 to 19 at one in 1 000 000. A false value would be one that came and is not what the device holds.

| One byte in | Values | Bytes on the line | Bytes damaged | Times the values came | Times they did not | Connections ended | False values |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 000 | read | 3 000 016 | 29 | 2 969 | 27 | 27 | 0 |
| 100 000 | pushed | 3 200 000 | 40 | 4 959 | 41 | 0 | 0 |
| 1 000 000 | read | 10 000 407 | 7 | 10 378 | 7 | 7 | 0 |
| 1 000 000 | pushed | 12 800 000 | 12 | 19 988 | 12 | 0 | 0 |

## What stands still after one damaged reply

Measured by the clock, in whole seconds, with the limits a program has that sets none; the gap of the pushes by the device's own clock.

| Damaged | A reading stands still, s | Pushed values stand still, s | Then the connection |
| --- | ---: | ---: | ---: |
| the reply of the reading | 30 |  | ends |
| the reply of a lease's renewal before it | 10 | 0 | ends |
| a push, 10 a second | 0 | 0.2 | stays |

## What a connection that ends costs, 50 values read

Reckoned for 115 200 baud from the likelihood and the bytes of a round, not from the seed above. *Waits* is how long the program waits for the reply: as it was measured above, and what the transport gives every exchange of the opening, 5 s beside the time of its bytes. What the program waits before it connects again comes on top.

| One byte in | Rounds of the values | Waits, ms | Exchanges to open it again | Bytes | Without values, ms | Connections last, s | Share of the time without values |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 000 | one after the other | 30 000 | 13 | 4 913 | 30 533 | 9.0 | 77 % |
| 100 000 | one after the other | 5 052 | 13 | 4 913 | 5 585 | 9.0 | 38 % |
| 100 000 | one a second | 30 000 | 13 | 4 913 | 30 533 | 104.7 | 23 % |
| 100 000 | one a second | 5 052 | 13 | 4 913 | 5 585 | 104.7 | 5 % |
| 1 000 000 | one after the other | 30 000 | 13 | 4 753 | 30 518 | 90.0 | 25 % |
| 1 000 000 | one after the other | 5 052 | 13 | 4 753 | 5 570 | 90.0 | 6 % |
| 1 000 000 | one a second | 30 000 | 13 | 4 753 | 30 518 | 1042.2 | 3 % |
| 1 000 000 | one a second | 5 052 | 13 | 4 753 | 5 570 | 1042.2 | 1 % |

## The same for 50 values pushed, 10 times a second

Reckoned from a push and a renewal as they were counted. The connection ends with a damaged renewal of the lease. The device pushes on while the session waits for its reply: until the lease is over when the request was lost, and as long as the lease renewed when the reply was.

| One byte in | Bytes of a push | Bytes of a renewal | Renewed every, s | A push is lost every, s | Connections last, s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 100 000 | 640 | 266 | 5.0 | 15.7 | 1882.2 |
| 1 000 000 | 640 | 266 | 5.0 | 156.3 | 18799.5 |

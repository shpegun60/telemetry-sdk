# What the protocol costs on the wire

Written by [run.py](README.md) with `--record`, and compared with in every run: a change of the protocol, of the client or of the device's side that costs a byte more or less fails until this file is renewed with it.

Counted between the SDK's own Qt client and its own device server, every byte each way with the framing of the line, without what TCP/IP or USB add. Only columns named *reckoned*, and the parts that say so, are not counted: 10 bits a byte at 115 200 baud and 10 ms beside them for each exchange, as measured for [ReadCost](../../doc/ReadCost.md).

## Values watched, serial line

| Values | Each is | They come | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is values | Reckoned ms | Times a second |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | a Field | read | 80 | 160 | 1 | 0 | 17 % | 31 | 32.4 |
| 50 | a Field | read | 280 | 680 | 2 | 0 | 21 % | 103 | 9.7 |
| 300 | a Field | read | 1 600 | 4 000 | 10 | 0 | 21 % | 586 | 1.7 |
| 10 | a Field | pushed | 0 | 160 | 0 | 1 | 25 % | 14 | 72.0 |
| 50 | a Field | pushed | 0 | 640 | 0 | 1 | 31 % | 56 | 18.0 |
| 300 | a Field | 167 pushed, 133 read | 732 | 3 840 | 5 | 1 | 26 % | 447 | 2.2 |
| 10 | a member of a struct of 16 | read | 38 | 102 | 1 | 0 | 29 % | 22 | 45.1 |
| 50 | a member of a struct of 16 | read | 72 | 344 | 1 | 0 | 48 % | 46 | 21.7 |
| 300 | a member of a struct of 16 | read | 192 | 1 484 | 1 | 0 | 72 % | 155 | 6.4 |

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

## One request, alone and beside 300 values

| Request | Beside it | Line | Bytes to the device | Bytes from it | Exchanges | Pushes | Reckoned ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| A value written and read back | nothing | serial | 80 | 80 | 2 | 0 | 34 |
| A value written and read back | 300 values read | serial | 416 | 928 | 4 | 0 | 157 |
| A value written and read back | 167 pushed, 133 read | serial | 416 | 2 972 | 4 | 1 | 334 |
| A Command | nothing | serial | 38 | 38 | 1 | 0 | 17 |
| A Command | 300 values read | serial | 206 | 462 | 2 | 0 | 78 |
| A Command | 167 pushed, 133 read | serial | 206 | 2 506 | 2 | 1 | 255 |
| A Batch of 20 writes | nothing | serial | 280 | 280 | 1 | 0 | 59 |
| A Batch of 20 writes | 300 values read | serial | 448 | 704 | 2 | 0 | 120 |
| A Batch of 20 writes | 167 pushed, 133 read | serial | 448 | 2 748 | 2 | 1 | 297 |
| A value written and read back | nothing | TCP | 68 | 68 | 2 | 0 |  |
| A value written and read back | 300 values read | TCP | 392 | 904 | 4 | 0 |  |
| A value written and read back | 300 pushed | TCP | 68 | 3 702 | 2 | 1 |  |
| A Command | nothing | TCP | 32 | 32 | 1 | 0 |  |
| A Command | 300 values read | TCP | 194 | 450 | 2 | 0 |  |
| A Command | 300 pushed | TCP | 32 | 3 666 | 1 | 1 |  |
| A Batch of 20 writes | nothing | TCP | 274 | 274 | 1 | 0 |  |
| A Batch of 20 writes | 300 values read | TCP | 436 | 692 | 2 | 0 |  |
| A Batch of 20 writes | 300 pushed | TCP | 274 | 3 908 | 1 | 1 |  |

## What a subscription costs beside its pushes

Written once to begin it, and the same again each time half of its lease is over (5 s of 10 s, unless the program says otherwise).

| Values | Line | Bytes to the device | Bytes from it | Reckoned ms |
| --- | --- | ---: | ---: | ---: |
| 10 | serial | 86 | 20 | 19 |
| 50 | serial | 246 | 20 | 33 |
| 167 | serial | 714 | 20 | 74 |
| 10 | TCP | 80 | 14 |  |
| 50 | TCP | 240 | 14 |  |
| 300 | TCP | 1 240 | 14 |  |

## A file of 64 KiB

| Way | Beside it | Line | Bytes to the device | Bytes from it | Exchanges | Pushes | Share that is the file | Times the values came | Reckoned ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| from the device | nothing | serial | 638 | 66 279 | 34 | 0 | 98 % | 0 | 6 149 |
| from the device | 50 values read, in turn with it | serial | 5 398 | 77 839 | 68 | 0 | 79 % | 17 | 7 905 |
| from the device | 50 values pushed, 10 times a second | serial | 638 | 87 399 | 34 | 33 | 74 % | 33 | 7 982 |
| to the device | nothing | serial | 67 080 | 1 292 | 65 | 0 | 96 % | 0 | 6 585 |
| to the device | 50 values read, in turn with it | serial | 76 208 | 23 476 | 130 | 0 | 66 % | 32 | 9 953 |
| to the device | 50 values pushed, 10 times a second | serial | 67 080 | 42 252 | 65 | 64 | 60 % | 64 | 10 141 |
| from the device | nothing | TCP | 122 | 65 650 | 10 | 0 | 100 % | 0 |  |
| from the device | 50 values read, in turn with it | TCP | 1 462 | 68 990 | 20 | 0 | 93 % | 5 |  |
| to the device | nothing | TCP | 66 565 | 902 | 65 | 0 | 97 % | 0 |  |
| to the device | 50 values read, in turn with it | TCP | 75 303 | 22 696 | 130 | 0 | 67 % | 32 |  |

## From Connect to the first value

| Fields | Modbus map | Line | Description, bytes | Bytes to the first value | Exchanges to it | Reckoned ms to it | Bytes until all is read | Exchanges until then | Reckoned ms until then |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | no | serial | 4 052 | 4 650 | 11 | 514 | 4 833 | 14 | 560 |
| 100 | yes | serial | 4 052 | 4 673 | 11 | 516 | 8 185 | 17 | 881 |
| 1 000 | no | serial | 37 082 | 38 309 | 28 | 3 605 | 38 492 | 31 | 3 651 |
| 1 000 | yes | serial | 37 082 | 38 332 | 28 | 3 607 | 71 162 | 48 | 6 657 |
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

Reckoned for 115 200 baud, one round of the values after the other. The first row waits for the reply as it was measured above. The second is a program that gives each reading what the transport gives every exchange of the opening: 5 s beside the time of its bytes. What the program waits before it connects again comes on top.

| One byte in | Waits for a reply, ms | Connections tried | Exchanges to open it again | Bytes | Without values, ms | Connections last, s | Share of the time without values |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 000 | 30 000 | 28 for 27 | 13 | 4 913 | 30 661 | 10.8 | 74 % |
| 100 000 | 5 052 | 28 for 27 | 13 | 4 913 | 5 713 | 10.8 | 35 % |
| 1 000 000 | 30 000 | 7 for 7 | 13 | 4 753 | 30 646 | 107.7 | 22 % |
| 1 000 000 | 5 052 | 7 for 7 | 13 | 4 753 | 5 698 | 107.7 | 5 % |

## The same for 50 values pushed, 10 times a second

Reckoned. The connection ends with a damaged renewal of the lease, one exchange every 5 s. The device pushes on while the session waits for its reply, for 5 s when the request was lost and as long as the lease renewed when the reply was.

| One byte in | A push is lost every, s | Connections last, s |
| --- | ---: | ---: |
| 100 000 | 15.7 | 1882.2 |
| 1 000 000 | 156.3 | 18799.5 |

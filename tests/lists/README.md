# Device-pushed values of a list agreed once

[`run.py`](run.py) holds [the list](../../doc/DevicePushedValues.md) to what a host sees of it, in three parts. No board is used.

```sh
python3 tests/lists/run.py --build-dir build/lists                                    # the first
python3 tests/lists/run.py --build-dir build/lists --cobs-root <cobs>                 # and the second
python3 tests/lists/run.py --build-dir build/lists --cobs-root <cobs> --qt-prefix <Qt>  # and the third
```

`--sanitize` for Clang, `--pushes` for more of the second.

**[main.cpp](main.cpp): the wire, the device and a host's class**, on a real `DeviceServer` and one clock:
- a capability there and back, and that a host from before lists does not take it for its own; a list in pieces of any length is the
  one in one piece; the CRC-32 is the usual one;
- what the device takes and refuses: half a number, a part that ends within a member, a place behind the end, a Field that is not there,
  more than a push holds; a piece twice, a gap, a piece within the head; the lease, and its end;
- its pushes: members and elements, those that stand together of one reading, states and presence, only what changed, the heartbeat, a line
  that is busy, and a value whose push was lost beside one that changes all the time: right again after a heartbeat;
- `BasicListSubscriber`: the list in pieces, the lease, a list that the device has forgotten, another's in its place, a device that
  began anew under the same session, one write at a time through `submitDue()`, and no answer taken for another's.

**[Names.cpp](Names.cpp): does a value ever stand under another name, or an old one for too long?** A device and a host that holds its list, over
COBS both ways. Every leaf of every Field is a hash of its place and of the millisecond that its push carries, so each byte that comes can
be said to be right or not. Meanwhile lists change, half of them to one of the same length, pieces and pushes are lost, doubled, late and
damaged in six ways, the device restarts and the host begins anew. Of a list that sends only what changed also what did not come is held
against the device: it is right at once, and after a push that was lost when one heartbeat is over. `run.py` runs 100,000 pushes each of four seeds, with buffers of 2,048 and
of 512 bytes. Ten million took a minute on 2 January 2027, and not one value was wrong:

```sh
python3 tests/lists/run.py --build-dir build/lists --cobs-root <cobs> --pushes 2500000
```

The program alone takes the damage, too: one frame in three, `names-2048 5000000 21 3`. Four such runs had 16 million damaged frames; 33 of them
passed the CRC-16 of the line, and none the stamp.

**[Session.cpp](Session.cpp): `watch()` of a `ConnectionSession`** on [a device of its own](Device.cpp), over TCP and over the serial line in memory of
[tests/lost_answers](../lost_answers/README.md): members and elements by their paths, 300 values in eight pieces, ids as before, only
what changed, one watch in the place of another, also from within a push. Each piece of the list and the lease with its request or its answer
lost; a device that forgets the list, and one that sends another's; a line that damages one byte in 5,000 both ways; and every
refusal in its words, with nothing sent.

## Whether it would be noticed

```sh
python3 tests/lists/run.py --build-dir build/lists-faults --cobs-root <cobs> --faults
```

takes eleven guards away, one after the other, in a copy of `lib/`, and wants each noticed: the stamp not looked at, a stamp over the head of
the list alone, a heartbeat that counts from any push, the old list running on while the new one is written over it, parts cut from another Field's reading or anywhere, a change
not noted or looked for in the first four bytes only, a state one place further, a piece within the head, the last piece refused when it
comes again. It takes some four minutes and is run by hand, after a change of the list.

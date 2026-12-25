# Installed device files

Reading and writing the device's files through the client's one queue, against
the relocated installed package. No board; only ephemeral localhost sockets.

- **Reader** (`Reader.cpp`, no Qt, no network). `files::FileReader` and the
  `files::list` / `files::stat` requests run against the real Resource protocol
  handler (`resource::protocol::process`) over an in-memory file table. Every
  ending of a read is reached on purpose:
  - complete, including an empty file and a log that grows past its Stat size;
  - the device refusing (an unknown index), a write-only file, a reply that is
    not a reply, a piece without progress from a misbehaving device;
  - the sink stopping, a timeout, a cancel while a piece is in flight and between
    pieces, the queue cancelling, a busy queue that is retried and a refusal;
  - `stopAfterCurrent()` with the real DeviceClient/Encoded backend at queued,
    offered, prepared and sent phases, for Stat and Read: the accepted reply
    drains without recovery and a later request shares the same FIFO; final
    EOF, timeout, refusal and malformed reply retain their actual results;
    the existing `cancel()` controls still require recovery after handoff.
- **Writer** (`Writer.cpp`, no Qt, no network). `files::FileWriter`,
  `files::write` and `files::save` against the real protocol handler over
  writable providers, some of them savable. Every ending of a write is reached on
  purpose:
  - complete, in pieces of the chunk size with `final` on the last only and no
    SAVE sent, a smaller chunk, and an empty file (one empty final piece);
  - a device that takes part of each piece: the rest sent from the cursor it
    returned, still final when it was;
  - not writable, another size, the content refused, a reply that is not one, a
    device that says complete before every byte, one that never completes (empty
    final pieces, a bounded number), one that moves its cursor without ever taking
    a byte (4096 replies, then Stalled), a timeout that ends it with nothing sent
    again;
  - a cancel between pieces (the provider's staged pieces leave the file as it
    was, a write from the start replaces them) and while a piece waits in the
    queue;
  - a busy queue retried, a refusal, a second start while running, a piece built in
    a scratch too small;
  - saving as a run of its own after the write, Stat first: a provider that
    persists at once (one SAVE) and one that persists in three steps (SAVE
    repeated from the returned cursor until complete), a save the provider
    refuses, a file that cannot save (NotWritable by its Stat, no SAVE sent), a
    save that never completes (4096 steps, then Stalled), a reply that is not
    one, the one-byte InvalidData, a timeout and a cancel in the middle of a
    save, and one `files::save` alone.
- **Limits** (`Limits.cpp`). What a device announces is what its buffers take.
  DeviceServers of 128/256 and 512/2048 bytes, read over TCP by the session:
  - both files say the buffers less the frame's header, at most the protocol's
    largest, and the numbers of the smallest and the largest buffers;
  - a Batch and a ReadMany whose request or reply is exactly the buffer are
    carried out; one byte more is refused by the host with `BufferTooSmall`,
    nothing reaches the device;
  - a watch of 60 Fields and a Batch of 100 Commands go whole in several
    requests, each item once and in order;
  - a file goes in pieces that fill the receive buffer, the size taken from
    `batch.bin`;
  - buffers that hold no Batch and no ReadMany still open the connection and
    read a Field;
  - the connection is the first one through all of it;
  - an `EncodedProfile` built by hand announces what it is told.

  `LimitsDevice.hpp` is its device, shared with
  [client_dynamic_web](../client_dynamic_web/README.md), where the JS/TS client
  makes the same requests.
- **Offers** (`Offers.cpp`). What one request to the device cannot hold is never
  sent. DeviceServers of 512 and 128 bytes with 160 Fields to push and an identity
  a client may rename, over TCP:
  - `subscribe.bin` says 118 and 22 Fields; a watch of exactly that many runs, one
    more is refused in words;
  - the largest rename there is, 292 bytes, goes to the 512-byte device; at 128
    the name has what the id, the model and the firmware leave: a name of exactly
    that length goes through, one byte more is refused in words (`nameProblem()`),
    and so is any name when nothing is left;
  - the connection is the first one through all of it.
- **Values** (`Values.cpp`, no Qt, no network). `/telemetry/values.bin` as the
  device serves it (`ValuesFile`, read in pieces) is read back on the host with
  `readValues` against a `RuntimeSchema` parsed from the descriptor's bytes, and
  every value through `DynamicValueView`: scalars, a nested struct, an enum by
  name, an array, a Field served Unavailable; read again after the device
  changed. Every wrong file is refused for its own reason with nothing visited:
  too short, magic, version, size, another descriptor, the Field count, tokens
  that do not add up either way, an unknown status, an Unavailable value that is
  not blank.
- **Session** (`Session.cpp`). A `ConnectionSession` over TCP to the native server:
  - the files are listed;
  - the descriptor and a 200000-byte file are read with a `FileReader` polled from
    the owner loop, with Field reads queued between its pieces;
  - the connection is cut in the middle of a read, which never ends as complete;
  - without a connection, the file requests are refused;
  - a second program is told that another one is using the device, and connects once the
    first has left; a connection lost after an answer, an answer that is no protocol and a
    port where nobody listens keep their own words;
  - a device with the encoded profile and its own file after the profile's
    (`resource::filesystem(profile.systemFiles(), ...)`) connects as a telemetry
    session, not files only, lists the profile's four files then its own, and has
    its own file read byte for byte; a table that does not begin with the
    profile's files is refused by the Server.
  - the identity file (`wire/IdentityWire.hpp`, `IdentityFile`): its bytes as
    written and read, a rename, every refusal of the reader (magic, version,
    flags, size, texts, id) and of the writer (an id unfit for a folder name, a
    control character, a text too long, broken UTF-8), a later version's extra
    text skipped, a read in pieces; `check()` - bytes that only rename the
    device taken, another id, model or firmware or bytes that are not an
    identity refused, nothing set refused; a plain `IdentityFile` read-only by
    Stat, a device's own class with `write()` Writable and with `save()` also
    Savable; its `write()` taking the whole file in one piece and refusing a
    piece or a later cursor;
  - the session reads it: already Reading when `ready()` turns true, then Known
    with the id, name, model and firmware, within 80 ms - driven by the
    session's own turns, not by its 100 ms backstop timer; renamed from the session
    (`rename()`, `renamable()`, `keepsName()`): the file written whole, saved in
    two SAVE steps, read back, `Renamed`; `renamable()` false while it runs and
    a second rename refused; the name it has, and the names an identity cannot
    hold, refused before anything is sent (`nameProblem()`); the device's
    refusal `NotRenamed` with the name kept; a name taken but its save refused
    `RenamedNotKept`; a device that shortens the name `Renamed` with what it
    serves; one that answers Ok but keeps the old name `NotRenamed`; a host's
    own WRITE or SAVE to the identity, and a WRITE to the session file, refused
    with ReadOnly (the SDK's seven files are the protocol's), while a WRITE to a
    mailbox at `/telemetry/rpc.bin` reaches the device; a disconnect before the request
    leaves `NotRenamed`, and one in the middle of a save `Unconfirmed`, each
    ending at once, once; a device without `save()` `RenamedUntilRestart`; a
    plain `IdentityFile` not renamable; a rename on the device reaches the next
    connection;
    without the file Absent; with another file under its name Unreadable with
    the reason, the connection still ready; an `IdentityFile` never `set()`
    (an empty file) Absent, not Unreadable; disconnecting forgets it.
- **Files only** (`FilesOnly.cpp`). Devices whose files are readable but whose
  descriptor is mistyped in its name, too small, or read whole and rejected by the
  parser connect files only: `ready()` false, telemetry refused, the limitation
  named, the listed paths kept, and their files - the broken descriptor included -
  read byte for byte. A device that answers with bytes that are not the protocol is
  a plain failure with no files. A files-only device's identity is read within
  80 ms of connecting, as a telemetry session's is, then renamed.
- **Watch** (`Watch.cpp`). Device-pushed values through a `ConnectionSession`
  against the native server with its encoded profile, `subscribe.bin` beside the
  profile's files and a `SubscriptionEndpoint` pumped between replies: the
  capability read as the connection becomes ready (`pushSupported()`,
  `pushCapability()`); watches the capability does not take refused with nothing
  sent (no id, no callback, a period, lease or heartbeat outside it, 33 ids, an
  id twice); a watch written before any read - the profile's session already
  the device's - `Starting` then `Running`, its pushes stamped with their
  arrival and following the device's value; Field reads beside the pushes, each
  with its own reply; the renewal keeping it past its first lease; a host's own
  WRITE to `subscribe.bin` refused with ReadOnly; Changed replacing Every -
  everything first, then only what changed, then a heartbeat, with no push of
  the old watch in the new callback; the stop ending it on the device with no
  callback after; a struct Field refused by the device, said in
  `watchProblem()`; a watch again after the refusal; the connection's end
  `Off`; a device without `subscribe.bin` not `pushSupported()`. Each refusal
  is also said in words through `watch(..., &problem)`.

  The same watch by paths, `watch(paths, options, callback)`, with each push
  decoded:
  - Paths that cannot be watched are refused before anything is sent, and the
    problem names the path. The cases are a misspelt path, a struct Field, a
    part of a Field, a Field named twice, an empty list, no callback, and a
    period the device does not take.
  - With `WatchOptions::every()`, in the paths' order rather than the Model's,
    each value is decoded at its path's position. Every push carries both
    values in order and follows the device's value.
  - A refused watch leaves the running one alone.
  - `WatchOptions::changed()` replaces it. Everything comes first, then only
    the Field that changed, still named by its path, then a heartbeat with no
    values.
  - After the stop and a disconnect, the problem reads "not connected to a
    device". A device without `subscribe.bin` says that it does not push.
- **Endpoint** (`Endpoint.cpp`). `ConnectionSession::endpoint(path)` against
  the native server with its profile.
  - A misspelt path, a missing member and a member of a Command's request are
    refused, each in words.
  - Reads: a whole Field, a member, a struct as a map, an array as a list, a
    read-only Field.
  - Writes:
    - from a number, hex text and padded float text;
    - an enum by name;
    - a negative signed value;
    - a struct from a map whose bool is text;
    - an array from mixed numbers and text.

    Each completes well under the idle heartbeat with no `wake()`, and
    `dataInvalidated()` follows.
  - Refusals with their words: out of range, not a whole number, an unknown
    enum name, a struct member missing or unknown, a nested member out of
    range, an array of the wrong length, a member written, a read-only Field,
    a Command written, a Field called, a struct request given nothing.
  - A Command with no request and one with a struct request, and a Service's
    response as a map.
  - An Endpoint of the previous connection refused (`NotAdmitted`) and said
    so, and "not connected" once disconnected.
  - Then `qt/Values.hpp` on its own against the same schema: a struct's round
    trip, refusals that leave the output alone, enums by number and text, a
    negative number for an unsigned type, an f32 overflow, a u32's upper
    bound, and no schema.
- **Answer** (`Answer.cpp`). The same endpoints asked with the asker first, and one
  [`Answer<T>`](../../doc/user/QtByName.md) for all of it, against a device that can hold its
  replies back and cut the line:
  - every shape of a value read, written and called with, and what stays today's call;
  - an answer never comes on the turn that asked; read, change and write twenty times, each
    straight from the answer before, and never busy;
  - an asker gone before the request leaves, while the answer is on its way, or with the
    answer already queued is not told, and its write is done;
  - busy, the device's no and a lost answer told apart; a write whose answer was lost counted
    once at the device, a new connection included;
  - one answer for each request when the connection is ended or the session deleted with
    some sent, some waiting and some refused;
  - each mistake of a program in words, and once in Qt's log over three tries that nobody
    looks at;
  - `value()` of an answer that has none ends the program with the reason.

  The runner also builds and runs [examples/qt_by_name](../../examples/qt_by_name/README.md)
  and compares its class with the page that shows it.
- **Modbus map** (`ModbusMap.cpp`). A `ConnectionSession` reads the
  `modbus.bin` a `modbus::Server` serves as the connection becomes ready: it is
  `Reading` when `ready()` turns true, then `Known` with the served bytes, which
  parse with the descriptor's fingerprint (a coil, an input register pair for a
  read-only Field, a holding pair). A WRITE or SAVE to it is refused with
  `ReadOnly`. Disconnecting forgets it, announced once; the next connection
  reads it again. Then every way it is not used: a device that lists none
  (`Absent`, never announced), an empty file (`Absent`), another descriptor's
  map, a PackedId the descriptor lacks, a damaged entry and a cut file
  (`Unreadable`, each with its reason), and a files-only connection, which
  lists the map but does not read it.
- **DeviceServer** (`DeviceServer.cpp`). One `tcp::DeviceServer` made once,
  with an application file and pushes, serving three connections in a row
  through `accept()` - each one starting with no session and nothing to send -
  to a `ConnectionSession`: the six files in order (the profile's four,
  `subscribe.bin`, then `/logs/events.csv`), a Field read, pushes following the
  device's value, the same outgoing bytes until `sent()`, and the connection's
  end taking its subscription with it. Then why a Server or a DeviceServer
  built wrong answers nothing: `fault()` for an empty buffer, buffers that
  overlap, a table out of order, a profile inside a buffer and push limits that
  make no capability; a faulted Server staying closed through `reset()`; a good
  one serving again after `reset()`.
  The port is `qt::DeviceListener`, with the server inside an object that
  counts what it sends.
- **DeviceServer frames** (`DeviceServerFrames.cpp`, no Qt, no network). The same
  server fed whole frames, as a serial line gives them: discovery, reads, and
  every frame that is not exactly one acceptable request refused without a reply
  while the link stays open.
- **Frame hosts** (`FrameHosts.cpp`, no Qt, no network). One host after another on
  such a link, with pushes running and a clock of its own:
  - the files listed again: the session, its request ids and its subscription
    stay; the pushes pause for a second after the last file request, or until a
    request of the session, and count in the sequence what they left out;
  - a host after one that never said goodbye: no push between its list and its
    session, then the old session, its pushes and its requests are gone, and a
    file the old host left half written is written from the start;
  - a write of `session.bin` that no connection's first may be (zero, three or
    five bytes, not final, from further on, a frame cut short or too long) leaves
    the present session alone;
  - a reply or a push that waits to be sent holds a list and a new session back;
  - over TCP a second session is still refused and a list pauses nothing.
- **Listener** (`Listener.cpp`). What a client's bytes, and a slow or leaving
  client, may do to a device served through `qt::DeviceListener`. A scripted
  server stands for the device and fails the test when it is asked wrongly:
  - a request a byte at a time, five requests in one write, 200 KB of requests,
    past what is held of a client's bytes: each answered once, in order;
  - the reply before a push that came due with it;
  - a client that does not read: after a few 4 MB frames no more go, the pushes
    due are skipped, later requests wait, and everything sent comes whole once it
    reads;
  - a second client turned away with the first untouched; the next one starting
    over, half a request of the one before forgotten;
  - a client that leaves and comes back at once, fifty times: let in each time,
    though the system may tell of the new connection before the old one's end
    (on Linux it does);
  - bytes that are no request, a connection the server, the application or the
    client ends - also while a request runs or a push reads the Model's values,
    when the server is closed after it, with a client that reads and one that
    does not;
  - a taken port, a port closed and opened again, the listener gone with a client
    connected;
  - and the `DeviceServer` itself: its discovery a byte at a time and twice in
    one write, garbage after it.

Session, FilesOnly, ModbusMap and Endpoint are served through the same
`DeviceListener`: Endpoint by a `DeviceServer`, the others by a `tcp::Server`
over a table of their own ([`Served.hpp`](Served.hpp)), since they list files a
`DeviceServer` would not. Watch keeps its own loop: it writes frames of its own
between the server's.

```sh
python3 -B tests/device_files/run.py --build-dir /external/device-files \
  --qt-prefix /path/to/qt --cxx g++
```

GCC 13 at -O3 reports the always-emplaced `std::optional` inside the ReadMany
Workbench completion as maybe-uninitialized once `Session.cpp` inlines it; the same
code builds clean in `tests/qt_read_many`. The session target keeps that warning
visible but not fatal.

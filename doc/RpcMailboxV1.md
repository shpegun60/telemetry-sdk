<a id="rpcmailbox-wire-контракт-v10-і-стани"></a>

# RpcMailbox: the v1.0 wire contract and states

**Status: an implemented optional provider, RPC wire v1.0.**
[`RpcMailbox`](../lib/integration/telemetry/v3/RpcMailbox.hpp) is connected explicitly;
it does not change the current Telemetry descriptor v3.1, Resource v1, DescriptorFile, ValuesFile
or the optional Bind/Exchange example. The normative words "must", "is allowed" and
"we reject" define the contract of the implementation. A complete runnable host example is
[`examples/rpc_mailbox`](../examples/rpc_mailbox/README.md). The existence of the code
is not a measurement of UART/TCP or an execution on an MCU.

The provider's source is chosen by the independent CMake component `rpc_server`;
it pulls in the Telemetry and Resource dependencies. The `resource_adapter` component
on its own keeps a Descriptor/Values-only build without compiling RPC.

[Documentation index](README.md) · [Architecture](Architecture.md) ·
[Resource protocol](../lib/resource/protocol/README.md) ·
[Encoded API](../lib/telemetry/model/Adapter.hpp)

<a id="1-призначення-і-межі"></a>

## 1. Purpose and limits

One optional read/write provider is published under the recommended
flat path `/telemetry/rpc.bin`. The path is set by the application in its array of
files; the file index stays a positional `u32`, as for the rest of Resource.

```mermaid
flowchart TD
    TCP["TCP: complete packets"] --> Q["Application queue + peer admission"]
    UART["UART: DMA / COBS / frame CRC"] --> Q
    Q --> OWNER["Telemetry Task: one remote dispatch owner"]
    OWNER --> RP["Resource protocol: LIST / STAT / READ / WRITE"]
    RP --> FILES["FileSystemView"]
    FILES --> DESC["DescriptorFile / ValuesFile / custom files"]
    FILES --> RPC["RpcMailbox: fixed request + result buffers"]
    OWNER --> PROCESS["rpc.process(nowMs)"]
    PROCESS --> RPC
    RPC --> ENC["Existing checked Model encoded API"]
    ENC --> APP["Application callbacks / objects"]
    NATIVE["Other tasks: direct Native API"] --> APP
```

The Telemetry Task, the transport queues, admission, clocks and the synchronization of the owner's
data belong to the application. The provider creates no tasks, mutexes, atomic fields,
dynamic queues or heap allocations. The native API stays direct.
Callbacks and all binding objects have stable addresses; rebinding/resetting a target
at the same time as a call is not allowed without external synchronization.

A borrowed `const T&` is allowed under the current
[lifetime contract](BorrowedNativeValues.md#lifetime-and-synchronization).
The application protects the referent for the whole time of encoding. ValuesFile
still reads the live Fields; RPC adds no shared snapshot of all values.

<a id="2-сеанс-і-власність"></a>

## 2. Session and ownership

One mailbox serves **one admitted client session**. TCP/UART
do not pass the peer identity through the provider interface, so the application
checks the owner before `resource::protocol::process()`. A single Telemetry Task
orders the C++ calls, but does not replace this check.

Before the first RPC the application agrees the descriptor fingerprint
with the client once. The agreement of its own protocol may be used; there is no dependency
on the [Bind example](../examples/structured_protocol/README.md).
The fingerprint, the session ID and the TypeId are not added to every RPC request.

Within an admitted session `transactionId` is a nonzero `u32` that strictly
increases. The transition `UINT32_MAX → 1` in the same session is forbidden.
Before the IDs run out the application ends the session, deletes the old queued frames,
resets the mailbox and starts a new agreement. Skipping numbers is allowed.

The mailbox keeps `highWaterId`: the largest ID accepted in this session.
A timeout does not reset it. The current stored request is a separate fact:
a repeat of its ID is first checked as a possible duplicate, not rejected
at once by the strictly increasing ID rule.

A disconnect, a reboot or a Model replacement ends the session. The application stops
admitting the old peer, deletes its packets and calls `resetSession()` serialized.
It resets the state, the high-water mark and the result.
Receiving/Pending can be cancelled without a callback. Running is not interrupted:
the active call ends first, then the reset is performed. A new peer
does not inherit the old binding, bytes or ID. A cursor does not tell two sessions apart;
the transport integration must exclude the old frames.

A practical way is an external `connectionGeneration` in the metadata of every
queued packet beside the peer identity. The ingress binds the generation to the
specific connection while receiving the frame; the owner checks it **before**
`resource::protocol::process()`. After a disconnect a new connection gets a
new generation. Merely clearing the queue is not enough: an old ingress callback
may enqueue its frame later. Do not assign the current generation to an old
frame during dequeue. The generation is not a field of Resource or of the RPC wire and does not
change the cursor; the rule that it never repeats, the admission and the queues belong to the
application. The example shows a refusal of an old generation even for the same
peer identity and a reused transactionId.

<a id="3-формат-запиту-24-bytes"></a>

## 3. Request format: 24 bytes

The RPC bytes are passed as the `data[]` of ordinary Resource WRITEs. This is a separate
wire v1.0, independent of the Telemetry descriptor version. All integers are
explicit little-endian, without C++ padding and typed unaligned loads.
Each Resource `data[]` has at most 65535 bytes; a full RPC request
may be larger and be passed in many WRITEs.

| Offset | Bytes | Field | Rule |
| --- | --- | --- | --- |
| 0 | 4 | magic | ASCII `TRPC` |
| 4 | 2 | major | `1` |
| 6 | 2 | minor | `0` |
| 8 | 4 | transactionId | `1..UINT32_MAX` |
| 12 | 4 | endpointId | a packed `u32`: the group in the high 16 bits, the entry in the low 16 bits |
| 16 | 4 | payloadBytes | The number of bytes after this header |
| 20 | 1 | operation | The table below |
| 21 | 1 | flags | `0` |
| 22 | 2 | reserved | `0` |
| 24 | payloadBytes | payload | The current canonical Telemetry codec |

`requestBytes = 24 + payloadBytes` is computed with an overflow check,
must fit in a `u32` and in the request buffer. The first WRITE with cursor zero
contains the **whole 24-byte header**, and also an arbitrary initial payload
prefix. Splitting the header between WRITEs is not supported in v1.

| operation | Value | Payload | Encoded call | Maximum result payload |
| --- | --- | --- | --- | --- |
| FieldWrite | 1 | The Field value | `writeFieldEncoded` | 0 |
| Command | 2 | Void or one Request | `executeCommandEncoded` | 0 |
| Service | 3 | Void or one Request | `callServiceEncoded` | The Response wire size or 0 for Void |
| FieldRead | 4 | Empty; `payloadBytes == 0` | `readFieldEncoded` | The Field wire size |

The first three codes have an order familiar from Exchange, but this is a **different wire
contract**: Exchange gets no mailbox deduplication and keeps its own rules for
request IDs. The actual payload bytes and the endpoint statuses are not redefined.
A Request struct is not replaced by a set of scalar arguments.

An unknown magic/version/operation, nonzero flags/reserved, ID zero, an incorrect
length or a nonempty FieldRead payload are rejected with Resource `InvalidData`.
An attempt to declare a request larger than the supplied storage returns
`BufferTooSmall`; increasing only the size of one transport fragment does not
fix this. The fragment is not accepted and the old result is not removed.

<a id="4-cursors-і-підтвердження-write"></a>

## 4. Cursors and WRITE acknowledgement

The Resource cursor keeps the type `u64` and stays opaque to the generic core.
For this provider v1 defines:

```text
cursor(tx, offset) = (u64(tx) << 32) | u32(offset)
```

Cursor zero starts a new transfer. For WRITE the `offset` is counted from the
start of the **whole RPC request, including the 24-byte header**. The header is only
in the first fragment; a continuation passes the following request bytes.

The mailbox has `receivedBytes`: the length of the contiguous prefix already stored.
A new fragment starts exactly at `receivedBytes`. Jumping ahead,
mixing IDs and a partial overlap with simultaneous adding of new bytes
are not allowed. Each fragment is accepted entirely or not accepted.
The sum of the offset and the input length is checked before narrowing/copying;
an overflow or going beyond requestBytes returns `InvalidData`.

For any successful WRITE, a duplicate included:

```text
consumed = input.size()
next     = cursor(tx, fragmentOffset + input.size())
complete = accepted final=true
```

For a duplicate `next` marks the end of **the repeated fragment itself**, not the
current total `receivedBytes`. An old ACK can be reproduced without
keeping the history of all packet boundaries. `complete=true` means that the request is
sealed for execution; it is not a confirmation that the callback finished.
Nor does it guarantee future execution: a disconnect/resetSession in
Pending may discard the request before dispatch. The absence of a result after
a break does not let the client determine whether the callback already ran. Repeating a
non-idempotent operation in a new session may repeat its application effect;
such an outcome must be established by the application's own means, not by assuming success
or the absence of execution from an ACK or a timeout.

All provider errors keep the input cursor, return `consumed=0`,
`complete=false` and do not change the state, buffers, result or high-water mark.
The Resource wrapper does not guarantee that an ACK is returned if the transport lost it.

<a id="новий-request-і-скасування-receiving"></a>

### A new request and cancelling Receiving

The first WRITE with cursor zero and an ID `> highWaterId` is allowed in Idle,
Receiving and Ready. In Receiving it cancels the previous receiving; in Ready
it frees the previous result. **First** the whole first fragment, the
header, the capacity and final are checked; only then are the bytes replaced and the ID raised.
A failed new WRITE does not destroy the previous request/result.

In Pending/Running a new ID returns Resource `InvalidData`, without acceptance.
The client polls the state and may repeat the new request after Ready. The ID of a rejected
attempt is not spent. An ID below the high-water mark, and also the ID of a cancelled or
expired request, returns `CursorExpired`.

Cursor zero with the **current** ID is checked as a duplicate of the first fragment.
It must not be rejected merely because this ID was already accepted.
A nonzero WRITE cursor with an unknown future ID returns `InvalidCursor`;
a new request starts only with cursor zero. For an ID <= highWaterId
that no longer has a stored request, `CursorExpired` is returned.
A nonzero cursor with zero high 32 bits returns `InvalidCursor`.

<a id="duplicate-і-final"></a>

### Duplicate and final

A duplicate range lies entirely within the stored prefix, and its bytes exactly
match. The full request buffer is kept in Pending/Running/Ready,
so that these comparisons remain possible after execution.

| Case | Decision |
| --- | --- |
| An accepted range, the same bytes, `final=false`, nonempty input | An ACK with `complete=false`; the state does not change |
| Any bytes in the accepted range differ | `InvalidData`; the stored request/result does not change |
| The range starts after receivedBytes or crosses its boundary | `InvalidCursor`; no new bytes are added |
| `final=true`, but the end of the range does not equal requestBytes | `InvalidData`; **this fragment is not accepted** |
| A new range completes the request exactly, `final=true` | Copy, seal, Pending, ACK `complete=true` |
| The whole request accepted with `final=false` | Stays Receiving until final or a timeout |
| Empty input, the cursor at requestBytes, `final=true`, the whole request already accepted | Seal in Receiving or a duplicate ACK in Pending/Running/Ready; `consumed=0`, `complete=true` |
| A fully stored range to the end of the request, `final=true` | Seal in Receiving or a duplicate ACK in Pending/Running/Ready |
| Empty input with `final=false` | `InvalidData`: an unfinished WRITE without progress is not supported |

`final` is an instruction to seal, not part of the request bytes. A change `false → true`
is allowed only for a range that ends exactly at requestBytes and passes the
remaining checks. An earlier nonempty `final=false` duplicate after the seal gives
`complete=false`, but does not return the mailbox to Receiving. An accepted final
is confirmed again in Pending, Running and Ready without repeated execution.

<a id="5-формат-стану-і-результату-32-byte-header"></a>

## 5. State and result format: 32-byte header

Resource READ returns an RPC record with the header below. The header is not
passed in parts; a READ with cursor zero needs an output of at least
32 bytes. Otherwise `BufferTooSmall` is returned without a state change.
This is the provider output: with the 12-byte outer Resource header the minimal
transport response buffer for such a READ is 44 bytes.

| Offset | Bytes | Field | Rule |
| --- | --- | --- | --- |
| 0 | 4 | magic | ASCII `TRPS` |
| 4 | 2 | major | `1` |
| 6 | 2 | minor | `0` |
| 8 | 4 | transactionId | The current ID; in Idle, highWaterId, initially 0 |
| 12 | 4 | endpointId | The current packed ID; 0 in Idle |
| 16 | 4 | payloadBytes | The actual result size in Ready; otherwise 0 |
| 20 | 1 | operation | The current operation; 0 in Idle |
| 21 | 1 | state | A value from the state table |
| 22 | 1 | dispatchStatus | Meaningful only in Ready; 0 before Ready |
| 23 | 1 | endpointStatus | Meaningful only in Ready with dispatch Ok; otherwise 0 |
| 24 | 4 | receivedBytes | The accepted request bytes with the header; 0 in Idle |
| 28 | 4 | requestBytes | The full expected request length; 0 in Idle |
| 32 | payloadBytes | payload | The canonical Field value or Service Response |

An Idle with a nonzero ID means a stored high-water mark after a timeout,
not a ready result. The state is checked **before** the status bytes. Before Ready a zero
in dispatchStatus does not mean a successful callback. All bytes are defined;
unused fields are zero, old buffer bytes are not passed.
"The current tx" in the cursor rules means the stored request in
Receiving/Pending/Running/Ready. In Idle highWaterId is only a tombstone:
for example, cursor(126, 32) after a timeout of tx=126 returns `CursorExpired`.

<a id="read-і-size"></a>

### READ and size

`size()`/STAT report the current logical size of the read record:

```text
Idle / Receiving / Pending / Running: 32
Ready:                               32 + payloadBytes
```

This is the current size, not the request capacity. It may change between separate
calls. The READ and the opaque cursor, not an earlier STAT, define the transfer.

| READ | Result |
| --- | --- |
| cursor zero, not Ready | A whole 32-byte status snapshot, `next=0`, `eof=true` |
| cursor zero, Ready | The header and as much of the result payload as fits; `next=cursor(tx, 32 + emittedPayload)`, EOF only when the whole record has been passed |
| cursor(tx, offset), Ready, `32 <= offset <= size()` | An immutable result continuation; the bytes from offset, next after them; offset==size gives an empty EOF |
| A nonempty remainder of the result and an empty output | `BufferTooSmall`, the cursor unchanged |
| A cursor of the current tx before Ready or offset<32 / offset>size | `InvalidCursor` |
| A cursor of a previous, cancelled or expired tx | `CursorExpired` |
| A cursor of an unknown future tx | `InvalidCursor` |

`eof=true` for Pending/Running ends **the reading of the status snapshot**, not the RPC.
For the next poll the client uses cursor zero again. The Ready record
and its bytes are unchanged until a new request is accepted or resetSession. Repeated
READs do not consume the result and do not call the callback. For a Ready with an empty
payload the first READ returns 32 bytes and EOF.

The WRITE and READ cursors have the same packing, but the offset refers to
different streams: the request and the response. The client does not carry next from a WRITE
into a READ; reading the result starts from zero.
Any READ error returns `written=0`, the unchanged input cursor and
`eof=false`; the output, the state and the stored bytes stay unchanged.
A nonzero READ cursor with zero high 32 bits is `InvalidCursor`.

<a id="статуси-encoded-виклику"></a>

### Statuses of the encoded call

`dispatchStatus` carries the current `telemetry::DispatchStatus`:

| Code | Name |
| --- | --- |
| 0 | Ok |
| 4 | NotFound |
| 5 | InvalidPayload |
| 6 | BufferTooSmall |
| 7 | WorkspaceTooSmall |
| 8 | InternalError |
| 9 | Unavailable |

When dispatch is not Ok, endpointStatus and payloadBytes are 0. When it is
Ok, endpointStatus is determined by the operation:

| Operation | endpointStatus codes |
| --- | --- |
| FieldRead | 0, no separate application status |
| FieldWrite | Applied=0, NotFound=1, ReadOnly=2, InvalidValue=3, Busy=4, Unavailable=5 |
| Command | Executed=0, Accepted=1, NotFound=2, Unavailable=3, ArgumentCountMismatch=4, InvalidValue=5, Busy=6, Failed=7 |
| Service | Ok=0, InvalidArgument=1, Unavailable=2, Busy=3, Failed=4 |

A payload exists only for a successful FieldRead or a Service with endpoint Ok.
A Command/FieldWrite and all refusals have payloadBytes=0. A code that no table here
has is a refusal as well, of a device made later; clients built before 1.8.0 called the reply malformed. A lookup NotFound and an
application NotFound remain different results. An application Busy is
a ready refusal of the endpoint in Ready, not a new Resource status.

**Ready means that the encoded call returned.** CommandResult::Accepted
means that the application put the work into its own queue. The mailbox is already Ready,
but the physical execution of that work is not tracked by it.

<a id="6-стани-і-переходи"></a>

## 6. States and transitions

| state | Code | Meaning |
| --- | --- | --- |
| Idle | 0 | No request; highWaterId may be nonzero |
| Receiving | 1 | A contiguous request is being received; the callback is not yet allowed |
| Pending | 2 | The exact length is accepted and final is confirmed |
| Running | 3 | One synchronous encoded call is executing |
| Ready | 4 | The result or the refusal of the encoded call is stored |

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Receiving: valid new WRITE, final=false
    Idle --> Pending: complete new WRITE, final=true
    Receiving --> Receiving: new bytes or identical retry
    Receiving --> Pending: exact final, including empty final
    Receiving --> Idle: 10000 ms without new bytes
    Pending --> Running: process(nowMs)
    Running --> Ready: encoded call returns
    Ready --> Receiving: valid newer request, final=false
    Ready --> Pending: valid newer complete request
    Ready --> Ready: READ or identical retry
```

| Current state | Event | Next state / action |
| --- | --- | --- |
| Idle/Receiving/Ready | A newer first WRITE accepted | Receiving or Pending depending on final; a new highWaterId |
| Receiving | A new contiguous fragment without final | Receiving; receivedBytes increased |
| Receiving | A correct exact final | Pending; the last ACK does not wait for the callback |
| Receiving | An incorrect or early final | The state and bytes unchanged; an error ACK |
| Receiving | Timeout | Idle; highWaterId kept, the request bytes are no longer available |
| Pending | process | Running; exactly one encoded dispatch attempt |
| Running | The encoded call returned | Ready even for a dispatch/application refusal |
| Pending/Running/Ready | A correct duplicate | The state/result unchanged; an ACK, the callback is not repeated |
| Pending/Running | A newer first WRITE | A refusal; the current request is not cancelled |
| Any | READ | The state unchanged; the status/result or a cursor error |
| Any | An incorrect WRITE | The state, bytes and highWaterId unchanged |
| Not Running | resetSession | Idle, highWaterId=0, the request/result deleted |
| Running | resetSession | A no-op; the owner calls reset after the active callback returns |

Separate explicit Failed/Cancelled states are not introduced. A failed encoded call
ends in Ready with its status. A timeout cancels only Receiving.
Pending/Ready have no hidden timer that would run the callback again
or silently delete an unread result.

<a id="7-час-ack-і-виконання"></a>

## 7. Time, ACK and execution

The provider interface (`resource::telemetry::v3`, the header
`<integration/telemetry/v3/RpcMailbox.hpp>`):

```cpp
RpcMailbox(const telemetry::ModelView& model, telemetry::Workspace& workspace,
           resource::Output requestStorage, resource::Output resultStorage) noexcept;
RpcState state() const noexcept;
resource::FileSize size() const noexcept;
resource::ReadResult read(resource::Cursor, resource::Output) const noexcept;
resource::WriteResult write(resource::Cursor, resource::Input, bool final) noexcept;
void process(std::uint32_t nowMs) noexcept;
void resetSession() noexcept;
```

`RpcState` has the values Idle/Receiving/Pending/Running/Ready from the table above.
The ModelView and the Workspace are passed as named stable lvalues; a temporary
or a hidden conversion does not give them a long lifetime. The mailbox
borrows these objects, the tables, the binding targets and the buffers. Keep them at
stable addresses throughout all operations.

`process(nowMs)` receives the application clock in milliseconds. The clock type is u32
with a natural modulo wrap. The application passes a consecutive time without arbitrary
jumps back and calls process periodically; the gap between calls must be
less than 2^31 ms. The timeout is checked by an unsigned difference:

```text
u32(nowMs - lastProgressMs) >= 10000
```

`write()` does not touch the HAL or the system clock. Before every packet
the owner updates the time through process; the accepted **new** bytes use this
last time. A duplicate, a READ, a rejected WRITE and an empty final do not extend the
Receiving timer. If there was a long delay between the time update and the WRITE,
a callback execution in particular, the owner first passes a fresh nowMs.

The owner first forms and hands the transport the ACK of the last WRITE, and only
at the next step calls process for Pending. The provider `write()` never
calls a Field/Command/Service. An ACK does not require waiting for the client to actually
receive it; the loss of an ACK is covered by repeating the WRITE.

process first checks the Receiving timeout; for Pending it moves to
Running **before** the encoded dispatch, publishes Ready after the return and does not run
more than one request per call. There is no automatic retry on any
refusal, even when the previous callback may have had an application effect.

A synchronous callback occupies the owner until it returns. An ordinary single-threaded
loop cannot at the same time answer a network poll of Running. The format of such a
status is defined, but it does not promise parallel processing or a bounded
response time. A serialized nested read or a duplicate write in Running may
only read the fixed state/request; a new execution, a recursive process and
`resetSession()` in Running are no-ops and do not defer the reset automatically; the owner
repeats it after the callback returns. Destroying the mailbox under an active
callback is forbidden. A call from another task needs external
synchronization; the provider does not add it.

<a id="8-buffers-і-preflight"></a>

## 8. Buffers and preflight

The application supplies a fixed-capacity request buffer, a result-payload buffer and a
Workspace. The provider borrows them for its whole lifetime. The request buffer holds
the 24-byte header and the whole native request. The result buffer holds only the
payload; the 32-byte response header is formed from the mailbox metadata.

The request buffer must have a capacity of at least 24 and at most UINT32_MAX bytes.
The result payload capacity does not exceed UINT32_MAX-32, so that the logical read size
also stays a u32. A violation of these capacity bounds is a construction error:
a constexpr construction does not compile, a runtime construction terminates
execution. Both buffers, the Workspace and the mailbox metadata do not
overlap. The request bytes are kept until the next request is accepted
or a reset; they must not be used as result storage.
A timeout/reset drops the logical availability of the bytes, and does not clear large
buffers with zeros. Old bytes do not enter any available status/result.

The Resource input/output spans are valid only during read/write. A WRITE copies the
bytes into the request buffer before returning; references to the DMA/RX packet are not
kept. The full output span of a READ must be disjoint from the stored
request/result, the metadata, the Workspace and the borrowed application objects.
The application passes correct spans and ensures these lifetime/alias conditions.
The transport request/reply may overlap each other under the current Resource
contract, but their storage does not overlap the request/result buffers, the Workspace
or the mailbox metadata. This also excludes aliasing the input of a new WRITE with the place
the provider copies the accepted bytes into.

In process the existing checked Encoded API performs the lookup, the capability/length,
codec and scratch checks. A concrete endpoint must receive the full possible
response capacity **before** the callback, even if the application could
return a refusal without a payload. A request is not executed with a truncated result buffer.

The mailbox does not call internal raw thunks and does not create another system of codec
validation. The current order of encoded checks is kept: for example,
a read-only FieldWrite may return endpoint ReadOnly before the payload is checked.
Seal/Pending confirms the framing and the completeness of the bytes, not the validity of a
bool value, the existence of the endpoint or the success of the application. These refusals are available in Ready.

An invalid bool representation is rejected under the current codec contract; an unknown
but representable enum code is allowed. There are no new semantic limits.
Preflight refusals do not call the application callback. At the same time **not every**
non-Ok dispatch proves the absence of effects: a borrowed-output alias or
an incorrect callback status may be detected after the call.
Any such result is stored without a repeated dispatch.

<a id="9-приклади-і-точні-bytes"></a>

## 9. Examples and exact bytes

<a id="три-фрагменти-й-втрачений-ack"></a>

### Three fragments and a lost ACK

Let a Command tx=125, endpointId=0x00010002 have a Request wire size of 96.
The RPC request together with the header takes 120 bytes.

```text
WRITE cursor=0,                  data[0:40],   final=false
  -> next=0x0000007D00000028, consumed=40, complete=false
WRITE cursor=0x0000007D00000028, data[40:80],  final=false
  -> next=0x0000007D00000050, consumed=40, complete=false
WRITE cursor=0x0000007D00000050, data[80:120], final=true
  -> Pending(125), next=0x0000007D00000078, consumed=40, complete=true
     the ACK may be lost
process(nowMs)
  -> Running -> executeCommandEncoded -> Ready
RETRY cursor=0x0000007D00000050, the same data[80:120], final=true
  -> the same ACK; no second callback
READ cursor=0
  -> the 32-byte Ready header, tx=125, payloadBytes=0, eof=true
WRITE cursor=0, a new correct header tx=126, ...
  -> the previous result is released only after the new fragment is accepted
```

The 24-byte header of this request:

```text
54 52 50 43  01 00 00 00  7D 00 00 00  02 00 01 00
60 00 00 00  02 00 00 00
```

The 32-byte Ready header after CommandResult::Executed:

```text
54 52 50 53  01 00 00 00  7D 00 00 00  02 00 01 00
00 00 00 00  02 04 00 00  78 00 00 00  78 00 00 00
```

<a id="порожній-final-і-timeout"></a>

### Empty final and timeout

```text
WRITE tx=125, all request bytes, final=false
  -> Receiving, receivedBytes=requestBytes, complete=false
WRITE cursor=cursor(125, requestBytes), empty data, final=true
  -> Pending, consumed=0, next unchanged, complete=true
RETRY the same empty final in Pending/Running/Ready
  -> the same ACK; no repeated callback

Receiving(126), the last new bytes accepted at t=1000
process(11000)
  -> Idle, highWaterId=126
WRITE an old tx=126, even with cursor=0
  -> CursorExpired; Receiving is not restored
WRITE a correct new tx=127, cursor=0
  -> a new transaction
```

<a id="10-реалізація-і-критерії-перевірки"></a>

## 10. Implementation and verification criteria

The optional provider uses caller-owned buffers and the current four compiled
Model operations. The generic Resource core, the encoded endpoint ABI, the descriptor
and the Values wire contracts stay separate. The compilable
[host example](../examples/rpc_mailbox/README.md) contains a file table,
a bounded queue with peer/generation metadata, a clock, ACK-before-process,
a disconnect reset and client-side Resource builders/parsers. The client matches
tx, endpoint and operation and checks Ready before the status bytes.

The table below defines the required coverage, and does not claim that all
toolchain gates pass. The current commands and the results obtained belong to the
[test index](../tests/README.md). Host execution, Clang ASan/UBSan,
the retained-null-check configuration, ARM O2/Os/Og compile/codegen/stack/no-heap
and the unchanged old goldens are checked separately. Hardware qualification
needs separate evidence; this document adds no MCU receipt or new
CI result.

The mandatory scenarios for tests:

| Group | What must be proved |
| --- | --- |
| Wire | Both exact headers above, explicit LE, versions/flags, integer overflow, a split first header rejected |
| Fragmentation | A header-only first chunk, arbitrary following split points, an RPC request >65535 bytes through several WRITEs with data[]<=65535, no partial acceptance |
| final | An early final adds no bytes; a full false stays Receiving; an empty final seal and its repeat are safe |
| Duplicate | The first/middle/last WRITE and an empty final are repeated in all permitted states; changed bytes are rejected; the ACK next refers to the range itself |
| Timeout/ID | Exactly 10000 ms, clock wrap, duplicates do not extend the timer; a tombstone ID does not come alive; ID zero/wrap rejected |
| State | Replacing Receiving/Ready with a newer ID; a failed first fragment does not delete the result; Pending/Running are not cancelled by a new WRITE |
| READ | A Pending snapshot EOF; the transition to Ready; whole headers, a partial payload, repeated reading, an old cursor, size/EOF consistent |
| Model | FieldRead/Write, a Void/Request Command, a Void/Response Service, an unknown ID, read-only, an invalid bool, empty slots, an application Busy/Accepted |
| Storage | Request/result/scratch capacity and alignment, guard bytes, no heap and no unneeded large stack copies |
| Session | Rejecting a foreign peer and an old connectionGeneration, a disconnect before dispatch, a disconnect after the callback, old frames before a reused ID |

There is no guarantee of exactly-once after a reboot or resetSession, of several peers in
one mailbox, of interrupting a Running callback, of an automatic retry, of deduplicating the
history of all completed transactions, of a result Release or of an additional RPC CRC.
UART framing has its own CRC; COBS by itself is framing. For TCP the application
provides the packet boundaries over the stream. The limits of integrity and delivery
stay with the chosen transport.

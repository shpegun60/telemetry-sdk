# Typed RpcClient v1

[Documentation](README.md) · [Mailbox wire](RpcMailboxV1.md) ·
[Server sessions](RpcSessionsV1.md) · [Client example](../examples/rpc_client/README.md)

<a id="призначення-та-межа-модулів"></a>

## Purpose and module boundary

`telemetry::client::rpc::RpcClient` executes one outgoing RPC at a time.
It encodes a typed Request, forms the Resource WRITE/READ, checks the ACK,
polls the state, assembles the response and decodes it through the existing Telemetry Codec.
The application passes complete packets, the time and the confirmation of transmission.

This is a separate addition to the existing `RpcMailbox`. The request stays a 24-byte
TRPC header + canonical payload, the response a 32-byte TRPS header + payload.
Resource v1, the endpoint ABI, descriptor v3 and the server state machine do not change.
The client has no threads, sockets, HAL, RTOS, dynamic queues or heap.

The implementation baseline of this extension is
`f615775bf3dd4c7c4e12ac047e60b111e52ce0dd`. The initial audit checked
`Client.hpp`, `RpcWire.hpp`, `RpcMailbox`, the Codec/Workspace and the statuses before
the public API was chosen. The agreed split: typed wrappers in the header, one
non-template packet/state machine in the `.cpp`, a separate header-only session pool.

<a id="підключення"></a>

## Connecting

```cpp
#include <client/rpc/RpcClient.hpp>
namespace rpc = resource::telemetry::v3;
```

The client depends on the Codec and the status types, but does not need a local Model,
a Model Adapter or an RpcMailbox. Use the separate CMake component `rpc_client`;
the exact runnable setup is given in the [example](../examples/rpc_client/README.md).
Do not add `RpcMailbox.cpp` to a client-only firmware.

The `rpc_client` component pulls in the header-only Codec and compiles only
`lib/client/rpc/RpcClient.cpp`. The generic `Protocol.cpp` is needed
separately for the server `resource::protocol::process()`.
The RPC client and its endpoint/status types are defined in
`telemetry::client::rpc`. Include `<client/rpc/RpcClient.hpp>`.

`beginEncoded(operation, id, payload, responseBytes)` copies an already checked
canonical payload into the request buffer. This raw entry point trusts the admission
and the type mapping; the result is available through `resultBytes()`, and
`decodeResult<T>()` refuses because there is no typed identity. The typed `begin*`
methods keep the current behaviour. A bounded FIFO over the engine is provided by
[DeviceClient](client/AsyncClient.md).

<a id="власність-і-память"></a>

## Ownership and memory

The application supplies three stable, non-overlapping byte buffers whose backing storage
outlives the `RpcClient` itself. The table below describes keeping their contents unchanged,
not the moment when the backing memory may be freed:

| Buffer | Contents | Bytes unchanged |
| --- | --- | --- |
| request storage | The whole TRPC header and the encoded Request | Until completion, a reset or the loss of the session |
| result storage | The response payload without the 32-byte TRPS header | Until the next successful begin/reset |
| packet storage | One complete outgoing Resource request | Until the corresponding reply is handled/reset |

The `RpcClient` itself is neither copied nor moved. References/spans to its
state and bytes are borrowed. The buffers are not used for other work while the client
owns them under this contract. An RX packet may be short-lived: the needed
result bytes are copied during `onReply()`, a pointer to the RX is not kept.
An RX reply also overlaps none of the three client buffers. For this API
the outgoing packet and the incoming reply have separate storage even when the generic
Resource operation allows in-place use of a buffer.

The request capacity is at least 24 and at most `UINT32_MAX` bytes, the packet at
least 40 bytes, the result at most `UINT32_MAX - 32`. A wrong composition of
buffers or options violates the constructor contract and calls abort;
it is not a deferred status from `begin*()`.

The Request is encoded once in `begin*()`. Changing the application's Request afterwards
does not change the repeated packets. Large Requests/Responses are not copied into hidden
local objects. A full Request may exceed 65,535 bytes; each
Resource WRITE payload is limited to 65,535 and to the capacity of the packet buffer.

The first WRITE contains at least the whole 24-byte RPC header. The first READ reply
needs at least the 12-byte Resource header + the 32-byte RPC snapshot. The capacity of the
server-side reply packet is provided by the application; it is not the client's result storage.

<a id="типізовані-endpoint-bindings"></a>

## Typed endpoint bindings

```cpp
struct Add { std::uint32_t value; };
struct Report { std::uint32_t total; };

constexpr ::telemetry::client::rpc::ServiceEndpoint<Add, Report> add{0, ::telemetry::client::rpc::trustedRpcMapping};
constexpr ::telemetry::client::rpc::CommandEndpoint<> stop{0, ::telemetry::client::rpc::trustedRpcMapping};
constexpr ::telemetry::client::rpc::FieldEndpoint<float> voltage{0, ::telemetry::client::rpc::trustedRpcMapping};
```

The packed endpoint ID is a `u32`. The same numeric ID in different families has
a different meaning: the operation decides Field/Command/Service. `trustedRpcMapping`
is an explicit assertion by the application about the types of this remote endpoint. It is not an
automatic descriptor parser and not a check of the peer's identity or rights.

Two separate proofs are needed:

1. The client remembers the exact local Response type. A different `T` in decode
   is rejected even for the same `wireSize`.
2. The application establishes the correspondence of the remote ID and the types through a shared
   contract and a one-time agreement of the descriptor fingerprint in the session.

A `float` and a `u32`, and also two different structs of the same length, are not interchangeable.
RTTI is not used. A runtime descriptor validation may be added by the
application before creating a trusted binding; there is no new descriptor parser in v1.
The fingerprint, TypeId, generation or correlation ID are not added to the RPC packets.

## Public API

| Method | Purpose |
| --- | --- |
| `RpcClient(index, request, result, packet, options)` | Borrow the storage and fix the mailbox FileIndex |
| `startSession(generation, lastTransactionId=0)` | Start an admitted session after the schema agreement |
| `beginReadField(FieldEndpoint<T>)` | Request a native `T` |
| `beginWriteField(FieldEndpoint<T>, const T&)` | Encode a Field value |
| `beginCommand(CommandEndpoint<Q>, const Q&)` | A Command with one Request |
| `beginCommand(CommandEndpoint<void>)` | A Command without a Request |
| `beginService(ServiceEndpoint<Q,R>, const Q&)` | A Service Request/Response |
| `beginService(ServiceEndpoint<void,R>)` | A Service without a Request |
| `process(nowMs)` | Service the deadlines and the poll interval |
| `nextPacket()` | Borrow the next Resource packet and the local pairing metadata |
| `onSendAccepted(generation, requestId)` | Confirm the complete handoff of the packet to the transport |
| `onReply(bytes, generation, requestId)` | Check the corresponding complete reply |
| `loseSession(generation)` | Record the loss of the current session |
| `reset()` | Explicitly end the local work; does not reset the remote mailbox |
| `state()/status()/diagnostic()` | Read the lifecycle and the independent statuses |
| `active()/completed()` | Check the local stage |
| `resultBytes()` | Borrow the bytes of a valid completed payload |
| `decodeResult(T&)` | Decode into an already live caller-owned object |
| `decodeResult(Workspace::Lease<T>&, T*&)` | Construct the object in a caller-owned Workspace |

A `void` Request/Response has no object and takes zero wire bytes. A Field value
cannot be void. The supported types are defined by the same
[Codec](user/CodecAndWorkspace.md) as the local encoded endpoints.
A Command Request and a Service Request/Response are a struct or void, according to
the current native factories. A Field allows a scalar, an enum, an array and a struct.
An unknown representable enum code is kept according to the current codec contract;
an incorrect bool representation is rejected.

A failed local `begin*()` returns the reason and does not release the previous
completed result/diagnostic. A successful begin starts a new transaction.
`lastTransactionId` is meant for an explicitly known high-water mark, not for a
hidden replay after a reconnect.

## Transport event loop

The application calls `process(nowMs)` before `begin*()`, before events and
periodically without packets. The overall deadline starts in begin from the last
passed tick, the ACK deadline after the complete transport handoff.
The time is modulo-u32 milliseconds; the deadlines have a bounded interval.

1. Take `nextPacket()`. `bytes` is a borrowed unchanged complete Resource request.
2. Try to hand the whole packet to your transport/framing.
3. If the transport accepted the complete packet, report `onSendAccepted()` with the
   generation/requestId of this packet. Only then does the ACK timeout start.
4. Deliver the corresponding complete reply through `onReply()` with the same local
   metadata. Before that discard the old connection generation.
5. After the transition to `completed()` read the statuses and decode the response.

Handing over to the transport does not prove acceptance by the server. Under backpressure the packet
stays ready; do not report accepted for a partly written TCP
stream or an untaken DMA queue. If the transport borrows the outgoing bytes,
the application must finish using them before the client reuses them
in any way; if needed the transport copies the packet into its own bounded TX queue.

A Resource reply contains no request ID. The generation/requestId in this API is
local external metadata that the application ties to the exchange, not new
wire fields. On one logical channel without an outer correlation only
one unfinished Resource exchange is allowed. Several RpcClients on one TCP need
serialization or an external demultiplexing. A retry may produce several
replies: the application keeps the correct pairing and discards extra/old replies.

<a id="стани-повтори-та-результати"></a>

## States, retries and results

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> WriteReady: successful begin
    WriteReady --> WaitingWrite: complete handoff
    WaitingWrite --> WriteReady: exact packet retry
    WaitingWrite --> WriteReady: next fragment
    WaitingWrite --> ReadReady: final ACK
    Polling --> ReadReady: poll deadline
    ReadReady --> WaitingRead: complete handoff
    WaitingRead --> ReadReady: continuation or retry
    WaitingRead --> Polling: Pending or Running
    WaitingRead --> Completed: complete validated Ready
    WaitingWrite --> Failed: known failure
    WaitingRead --> OutcomeUnknown: completion cannot be established
```

A WRITE retry keeps the bytes, the transaction ID, the cursor, final and the fragment bounds.
The ACK is checked for the exact `consumed`, `next`, `complete`, not only the status.
A READ starts from cursor zero, independent of the WRITE cursor. Pending/Running
with EOF mean the end of the status snapshot; for a new poll the cursor is zero again.
The Ready payload is assembled by the continuation cursor and checked before decode.

The transaction ID, the local generation and the request ticket are `u32`, without wrap.
Exhaustion returns an explicit refusal; there is no silent reuse of an ID.
The transport must exclude the old events before a new session is opened.
A successful `startSession()` with a new, strictly larger generation starts a new
sequence of request tickets; an ordinary `reset()` and `begin*()` do not reset it.
A generation already equal to `UINT32_MAX` cannot be used again in this
object. A new connection context must not accept events of the old session.

| `RpcClientOptions` | Default | Meaning |
| --- | --- | --- |
| `ackTimeoutMs` | 1000 | Waiting for a reply after the complete handoff |
| `transactionTimeoutMs` | 30000 | The total duration of the RPC, polling included |
| `pollIntervalMs` | 10 | The interval of a new status READ |
| `maxRetries` | 3 | The number of retries of one Resource exchange |

The time intervals are bounded by the modulo-u32 rules: less than `2^31` ms.
The ACK and transaction timeouts are nonzero; a poll interval of 0 is allowed.
`maxRetries` cannot equal `UINT32_MAX`.
The application supplies a monotonic tick with the natural u32 wrap allowed.
The first Ready reply may contain only the RPC header: the cursor moves to 32,
and the payload continues with the next READ. An empty continuation without advancing
the cursor is rejected.

After a possible acceptance of the final WRITE a timeout/disconnect does not prove whether the
callback ran. `OutcomeUnknown` keeps the cause; it is not an application
`Failed`. In a new session there is no automatic replay. Before a final that may have
reached the server, known local refusals without an application effect are possible.

<a id="шари-статусів"></a>

## Status layers

| Layer | Where to read | What it means |
| --- | --- | --- |
| Client lifecycle | `status`, `cause` | Busy, timeout, malformed reply, session loss, uncertain outcome |
| Resource/provider | `resourceStatus` | File access, cursor and capacity |
| Encoded dispatch | `dispatch` | Endpoint lookup, payload, Workspace, unavailable binding |
| Application | `operation` + `endpointStatus` | WriteResult, CommandResult or ServiceStatus |
| Decode | `RpcClientDecodeResult`, `codec` | The exact native type and the canonical representation |

The client `Completed` means a valid completed RPC record, an
application refusal included. Zero status bytes before Ready are not a successful result.
`CommandResult::Accepted` means the application put the work into a queue;
its physical completion is not established by this protocol.

<a id="великі-результати"></a>

## Large results

`decodeResult(T&)` checks the whole payload before the first assignment. With a
malformed representation the output stays unchanged. The output/Workspace
do not overlap the client storage. The Lease follows the existing LIFO lifetime
contract; the client and the lease do not own the backing memory.
A pointer variable passed as `T*&` is also not placed in the client storage;
it must be separate from the Workspace where `T` is constructed.

A `reset()` during an active RPC ends it as Cancelled or OutcomeUnknown
with the cause Cancelled. The next explicit reset of a completed state clears the evidence;
a successful begin may also replace the previous result/diagnostic. A failed begin
does not do this. A decode error leaves Completed and the payload available for
a repeated decode into a correct output.

A convenient owning `result<T>()` is not introduced in the initial minimal API:
`decodeResult` works equally for scalars and large DTOs without implicit copies.
The usage is shown in the [compiled example](../examples/rpc_client/main.cpp).

## Qualification

The supported checks and the actual counts are given in the
[client suite](../tests/structured/rpc_client/README.md). The old
[Mailbox suite](../tests/structured/rpc/README.md) remains a separate regression
gate. Host execution, ASan/UBSan and ARM compile/link/stack are different kinds of evidence.
The new client/session slice adds no hardware measurements and does not change the old receipts.

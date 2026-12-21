<a id="rpcsessionpool-v1-незалежні-серверні-сеанси"></a>

# RpcSessionPool v1: independent server sessions

[Documentation](README.md) · [Client](RpcClientV1.md) · [Mailbox](RpcMailboxV1.md) ·
[N-sessions example](../examples/rpc_multi_session/README.md)

<a id="архітектура"></a>

## Architecture

`RpcMailbox` remains the state of one incoming RPC session. The optional
`RpcSessionPool<N>` manages the ownership of N already constructed mailboxes.
The pool creates no Model, buffers, network, tasks or mutex. One owner handles the packets
and the `process()` calls in sequence; the application owns admission,
framing, queues, the connection generation and the synchronization of its data.

```mermaid
flowchart TB
    A[RpcClient A] --> TA[Transport connection A]
    B[RpcClient B] --> TB[Transport connection B]
    C[RpcClient C] --> TC[Transport channel C]
    TA --> Q[Application: admitted identity + ingress generation]
    TB --> Q
    TC --> Q
    Q --> Queue[Bounded complete-packet queue]
    Queue --> Owner[One Telemetry owner]
    Owner --> Pool[RpcSessionPool N]
    Pool --> S0[Slot 0: own Mailbox + request/result]
    Pool --> S1[Slot 1: own Mailbox + request/result]
    Pool --> S2[Slot 2: own Mailbox + request/result]
    S0 --> M[Shared Model and serialized Workspace]
    S1 --> M
    S2 --> M
    M --> Endpoints[Field / Command / Service]
    Owner --> Ack[Send final WRITE ACK]
    Ack --> Gate[Confirm exact local reply ticket]
    Gate --> Pool
```

The RpcClient owns the outgoing transaction, the RpcMailbox the incoming transaction,
the Pool the server-side ownership of a slot. None of these entities is a transport.
All three work with the current Resource v1 and RPC v1.0 bytes.

<a id="статичні-bindings"></a>

## Static bindings

```cpp
#include <integration/telemetry/v3/RpcSessionPool.hpp>
namespace rpc = resource::telemetry::v3;

// mailboxA/B, their buffers and filesA/B are created beforehand.
std::array bindings{
    rpc::RpcSessionBinding{mailboxA, filesA.view(), 0},
    rpc::RpcSessionBinding{mailboxB, filesB.view(), 0},
};
rpc::RpcSessionPool<2> sessions{bindings};
```

The pool copies only the bounded metadata of the bindings; the mailboxes are neither copied nor
moved. They, the ModelView, the file tables, the providers, the names,
the request/result storage and the Workspace live at stable addresses longer
than the pool/calls. The pool itself is also non-copyable/non-movable.

Every binding contains a mailbox, a FileSystemView and the FileIndex of the RPC file.
`files[rpcFile]` must refer to **exactly this mailbox**. This is a precondition of the
application: the private erased provider pointers are not exposed for inspection.
The constructor checks the availability of the index, the read/write capabilities and
the absence of a mailbox registered twice, without calling the providers' `size()`.
It rejects a Running mailbox and calls `resetSession()` for every binding:
the Ready/Pending/result/high-water of the previous owner are not kept. From then on
these mailboxes are managed only by this pool; concurrent direct access is not allowed.

Each session may have the same path `/telemetry/rpc.bin` and FileIndex 0,
but a separate provider. Shared read-only Descriptor/Values/custom files may
be present in all file tables. The FileSystem does not become a global mutable registry.
The pool allows different ModelViews for different mailboxes; a shared Model is not a requirement.

## Public API

| API | Purpose |
| --- | --- |
| `RpcSessionBinding(mailbox, files, rpcFile=0)` | Tie a stable provider and a file table |
| `RpcSessionPool<N>(bindings)` | Copy the N bindings, without copying the mailboxes |
| `acquire(RpcConnectionKey)` | Return `{status, session}`: Ok/Existing/NoCapacity/Reentrant |
| `valid(handle)` | Check the owner, slot, generation and the connection key |
| `handle(handle, request, response)` | Handle a complete Resource packet |
| `replyAccepted(handle, ticket)` | Open the dispatch gate of a specific final ACK |
| `process(nowMs, maxCallbacks=1)` | Update the tick and run a bounded dispatch |
| `release(handle)` | Invalidate the handle at once, finish or defer the reset |

`RpcSessionHandleResult` holds the pool status, a separate Resource reply and a ticket.
`RpcSessionProcessResult` returns the status, `visited` and `dispatched`.
Do not substitute the pool status for the Resource status: a successful access to a slot does not yet
mean a successful file operation or application callback.

<a id="admission-handle-та-generation"></a>

## Admission, the handle and the generation

The application first establishes a confirmed connection context and agrees the schema
once. Only then does it call `acquire(connectionKey)`. The key distinguishes the
peer, the connection generation and the channel; this is local metadata from the ingress, not an arbitrary
field of the network payload.

A handle is tied to a specific pool, slot and the generation of this use.
After a release it no longer passes valid/handle/ACK even when the slot is given
to a new peer. The slot generation and the reply ticket do not wrap: a slot exhausts
its reuse, instead of allowing ABA. The pool's owner does not allow using handles after
the pool itself or its backing resources are destroyed.

A repeated acquire of a current connection key does not create a second hidden mailbox.
Several parallel channels of one peer get different channel keys. The pool
works with already admitted keys, not with an unbounded history of all peers: a repeated
admission of an old connection key after a disconnect is forbidden by the application.

If all N slots are busy/Closing/exhausted, a new client gets a clear
refusal. Ready and Running sessions are not evicted automatically.

<a id="приймання-пакета-й-ack-до-callback"></a>

## Receiving a packet and the ACK before the callback

1. The ingress ties the packet to the connection generation while receiving.
2. The owner checks the handle and passes the complete Resource packet to `handle()`.
3. The method calls the current Resource Protocol through the slot-specific FileSystem.
   It does not run the Pending callback.
4. For an accepted final WRITE the ACK returns a local reply ticket.
5. The application passes the whole ACK to the transport. Only after a confirmed
   complete transmission does it report `replyAccepted(handle, ticket)`.
6. The next `process(nowMs, budget)` may execute this Pending mailbox.

The ticket is tied to the owner/slot/generation and to a specific reply. The ACK of another
slot, of an old generation or of another Resource operation does not open the gate.
A failed/partial transmission of the ACK does not open the gate. Only a successful final WRITE
in Pending creates a nonzero ticket; a Ready replay does not need it.
A new Pending retry replaces the previous unconfirmed ticket. A READ and
a rejected WRITE keep it. A gate already opened by a previous accepted
ACK of the same transaction is not closed by the next retry.
An exhausted ticket counter gives Exhausted for a new final WRITE;
access to a ready result through READ remains possible.

`replyAccepted` means an agreed handoff point in your transport, not proof of
receipt by the client. This is exactly why the loss of an ACK is covered by an identical WRITE retry.
For UART DMA call the confirmation after the complete ACK has been transmitted, when your
order requires it; for TCP define what exactly an accepted reply means in the owner.
Do not confirm a reply before the transport has really accepted its bytes.

<a id="scheduling-і-reentry"></a>

## Scheduling and reentry

`process(nowMs, budget)` has a bounded round-robin pass. By default
one callback per call is allowed, at most N. The non-Pending mailboxes
get the current tick, so that the Receiving timeout works independently of
somebody else's Pending/Ready. A held Pending does not call `mailbox.process()` before the ACK gate.

`handle()` does not take the time. If `process()` ran a callback, before the next
ingress get a fresh tick and call `process(freshNow, 0)`, so that the time
spent inside the callback does not turn into a stale Receiving tick.

A long synchronous callback blocks the one owner until it returns. The pool provides no
preemption and is not an RTOS scheduler. A recursive process/handle/acquire
during a callback is rejected. A release of the current Running slot is allowed
as a deferred close; it is not a call of a second callback.

One shared Workspace is permitted only with a serialized dispatch. Any
native calls from other tasks, changes of the application state and the lifetime of a borrowed
`const T&` are synchronized by the application. For a borrowed output the referent is protected
until the encode finishes, not only until the getter returns.

## Release

The order of closing:

1. Forbid the ingress of the old connection.
2. Discard the old generation in the queued packets and in late ingress callbacks.
3. Call `release(handle)`, which invalidates the old handles/tickets at once.
4. If the mailbox is not Running, `resetSession()` clears the request/result/high-water.
5. If it is Running, the slot stays Closing; after the callback the reset is performed
   before any reuse.

The current `RpcMailbox::resetSession()` in Running stays a no-op. The pool does not
change this rule and does not give a Closing slot to a new client. A Pending can be
cancelled before the callback. After a break the client may have `OutcomeUnknown`:
a release does not prove that the previously transmitted action did not run.

<a id="память-n4"></a>

## Memory: N=4

For example, the application chose a request capacity of 1,048 bytes, a result payload
capacity of 4,096 bytes, a shared Workspace of 4,112 bytes and two packet buffers
of 256 bytes. Then the byte buffers alone take:

```text
4 * (1048 + 4096) + 4112 + 2 * 256 = 25 200 bytes
```

`4 * sizeof(RpcMailbox)`, `sizeof(RpcSessionPool<4>)`, the file tables, the Model/views and the
transport queue are added separately. These `sizeof` values depend on the
ABI/toolchain; do not replace them with universal numbers. The request budget
includes the 24-byte TRPC header, the result capacity does not include the 32-byte wire header.
N=4 is an example, not a limit of the library.

An offline Cortex-M7 compile/objdump on CubeIDE GCC 14.3.1 for the current
implementation showed `sizeof(RpcMailbox)=56`, `sizeof(RpcSessionBinding)=16`,
`sizeof(RpcSessionPool<1>)=52`, `<2>=96`, `<4>=184` bytes. These are the sizes of the objects
on this ABI, without the request/result storage and without a time measurement on a board.

<a id="qualification-та-інтеграція"></a>

## Qualification and integration

The [session suite](../tests/structured/rpc_sessions/README.md) checks N=1/2/4,
a simultaneous tx=1, isolated results, generations, ticket ordering, Closing,
reentry and a shared serialized Workspace. The [runnable example](../examples/rpc_multi_session/main.cpp)
passes real Resource bytes and shows both independent connections and
an external multiplexing. A host fake transport is not a measurement of UART DMA/TCP.

All hardware tests of the new component are a separate later piece of evidence. This slice
does not reflash a board, does not change the old receipts and does not promise exactly-once
after a reboot/reconnect. The details of the underlying packet protocol are in
[Resource protocol](../lib/resource/protocol/README.md).

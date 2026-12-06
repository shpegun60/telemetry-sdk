# Using only what you need

[API Map](APIOverview.md) · [Codec and Workspace](CodecAndWorkspace.md) ·
[Services](Services.md) · [the example](../../examples/user_guide/YourOwnParts.cpp)

The SDK does not ask to own the device. Each part works without the others,
beside code the application writes by hand: take the codec for one frame, a
Service for one hand-made endpoint, telemetry for the settings and nothing
for the fast stream, and keep the transport you already have.
[YourOwnParts.cpp](../../examples/user_guide/YourOwnParts.cpp) shows the four
below in one program; the documentation checks build and run it.

## The codec alone

`telemetry::encode(value, bytes)` writes a struct's canonical bytes into any
buffer and `telemetry::decode(bytes, value)` reads them back
([Codec and Workspace](CodecAndWorkspace.md)). The frame around them, the
socket and the timing stay the application's: a WebSocket message from a
Mongoose handler, a UDP datagram, a CAN frame. `<telemetry/codec/Codec.hpp>`
needs no Model, no catalog and no compiled source.

```cpp
frame.bytes[0..3] = tag and length;                         // yours
telemetry::encode(phase, std::span{frame.bytes}.subspan(4)); // the SDK's
```

## A Service as an endpoint of your own

A Service returns whatever the application assembles at the moment it is
called - a summary across phases, a snapshot of several subsystems, a
computed diagnostic. It is the hand-written endpoint with the SDK's types,
descriptor and clients around it; nothing about it has to mirror a Field.

```cpp
Summary summary() noexcept { /* anything the application likes */ }
ts::service<&summary>("Summary")
```

## Settings through telemetry, a fast stream by hand

Telemetry fits what a person reads and changes: settings, state,
diagnostics, commands. A stream of samples at a kilohertz is the
application's: it fills its own packets - with the codec if it wants the same
bytes - and sends them on its own schedule, while the settings that start and
pace it are a Field a client edits, checked before they are applied
([Fields bound to variables](FieldsBoundToVariables.md)).

## Your own transport

A request handler the application already has - an HTTP route, a WebSocket
message, a vendor protocol's register read - asks the encoded dispatch for a
Field's bytes by its ID, `model.view().fields.readEncoded(id, reply,
workspace)`, and sends them however it sends things. The SDK's own framing
(COBS, the TCP profile) is one way to carry requests, not a requirement
([Transport and resources](TransportAndResources.md)).

What none of this needs: a thread, a heap, a global object, or the SDK's
transport. What it keeps: one description of the values, so that every client
that reads the descriptor understands the parts the application chose to
expose.

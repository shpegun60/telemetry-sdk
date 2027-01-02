# A page that watches a device

One WebSocket, and on it all a page needs: the device's description, its values, and the values that the device sends by itself. The page
says what it wants by path, members and elements too, and does not ask how they come:

```js
const device = await connect(`ws://${location.host}/`);
device.watch(['grid/Ua', 'drive/Motor.Speed', 'scope/Samples[1023]'], 100, values => show(values));
```

| The device offers | The values come |
| --- | --- |
| a list, as since SDK 1.8.0 | by themselves, many in one message |
| ids, as one built before | by themselves, if they are whole Fields; else each is asked for |
| nothing of it | each is asked for |

## Try it

The device runs on this computer, behind a small web server on Qt Network. It needs the SDK installed with `device_server` and
`resource_adapter`, and Qt:

```sh
cmake -S examples/web_watch -B build/web-watch -DCMAKE_PREFIX_PATH="<the SDK>;<Qt>"
cmake --build build/web-watch
build/web-watch/web_watch                    # then open http://127.0.0.1:8090/
build/web-watch/web_watch --offers ids       # a device built before; --offers nothing, one that is asked
```

- `http://127.0.0.1:8090/?paths=&elements=300&every=20` takes 300 elements of the array, 50 times a second.
- Open the page twice, load it again, end the program and start it: each page finds its device again and takes its list again.

## What is where

| | |
| --- | --- |
| [page/device.js](page/device.js) | the connection: pushes, answers and files told apart on one WebSocket, the opening, and `watch()`. Take it into a page of your own. May still change |
| [page/page.js](page/page.js) | what to watch, and a table of it |
| [Device.cpp](Device.cpp) | the values, and a `DeviceServer` for each page |
| [WebSocket.hpp](WebSocket.hpp) | the web server, as much of one as this needs |

## On a device of your own

The page and the files of `web/` and `lib/client/web/` lie on the device and are served by its web server, Mongoose for one. For the
WebSocket it does three things, with **a `DeviceServer` for each connection**, for each has a session and a list of its own:
- a whole binary message that came goes to `server.receiveFrame(message)`;
- what `server.outgoing(nowMs, canSend)` gives goes out as one binary message, and then `server.sent()`. Ask after each message, and in the
  loop every few milliseconds;
- a connection that is closed frees its `DeviceServer`.

What it needs of memory for each page: its two buffers, `pushBytes`, and 12.5 bytes for each of its `pushFields`. Served with gzip,
`push.js` is 7 KB of flash, `telemetry.js` 15, and the two of the client for requests 22 together.

[tests/push_web](../../tests/push_web/README.md) opens this page in a headless browser.

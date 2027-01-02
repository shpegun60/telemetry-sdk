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

The device runs on this computer, behind a small web server on Qt Network. From the folder of the SDK, first the SDK installed with the
two [components](../../doc/Modules.md#cmake) that this needs, then the example. Two places are yours to fill in, by their whole paths: `<installed>`,
an empty folder for the SDK, and `<Qt>`, `C:/Qt/6.12.0/mingw_64` for one:

```sh
cmake -S . -B build/sdk "-DTELEMETRY_COMPONENTS=device_server;resource_adapter" "-DCMAKE_INSTALL_PREFIX=<installed>"
cmake --build build/sdk --target install
cmake -S examples/web_watch -B build/web-watch "-DCMAKE_PREFIX_PATH=<installed>;<Qt>"
cmake --build build/web-watch
build/web-watch/web_watch                    # then open http://127.0.0.1:8090/
build/web-watch/web_watch --offers ids       # a device built before; --offers nothing, one that is asked
```

- `http://127.0.0.1:8090/?paths=&elements=300&every=20` takes 300 elements of the array, 50 times a second.
- Open the page twice, load it again, end the program and start it: each page finds its device again and takes its list again.
- `?paths=grid/Uz` has a path that is not there, and the page says so.

## What is where

| | |
| --- | --- |
| [page/device.js](page/device.js) | the connection: pushes, answers and files told apart on one WebSocket, the opening, and `watch()`. Take it into a page of your own. May still change |
| [page/page.js](page/page.js) | what to watch, a table of it, and the next connection when one is over |
| [Page.hpp](Page.hpp) | what the device has for each page: a `DeviceServer`, and room for one message. Take it into your firmware |
| [Device.cpp](Device.cpp) | the values |
| [WebSocket.hpp](WebSocket.hpp) | the web server, as much of one as this needs |

What `device.js` gives:

| | |
| --- | --- |
| `await connect(url)` | the connection, with `model`, the description. It throws in words when there is none, and then closes what it opened |
| `watch(paths, periodMs, show)` | `show(values, {missed, deviceMs})` each time, in the order of the paths. The next `watch()` is in the place of the one before |
| its `how`, `why` | `a list`, `by ids` or `asked for`, and why they are asked for |
| its `await over` | why no more will come, in words: the connection ended, the device is silent. `''` after `stop()` or the next `watch()` |
| `await client()` | a [`DynamicClient`](../../doc/client/DynamicJsClient.md) for the rest: a value to be set, a Command |
| `close()` | always, when you are done with it: a device has room for a few connections |

## On a device of your own

**In the firmware.** Whatever web server it has, whole messages come in and whole messages go out, and each WebSocket has one of these.
It is [Page.hpp](Page.hpp), which this example runs on, too:

<!-- page:begin -->
```cpp
using telemetry::integration::tcp::Status;
using Bytes = std::span<const std::byte>;

// One for each WebSocket: made when it opens, gone when it closes.
template<const auto& model, telemetry::integration::tcp::DeviceServerOptions options>
struct Page {
	telemetry::integration::tcp::DeviceServer<model, options> server{};
	std::array<std::byte, options.rxBytes> held{}; // a message that came while an answer waited
	std::size_t holds = 0;

	// A whole binary message came. Ready: it is taken. Blocked: one waits already, offer this one
	// again after turn(), or close the connection. All else: no request, close the connection.
	Status came(Bytes message)
	{
		if (holds == 0)
			if (const auto status = server.receiveFrame(message).status; status != Status::Blocked)
				return status;
		if (holds != 0 || message.size() > held.size())
			return Status::Blocked;
		std::ranges::copy(message, held.begin());
		holds = message.size();
		return Status::Ready;
	}

	// After each message, and every few milliseconds. canSend(): the connection takes a message
	// now. send(bytes): send it, whole and binary.
	template<class CanSend, class Send>
	void turn(std::uint32_t nowMs, CanSend canSend, Send send)
	{
		for (Bytes out; !(out = server.outgoing(nowMs, canSend())).empty();) {
			send(out);
			server.sent();
			if (const auto next = std::exchange(holds, 0); next != 0)
				(void)came(Bytes(held).first(next));
		}
	}
};
```
<!-- page:end -->

- It opens: make a `Page<model, {.rxBytes = 512, .txBytes = 1024, .pushFields = 64, .pushBytes = 512}>` for it. Each has a session and a list
  of its own, so two pages need two; with no room for another, refuse the connection.
- A message comes: `page.came(message)`, and close the connection unless it says `Ready`. Then `page.turn(...)`.
- In the loop, every few milliseconds: `page.turn(nowMs, canSend, send)`. For `canSend` say whether nothing waits to go out yet; a push that
  is due then waits, and has the values of when it goes.
- It closes: free the `Page`.

With Mongoose these are its events `MG_EV_WS_OPEN`, `MG_EV_WS_MSG`, `MG_EV_POLL` and `MG_EV_CLOSE`, `canSend` is `c->send.len == 0`, and `send`
is `mg_ws_send(c, out.data(), out.size(), WEBSOCKET_OP_BINARY)`.

Without `held` a message that comes while an answer waits would be lost, and the page would wait for its answer for ever. Room for one is
enough for this page: it has one request of a file on the way at the most, and one of a value.

**The page's files.** The device's web server gives them like any other:

| | As it is, gzip | Minified, gzip |
| --- | ---: | ---: |
| `web/push.js` | 25,664, 7,483 | 10,890, 4,352 |
| `web/telemetry.js` | 58,731, 15,723 | 24,083, 8,903 |
| `page/device.js` | 9,123, 3,440 | 4,000, 1,988 |
| **For a page whose values come by themselves** | **93,518, 26,646** | **38,973, 15,243** |
| `web/DynamicClient.js` and `lib/client/web/Client.js` | 105,974, 22,308 | 46,799, 13,950 |

The last two are for what is asked: values when the device does not push them, a value to be set, a Command. `device.js` loads
them when they are needed, and not before. A device whose page does none of it need not have them: 22 KB less, or 14.

Minify what goes into flash: no more than half of each is left, and the files stay as many, with the same names:

```sh
npx esbuild web/push.js web/telemetry.js web/DynamicClient.js lib/client/web/Client.js --minify --target=es2022 \
    --outbase=. --outdir=www
```

`device.js` takes them from `/web/` and `/lib/client/web/`. In other folders its four `import` change, two at the top and two in `client()`;
`DynamicClient.js` itself looks for `../lib/client/web/Client.js`. With a bundler the four are `telemetry-sdk/push`, `/runtime`, `/client` and
`/dynamic`, as [package.json](../../package.json) names them.

**RAM for each page** is most of all `rxBytes` twice, `txBytes`, `pushBytes`, and 12.5 bytes for each of its `pushFields`.

[tests/push_web](../../tests/push_web/README.md) opens this page in a headless browser.

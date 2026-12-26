# Values by name in a Qt program

A Qt program reads, writes and calls a device by the names the device itself gives: `room/Limit`. Nothing is
generated, and the same program works with every device that has these names. What you need is a connection, a
[`ConnectionSession`](../client/QtConnectionSession.md).

These calls are new in 1.3.0. They [may still change](../ReleaseNotes.md#what-may-still-change).

<!-- heating:begin -->
```cpp
class Heating : public QObject {
public:
	Heating(ConnectionSession& session, std::function<void(QString)> say)
	    : session_(session), say_(std::move(say))
	{}

	// Reads the limit, adds half a degree and writes it back.
	void warmer()
	{
		const auto limit = session_.endpoint("room/Limit");
		limit.read<float>(this, [this, limit](const auto& now) {
			if (!now)
				return say_(now.problem());
			limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
				say_(answer ? "done" : answer.problem());
			});
		});
	}

	// Asks the device to add two numbers: a Service, called with a struct.
	void add(int a, int b)
	{
		const QVariantMap pair{{"a", a}, {"b", b}};
		session_.endpoint("system/Add").call<QVariantMap>(this, pair, [this](const auto& sum) {
			say_(sum ? sum.value()["value"].toString() : sum.problem());
		});
	}

	// Restarts it: a Command that takes nothing.
	void restart()
	{
		session_.endpoint("system/Restart").call(this, [this](const auto& answer) {
			if (answer.unknown())
				return say_("look at the device: " + answer.problem());
			say_(answer ? "restarting" : answer.problem());
		});
	}

private:
	ConnectionSession& session_;
	std::function<void(QString)> say_;
};

```
<!-- heating:end -->

The whole program is [examples/qt_by_name](../../examples/qt_by_name/README.md). For a program that is made for one firmware of one
device there are [types](DeviceTypes.md): a misspelt name does not compile, and another firmware is refused.

## The three calls

`endpoint(name)` finds a Field, a Command or a Service on this connection. Then:

| Call | What it does |
| --- | --- |
| `read<T>(this, done)` | the value as `T`; `room/Settings.target` and `room/Table[2]` read a part of a Field |
| `write(this, value, done)` | writes the whole Field |
| `call(this, done)`, `call(this, request, done)` | a Command, or a Service whose answer you do not need |
| `call<T>(this, request, done)` | a Service, with its answer as `T` |

`this` is who asks: any `QObject` of the thread the connection is in. `done` takes the answer. The last argument, after `done`,
is how long to wait in milliseconds, 30 000 when you leave it out.

| The device has | `T` | `write` and `call` take |
| --- | --- | --- |
| a whole number | any integer, `float`, `double`, `QString` | a whole number, or text: `"42"`, `"0x2A"` |
| a number with a fraction | `float`, `double`, `QString` | any number, or text |
| true or false | `bool`, `QString` | `true`, `false` |
| one of a list of names | `QString` | the name: `"Auto"` |
| a struct | `QVariantMap` | a `QVariantMap` with every member |
| an array | `QVariantList` | a `QVariantList` of the same length |
| anything | `QVariant`, which is `T` when you leave it out | |

A number that `T` cannot hold is not cut: the answer says that it does not fit. So it is with a large whole number asked for as
`float` or `double`, which would come rounded: take it as `qint64`.

## What an answer says

An answer is true when it was done. `value()` is there then, and only then: ask for it without looking, and the program
ends with the reason. When it is false, `problem()` says why, in words you can show.

| Ask | True when | What to do |
| --- | --- | --- |
| `answer.busy()` | nothing was sent: another change is still on its way, or too many requests wait | ask again a little later |
| `answer.refused()` | the device said no: the value is outside its range, or it is busy itself | show `problem()` |
| `answer.unknown()` | a write or a call was sent and no answer came, or the device failed while doing it: **it may have been done** | read the device before you send it again |
| none of them | not connected, a name this device does not have, a read that got no answer | show `problem()` |

One change is on its way at a time, whoever makes it: another class of your program, or a panel in the same window. Reads do not
wait for it.

## What you can rely on

- **`done` runs once for each request**, whatever becomes of it, a request that could not even be sent included.
- **It runs on a turn of the event loop of its own**, never inside the call. So the next request goes straight into it, as in
  `warmer()` above.
- **It does not run once `this` is gone.** Close the window while a request is out, and nothing happens. The request itself goes on.
- **Nothing is sent twice.** Neither a write whose answer was lost nor one that was busy is repeated for you.
- **A mistake of the program is in the log**, each once on a connection, also when nobody looks at the answer: a misspelt
  name, a `T` the value is not, a value that does not fit. In Qt Creator it is in *Application Output*:

  ```
  Telemetry: No endpoint at path "room/Temprature"
  ```

- **Without `done`**, a write or a call that was not done is in the log too: `limit.write(this, 22.5);`

An endpoint belongs to the connection it was looked up on. Look it up when you need it, as above, not once in a constructor: before the
device is connected there is nothing to find, and after a new connection the old one is refused, in words.

## The calls of before

`read(callback)`, `write(value, callback)` and `call(request, callback)` without `this` stay as they are:
[Endpoints by path](../client/QtConnectionSession.md#endpoints-by-path-endpoint). They give a handle to cancel a request with and the
protocol's own codes. Their callback must be `noexcept`, runs inside the session's work, and cannot start the next change.

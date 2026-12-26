# Commands, events and embedded playback

All methods below use the same linear player and `mpv.Native` service.
See the [asynchronous example](../examples/async.blood) and the
[headless rendering test](../src/integration_tests.blood).

## Commands and properties

- `p.command(["playlist-move", "2", "0"])?` waits for command processing.
  `p.command_result(["loadfile", "track.flac"])?` also returns a structured
  result. Read the new ID with `result.field("playlist_entry_id")`.
- `p.set_property("speed", "1.25")?` writes through mpv's string conversion.
  `p.node("demuxer-cache-state")?` reads an owned structured value.
- `Config.options` accepts a list of (option name, string value) pairs before
  initialization. These are applied after network configuration and before
  the dedicated video, audio output, gapless, prefetch and pause settings.
  A later setting wins. Use trusted values only. Generic options can override
  TLS and script policies. Commands such as `run` can start other processes.

`Node` supports Null, Flag, Integer, Real, Text, Bytes, Array and Object.
Objects are ordered vectors of key/value pairs. `field(name)` borrows the
first matching field. Unrecognized formats become `Unsupported(format)`.
Owned snapshots remain valid after further events, queue edits and player
shutdown. Decoding rejects malformed UTF-8 and nesting beyond 64 levels.
For large or frequently changing properties prefer individual subproperties.

`audio_devices()?` and `tracks()?` read the device and track arrays.
Call `observe_node(42, "audio-device-list")?` to follow device changes.
Use the device's `name` field for selection. The `description` is for display.
Changes to `audio-device` and `current-ao` can be observed separately.

## Nonblocking requests

```blood
p.command_async(10, ["seek", "30", "absolute+exact"])?
p.get_async(11, "volume")?
p.set_async(12, "mute", "yes")?
```

Submission can fail immediately. After successful submission, handle
`.Reply { token, result }` with the same u64 token. Successful writes and
commands without a return value yield `.Ok(.Null)`. Failures arrive as
`.Err(error)`. Use a unique token per outstanding request. Replies may
arrive out of order. Submit dependent operations after the relevant reply
or playback event. Successful load submission or reply does not guarantee
that the file opened. Handle `FileLoaded` and `EndFile` separately.

`abort_command(token)` requests cancellation of matching abortable commands.
It does not cancel property requests. Still drain their replies. After a
queue overflow, discard outstanding assumptions and resynchronize state.

`observe_node(token, name)?` requests `.Value { token, result }` snapshots.
An unavailable value can produce `.Changed(token)` with no payload. Plain
`observe` only requests invalidations and is cheaper for large properties.
Both use `unobserve(token)?`.

`request_logs("warn")?` enables `.Log { prefix, level, text }`. Other levels
include `error`, `info`, `debug` and `trace`. Use `"no"` to stop. Logs may
contain URLs, credentials or other sensitive material. Verbose logs can fill
the queue quickly.

## Event loop

Call `p.wakeup_handle()?` once. On Unix register the borrowed descriptor
for readability. On Windows the result represents a manual-reset event
HANDLE. The player owns the resource. Do not read, reset or close it directly.
Remove it from the event loop before closing the player.

On each notification, including the initial one, follow this sequence.

1. Call `p.acknowledge_wakeup()` **before** reading events.
2. Drain `p.poll()` until `.None`. If you impose a work budget, explicitly
   schedule another pass when the budget is exhausted.
3. For embedded video, call `p.frame_pending()` and render when true.

Readiness coalesces. A notification can mean that only a frame is available.
The callback never calls back into Blood or performs playback operations.
Use one event consumer per player. Without an event loop, use bounded
`wait` calls and check for frame updates regularly.

## Software rendering

Open with `software_rendering: true`. This selects the libmpv software Render
API even if `video` is false. Use the same thread for creation, update,
rendering and destruction. The player frees the render context before
terminating mpv. No window is created.

```blood
let pixels = Vec.filled(640 * 360, 0u32)
if p.frame_pending() {
    p.render(640, 360, mut pixels.view_of_mut())?
}
```

Reuse the pixel vector between frames. Dimensions must be 1 through 16384
and the buffer must hold at least width × height u32 words. Rows are packed,
top to bottom. Byte order in memory is B, G, R, unused. Ignore or overwrite
the fourth byte before exporting pixels. Presentation timing, compositing
and the UI belong to the caller. GPU contexts are not exposed.

## Custom read-only protocols

`p.register_memory("asset", bytes)?` registers one immutable byte sequence.
Load it with `p.load("asset://track.wav")?`. The name after the scheme helps
mpv identify the format. Every URL of that scheme reads the same content.
Schemes start with a lowercase ASCII letter and may also contain digits
and hyphens. Registration copies the bytes. Each open gets an independent
seek cursor. A scheme cannot be replaced or removed until player shutdown.

Use this for bounded in-memory media. For a changing collection of files
or a live source use ordinary files or URLs. The bridge does not dispatch
arbitrary Blood closures on decoder threads.

## Typed inputs

Use `set_node` and `set_node_async` to preserve the value type. Use
`delete_property` for removable keys such as entries under `user-data`.
`Config.node_options` applies typed options after the string options.
`command_node` returns the command result. Its asynchronous counterpart
`command_node_async(token, args)` returns a reply through the usual event queue.

```blood
p.set_node("user-data/ui", .Object([("visible", .Flag(true))]))?
let result = p.command_node(.Object([
    ("_name", .Text("loadfile")),
    ("url", .Text("track.flac")),
]))?
p.command_node_async(20, .Array([.Text("seek"), .Real(5.0), .Text("relative")]))?
```

Use arrays for positional arguments and objects with `_name` for named
arguments. Accepted types depend on the command or property. Strings and keys
reject embedded NUL. Use `.Bytes` for binary data. Non-finite real values,
unsupported formats and nesting deeper than 64 are rejected before submission.

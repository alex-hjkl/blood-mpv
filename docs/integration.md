# Commands, events and embedded playback

All methods below use the same linear player and `mpv.Native` service.
See the [asynchronous example](../examples/requests.blood) and the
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
first matching field, `index(i)` borrows an array element safely, and
`as_str()`, `as_i64()`, `as_f64()`, `as_bool()` extract typed leaves.
Unrecognized formats become `Unsupported(format)`.
Owned snapshots remain valid after further events, queue edits and player
shutdown. Decoding rejects malformed UTF-8 and nesting beyond 64 levels.
For large or frequently changing properties prefer individual subproperties.

`audio_devices()?` and `tracks()?` return typed `Vec<AudioDevice>` and
`Vec<Track>` lists. Use `p.node("audio-device-list")?` or `p.node("track-list")?`
if you need additional mpv-specific fields. Call
`observe_node(42, "audio-device-list")?` to follow device changes.
Pass `device.name` to `set_audio_device` and show `device.description` in UI.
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

Open with `renderer: .Software`. This selects the libmpv software Render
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
and the UI belong to the caller. For a host-owned GPU context see OpenGL and presentation timing below.

## Custom read-only protocols

`p.register_memory("asset", bytes)?` registers one immutable byte sequence.
Load it with `p.load("asset://track.wav")?`. The name after the scheme helps
mpv identify the format. Every URL of that scheme reads the same content.
Schemes start with a lowercase ASCII letter and may also contain digits
and hyphens. Registration copies the bytes. Each open gets an independent
seek cursor. A scheme cannot be replaced or removed until player shutdown.

Use this for bounded in-memory media. For a changing collection of files
use ordinary files or URLs. For live data see Incremental sources below. The bridge does not dispatch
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

## Clients, messages and hooks

A player owns its root client and all additional queues. Save `p.client_id()`
before calling `p.add_client("listener", .Strong)?` or `.Weak`. Creation
returns the new ID. Switch with `p.select_client(id)?`. Read the assigned
name with `p.client_name()?` because mpv may adjust duplicate names.

Playback is shared. Each client has its own subscriptions, event filters,
request tokens, log level and wakeup handle. Register each descriptor with
the event loop separately. Select the corresponding client before draining.
The renderer, registered sources and frame notifications belong to the root.
Selection is serialized by the player owner. This API does not expose
independent native pointers for other threads. Remove the descriptor from
the loop before `p.remove_client(id)?`. Removing the selected child selects
the root. Closing the player detaches all children before terminating mpv.

- `p.request_event(.Message, false)?` filters optional notifications for
  the selected client. Script messages arrive as `.Message(args)`.
- `p.add_hook(15, "on_load", 0)?` registers a hook for the client's lifetime.
  On `.Hook { token, id, name }`, call `p.continue_hook(id)?` on that same
  client exactly once, including on error paths. Keep the full `HookId` for
  each invocation. Its native `raw()` value can repeat on the next load. A pending hook can stall
  playback. Use a removable client for temporary hooks.
- `p.last_event_name()?` distinguishes command, get and set replies.
  `p.last_event_node()?` returns mpv's event map, including playlist insertion
  details for redirects. Read both before polling that client again.
  The resulting Blood values are owned.
- `p.wait_async()` waits for requests without draining replies. Avoid blocking
  when pending work depends on handling events. `p.wakeup()` signals a wait.
  `p.time_ns()` reads the mpv clock. `p.osd_property("volume")?` formats
  a property for display and returns None if mpv cannot format it.
- Pass an absolute path via `Config.config_file` before initialization or
  `p.load_config(path)?` at runtime. Only load trusted files. Dedicated
  startup settings can override entries from the initial config file.

## Incremental sources

Use `let feed = p.register_feed("live", 262144)?` for one sequential open
of `live://audio.wav`. The suffix identifies the format. Each scheme accepts
one reader. For repeated opens or seeking use `register_memory` instead.

The linear producer must end with `Feed.finish(move feed)` to drain buffered
bytes and send EOF, or `Feed.cancel(move feed)` to interrupt the read.
`feed.write(bytes)?` copies up to the available capacity and returns a byte
count. Retain the remaining suffix and retry later. Zero means no space
was available. Keep servicing events between retries. The decoder waits
on a native condition variable and never calls Blood on a foreign thread.

Finish or cancel on every error path. Do not wait for FileLoaded before
feeding data, since opening requires input. The player also cancels pending
reads on shutdown. A surviving producer then reports `StreamClosed`.
Cancellation or reader close frees the buffer immediately. After finish,
the buffer is freed as soon as the last byte is read, or immediately if
already empty. Each scheme keeps a small registration until player shutdown,
so avoid creating unbounded numbers of schemes on a long-lived player.

## OpenGL and presentation timing

On macOS or Linux, link the application's desktop OpenGL library and make
a compatible context current before opening with `renderer: .OpenGL`.
The bridge resolves GL functions from symbols visible to the process.
It does not create a window, choose a context, or load a graphics driver.
Use a libmpv build with OpenGL support. Keep the **same context current**
on the render thread throughout creation, rendering and player shutdown.
Do not enable both software and GL rendering. Windows GL and Direct3D
integration are not exposed.

```blood
if p.frame_pending() {
    let info = p.frame_info()?
    if info.present {
        p.render_gl(0, 1280, 720, true)?
    }
}
```

Pass a complete color-renderable framebuffer ID (0 for the default),
its actual pixel dimensions, and whether to flip vertically. The host
handles presentation. Both render paths disable blocking for target time.
Use `info.target_time_us` and `p.time_ns() / 1000` for scheduling when
a nonzero target is supplied. Inspect `redraw`, `repeated` and
`block_vsync` as hints. If using `p.report_swap()`, call it consistently
after each real swap. `p.set_icc_profile(bytes)?` forwards a profile to
a supporting backend. Enable `icc-profile-auto` in the options to use it.
Unsupported operations propagate native errors.

On macOS, `sh tests/opengl.sh` creates a CGL context and renders a known
image into a texture through the native bridge. Exit 77 means no suitable
context was available.

## Resource limits

Pass optional limits at startup. Choose values for your workload. For example,
the following allows four extra clients and up to 32 registered schemes.

```blood
let player = mpv.Player.open(limits: mpv.Limits {
    max_clients: 4, max_sources: 32,
    max_memory_bytes: 67108864, max_feed_capacity: 1048576,
    max_nodes: 100000, max_payload_bytes: 16777216,
})?
defer mpv.Player.close(move player)
```

- Removing a client restores a slot. The root is excluded.
- Memory sources and feeds share the scheme count for the player's lifetime.
  Only successful registrations count. Memory sources share a byte budget.
  Feed capacity is bounded per buffer.
- Each decoded Node tree gets a fresh budget. The root and each child count
  once. Payload bytes include UTF-8 map keys, strings and binary data.
  The existing nesting limit of 64 still applies.
- Exceeding a configured limit returns `Error.LimitExceeded`, including in
  `Reply` and `Value` results. A command may have run before decoding fails.
  Defaults impose no additional quotas. These bounds cover wrapper operations.
  Native decoding, cache usage, transient libmpv results, logs, plain string
  properties and application-owned snapshots can consume additional memory.

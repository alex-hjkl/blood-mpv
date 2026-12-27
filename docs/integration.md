# Integrating libmpv

The examples use a player named `p` inside a function with
`needs { mpv.Native } fails { mpv.Error }`. See the [complete player](../examples/play.blood)
and [asynchronous example](../examples/requests.blood).

## Ownership and startup

Keep one owner on a playback worker. Send it commands and forward owned
events to the UI. Synchronous commands and shutdown can block. Native callbacks
stay in C. Keep the process numeric locale at `C`.

By default the wrapper disables config loading, automatic user scripts and
ytdl, and enables TLS peer verification. For explicit configuration, pass
a trusted file in `Config.config_file` or call `p.load_config(path)?` at runtime.

At startup, later settings take precedence. The wrapper loads the file,
applies script, TLS and network settings, then `Config.options` (string pairs)
and `Config.node_options` (typed pairs). It applies dedicated renderer,
video, audio output, gapless, prefetch and pause settings last where applicable.
Only accept trusted options and commands. Options can override TLS verification
and commands such as `run` can start processes.

On mpv 0.42, `open` consumes the initial `MPV_EVENT_IDLE` after playlist
preparation so an immediate `append` leaves the playlist unselected. A start
or shutdown event also ends the wait. Other events remain available to the
root client. The wait allows two seconds and up to 1,024 buffered events.
The idle event is deprecated upstream. Run the [append test](../tests/append.sh)
when upgrading libmpv.

## Events and identity

`p.wait(timeout_ms)` and `p.poll()` require an exclusive borrow and return
`Option<mpv.Event>`. Each event owns its data and survives the next wait.

- Pair `.StartFile(id)` with `.EndFile { id, reason }`. Use the full `EntryId`
  to distinguish repeated URLs across queue edits. Like `ClientId` and `HookId`,
  it includes its player. The native `raw()` number can repeat.
- A successful `load` can still end in `.Failed { code, message }`, even after
  `.FileLoaded`. On `.Redirect`, refresh the playlist because the original
  entry may have been replaced. The [queue example](../examples/play.blood)
  assumes direct sources with stable entry IDs.
- `.PlaybackRestart` can follow initial loading or a seek. Watch for
  `.AudioReconfigured` and `.VideoReconfigured` when output formats change.
- On `.QueueOverflow`, refresh state and discard outstanding assumptions about
  requests. On `.Shutdown`, exit the loop and close. Unknown events become
  `.Other(id)`.

Call `p.observe(1, "metadata")?` and refresh on `.Changed(1)`. Use a distinct
token per property. Notifications include an initial update and can coalesce.
`p.observe_node(2, "pause")?` delivers `.Value { token, result }` snapshots
or `.Changed(token)` when unavailable. `p.unobserve(token)?` removes all
registrations with that token. Ignore stale events already queued.

## Commands and properties

Pass arguments separately to `p.command(["playlist-move", "2", "0"])?`.
For a structured result, use `p.command_result(["loadfile", "track.flac"])?`
and read `result.field("playlist_entry_id")`.

`p.set_property("speed", "1.25")?` uses mpv's string conversion.
`p.node("demuxer-cache-state")?` reads an owned snapshot. Use individual
subproperties for large or frequently changing values.

| Node variants | Access |
| --- | --- |
| `Object`, `Array` | `field(name)` borrows the first matching value in an ordered list of pairs. `index(i)` borrows an array element. |
| `Text`, `Integer`, `Real`, `Flag` | `as_str()`, `as_i64()`, `as_f64()`, `as_bool()` return optional values. |
| `Null`, `Bytes`, `Unsupported(format)` | Match the variant directly. |

See mpv's [commands and properties](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/input.rst)
and [options](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/options.rst)
for supported arguments and formats.

## Typed inputs

Use `set_node` and `set_node_async` to preserve the value type. Use
`delete_property` for removable keys such as entries under `user-data`.
`command_node` returns the command result. Its asynchronous counterpart
`command_node_async(token, args)` returns a reply through the usual event queue.

```blood
p.set_node("user-data/ui", .Object([("visible", .Flag(true))]))?
let _ = p.command_node(.Object([
    ("_name", .Text("loadfile")),
    ("url", .Text("track.flac")),
]))?
p.command_node_async(20, .Array([.Text("loadfile"), .Text("next.flac"), .Text("append")]))?
```

Use arrays for positional arguments and objects with `_name` for named
arguments. Accepted types depend on the command or property. Strings and keys
reject embedded NUL. Use `.Bytes` for binary data. Non-finite real values,
unsupported formats and nesting deeper than 64 are rejected before submission.

## Nonblocking requests

For a loaded, seekable track, submit independent requests with distinct tokens.

```blood
p.command_async(10, ["seek", "30", "absolute+exact"])?
p.get_async(11, "volume")?
p.set_async(12, "mute", "yes")?
```

Handle submission errors with `?`. Accepted requests return
`.Reply { token, result }` in any order. Wait for the relevant reply or playback
event before submitting dependent operations. Writes and commands without a
return value yield `.Ok(.Null)`. Failures yield `.Err(error)`.

`abort_command(token)` requests cancellation of matching abortable commands.
Property requests continue. Drain replies in both cases.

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

## Clients, messages and hooks

Save the root ID with `p.client_id()`. Add a client with
`p.add_client("listener", .Strong)?` or `.Weak`, then switch with
`p.select_client(id)?`. Check `p.client_name()?` for the assigned name.

Clients share playback. Each has its own subscriptions, filters, tokens,
log level and wakeup handle. Register each descriptor separately and select
its client before draining. Frame notifications belong to the root.

Unregister the descriptor before `p.remove_client(id)?`. Removing the selected
client returns control to the root. Closing the player detaches all children.

- `p.request_event(.Message, false)?` filters optional notifications for
  the selected client. Script messages arrive as `.Message(args)`.
- `p.add_hook(15, "on_load", 0)?` registers a hook for the client's lifetime.
  On `.Hook { token, id, name }`, call `p.continue_hook(id)?` on that same
  client exactly once, including on error paths. Keep the full `HookId` for
  each invocation. Its native `raw()` value can repeat on the next load.
  A pending hook can stall playback. Use a removable client for temporary hooks.
- `p.last_event_name()?` distinguishes command, get and set replies.
  `p.last_event_node()?` returns mpv's event map, including playlist insertion
  details for redirects. Read both before polling that client again.
  The resulting Blood values are owned.
- `p.wait_async()` waits for requests without draining replies. Avoid blocking
  when pending work depends on handling events. `p.wakeup()` signals a wait.
  `p.time_ns()` reads the mpv clock. `p.osd_property("volume")?` formats
  a property for display and returns None if mpv cannot format it.

## Custom read-only protocols

`p.register_memory("asset", bytes)?` registers one immutable byte sequence.
Load it with `p.load("asset://track.wav")?`. The name after the scheme helps
mpv identify the format. Every URL of that scheme reads the same content.
Schemes start with a lowercase ASCII letter and may also contain digits
and hyphens. Registration copies the bytes. Each open gets an independent
seek cursor. A scheme cannot be replaced or removed until player shutdown.

## Incremental sources

`let feed = p.register_feed("live", 262144)?` creates a bounded buffer for
one sequential open of `live://audio.wav`. Start writing before `.FileLoaded`.
Opening the stream requires input.

- `feed.write(bytes)?` returns the number of bytes accepted. Retry the unwritten
  suffix later. Zero means the buffer is full. Keep servicing events.
- Consume the producer on every exit. `mpv.Feed.finish(move feed)` drains buffered
  bytes before EOF. `mpv.Feed.cancel(move feed)` interrupts a blocked read.
- Cancellation, reader close or draining the final byte after finish releases
  the buffer. A small registration remains until player shutdown. Shutdown
  cancels reads, and further writes fail with `StreamClosed`.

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
and the UI belong to the caller. See the
[headless rendering test](../src/integration_tests.blood).

## OpenGL and presentation timing

On macOS or Linux, link the application's desktop OpenGL library and make
a compatible context current before opening with `renderer: .OpenGL`.
The bridge resolves GL functions from symbols visible to the process.
It does not create a window, choose a context, or load a graphics driver.
Use a libmpv build with OpenGL support. Keep the **same context current**
on the render thread throughout creation, rendering and player shutdown.
Windows GL and Direct3D integration are unavailable.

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
  Decoding rejects invalid UTF-8 and nesting beyond 64 levels.
- Exceeding a configured limit returns `Error.LimitExceeded`, including in
  `Reply` and `Value` results. A command may have run before decoding fails.
  Defaults impose no additional quotas. These bounds cover wrapper operations.
  Native decoding, cache usage, transient libmpv results, logs, plain string
  properties and application-owned snapshots can consume additional memory.

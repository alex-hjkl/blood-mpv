# blood-mpv

Play local files and network streams from Blood. A linear `mpv.Player` owns one
libmpv instance, its playlist and its client queues. The library links dynamically to libmpv and has
no Blood dependencies. Most operations use native Blood FFI. The [C bridge](src/bridge.c) handles
callbacks, rendering and native union access.
Blood builds it automatically using the installed mpv headers.

- [Audio filters, ReplayGain, speed, repeat, devices, tracks and subtitles](docs/media.md)
- [Authenticated HTTP playback, cache settings and buffering](docs/network.md)
- [Asynchronous requests, structured properties, logs, event loops, rendering and custom protocols](docs/integration.md)

## Try it

Use [Blood 0.0.24](https://github.com/anomalyco/blood/releases/tag/v0.0.24)
and [mpv 0.42.0](https://github.com/mpv-player/mpv/releases/tag/v0.42.0)
(client API 2.6). On Apple Silicon install Xcode Command Line Tools and run
the following from this checkout.

```sh
brew install mpv
blood run examples.requests.main -- 'fixtures/a ; b.wav'
blood run examples.inspect.main -- 'fixtures/a ; b.wav'
blood run examples.play.main -- --silent 'fixtures/a ; b.wav' 'fixtures/a ; b.wav'
blood run examples.play.main -- /path/to/first.flac /path/to/second.flac
```

[play](examples/play.blood) accepts file paths and direct stream URLs. It
queues the arguments in order and exits on the final EOF or the first failure.
[inspect](examples/inspect.blood) opens paused with null audio output and
waits for a duration. Live streams may never report one.

## Install

Blood resolves packages from Git. Substitute your repository and its tag or
full commit SHA in this template. The package name is **mpv**, even when the
repository is named **blood-mpv**. No public release is assumed.

```sh
blood pkg add github:OWNER/blood-mpv@REVISION --name mpv --allow-ffi
```

Commit the resulting `package.lock`. For local development add this checkout
and your app to the same Blood workspace, then use
`Dep { name: "mpv", allow_ffi: true, caps: [] }` in the app's package.
The [examples manifest](examples/package.blood) uses this setup.

- **macOS** searches Homebrew's standard library directories. Ship a compatible
  dylib and its dependencies if the deployment machine lacks Homebrew.
- **Linux** needs the development symlink `libmpv.so` and the matching runtime.
  Check `pkg-config --modversion mpv` for 2.6 or later within major 2. Some
  distributions still package older versions. For Linuxbrew set `LIBRARY_PATH`
  and `LD_LIBRARY_PATH` to `$(brew --prefix mpv)/lib` for build and run.
  Set `CPATH` to `$(brew --prefix mpv)/include` for compilation.
- **Windows x64** is unverified. A compatible mpv import library for the
  toolchain and the corresponding DLLs on the runtime search path are needed.
  The bindings assume 64-bit pointers. They use C unsigned long for the API
  version, which differs in width between Windows and Unix.

## Play one track

```blood
namespace demo

pub fn main() -> u8 needs { std.sys.Env, std.sys.Stdio } fails { mpv.Error } {
    provide { mpv.Native } {
        let .Some(source) = std.sys.Env.arg(0) else { return 2 }
        let player = mpv.Player.new()?
        defer mpv.Player.close(move player)
        player.load(source)?
        loop {
            let .Some(event) = player.wait(250) else { continue }
            match event {
                .EndFile { reason: .Eof, .. } => return 0,
                .EndFile { reason, .. } => {
                    std.sys.Stdio.eprintln("$reason")
                    return 1
                },
                .Shutdown | .QueueOverflow => return 1,
                _ => {},
            }
        }
    }
}
```

The example expects a single media file or direct stream. Playlists and
redirects can replace the original entry. See [events and identity](#events-and-identity).

## Ownership and execution

Provide `mpv.Native` once at the root. Helpers declare `needs { mpv.Native }`
and propagate `fails { mpv.Error }` with `?`. Place the deferred close
immediately after construction. Blood checks consumption on every structured
exit. Construction releases a partially configured handle on failure.

Keep one owner on a playback worker. Send it application commands and forward
owned events or values to the UI. libmpv runs decoding internally. Control
calls wait for command processing, and teardown can block. Use short bounded
waits on the worker or drain `poll()` until `.None` with a per-tick budget.
There is no callback from a native thread into Blood. Keep the process
numeric locale at `C` as required by libmpv.

`load` succeeding means mpv accepted the request. Opening and decoding happen
later. Report both synchronous `Error.NativeFailure { code, message }` and
asynchronous `EndReason.Failed { code, message }`. A stream can fail after
`FileLoaded`. Other errors cover unavailable client versions, creation failure,
invalid arguments and invalid UTF-8. Native codes are preserved.

Set [resource limits](docs/integration.md#resource-limits) in `Config.limits`
to bound Node decoding, additional clients and registered sources.

## Controls and properties

| Methods | Behavior |
| --- | --- |
| `load(source)`, `append(source)` | Replace and start, or append without starting an idle player. Pause state persists. |
| `play_index(i)`, `remove(i)`, `next()`, `previous()` | Zero-based indices. Removing the active entry may start its successor. Next and previous use mpv's weak boundary behavior. |
| `clear_queue()`, `stop()` | Clear all except the playing entry, or stop and clear the playlist. |
| `playlist_count()`, `playlist_index()`, `entry_id(i)` | Count, optional selection and stable entry ID. |
| `set_paused(bool)`, `toggle_pause()`, `paused()` | User pause state. `buffering()` separately reports cache stalls. |
| `set_muted(bool)`, `muted()`, `set_volume(percent)`, `volume()` | 100 is nominal volume. mpv enforces its volume limit. |
| `seek_to(seconds)`, `seek_by(seconds)`, `seekable()` | Exact seeks, with signed relative offsets. Watch for `PlaybackRestart` after seeking. |
| `position()`, `duration()` | Optional seconds as f64. Unavailable values stay distinct from zero. |
| `metadata()`, `tag(key)` | One snapshot of title, artist and album, or a single tag. |
| `property(name)` | Owned UTF-8 text. Unavailable values return `.None`, unknown property names fail. |

### Events and identity

`wait(timeout_ms)` and `poll()` require an exclusive borrow. Both return
`Option<mpv.Event>`. The event header and relevant payload are copied before
the next wait can invalidate them. No mpv-owned pointer escapes.

- Compare full `EntryId`, `ClientId` and `HookId` values. IDs include the owning
  player. Native `raw()` numbers can repeat across players.
- Pair `StartFile(id)` with `EndFile { id, reason }`. IDs distinguish repeated
  URLs even as indices shift. Reasons include `Eof`, `Stopped`, `Quit`,
  `Failed`, `Redirect` and `Unknown(code)`. On redirect re-read the playlist.
- `FileLoaded`, `Seek`, `PlaybackRestart`, `AudioReconfigured` and
  `VideoReconfigured` describe transitions. A restart can also follow initial load.
- Use `player.observe(1, "metadata")?` and refresh on `.Changed(1)`.
  Use distinct u64 tokens for properties such as `time-pos`, `pause`,
  `paused-for-cache` and `playlist-pos`. Notifications include an initial
  invalidation and can coalesce. `unobserve(token)` removes all registrations
  with that token. Ignore stale queued events after unsubscribing.
- On `QueueOverflow` events were lost. Refresh state, including the playlist.
  On `Shutdown` leave the loop and close. Unhandled event IDs become `Other(id)`.

- [Additional clients](docs/integration.md#clients-messages-and-hooks) share
  playback and have independent event queues. Hooks suspend playback until
  continued on the receiving client.

### Gapless playback and streams

`Player.new()` uses `Player.open(mpv.Config {})`. Defaults are audio only,
unpaused, automatic audio output, a 60-second network timeout, prefetch enabled
and `gapless: .Compatible`. To queue before playback use
`mpv.Player.open(paused: true, gapless: .Always)?`, load the first track,
append successors, then call `set_paused(false)`. Keep one player alive across
tracks. Waiting until EOF to load the next URL defeats prefetch.

`.Compatible` keeps compatible outputs open. `.Always` can resample subsequent
tracks to the first format. `.Off` disables gapless output. Prefetch opens
the next URL early, which matters for expiring tokens or metered streams.
Set `prefetch: false` to opt out. `network_timeout_seconds` depends on the
protocol. Device behavior, file padding and network latency affect audible gaps.
For incremental data use a bounded [Feed](docs/integration.md#incremental-sources).
For typed commands and writes see [Node inputs](docs/integration.md#typed-inputs).

Use `audio_output: .Some("null")` for headless use. `video: true` permits
mpv's own video output. For embedded playback use
[software rendering](docs/integration.md#software-rendering) or a
[host-owned OpenGL context](docs/integration.md#opengl-and-presentation-timing).

### Trust boundary

`allow_ffi` authorizes native code with process privileges, including file
and network access. By default the library disables config loading, automatic user
scripts and ytdl, and requests TLS peer verification. Commands pass separate
arguments, so spaces and punctuation stay intact. Validate sources and
protocols before accepting untrusted input. mpv supports local files,
redirects and nested playlists. Avoid logging properties containing signed URLs.

## Development

```sh
export BLOOD_NO_VERDICT_CACHE=1
blood check && blood lint
blood test --timeout 30
blood test --release --skip-tag fuzz --timeout 30
blood test --tag fuzz --fuzz 500
sh tests/append.sh
sh tests/wakeup.sh
python3 tests/stream.py
python3 tests/gapless.py
sh tests/package.sh
```

The default run includes native tests against libmpv and a VM property test.
Blood 0.0.24 requires VM execution for tests taking a mutable `std.Tape`.
Exclude the `fuzz` tag when selecting a native instrumentation mode.

```sh
for mode in --asan --ubsan --tsan --guard --guard=underflow; do
    blood test "$mode" --skip-tag fuzz --timeout 30 || exit 1
done
sh tests/wakeup.sh -fsanitize=address,undefined
sh tests/wakeup.sh -fsanitize=thread
```

The append stress test starts eight processes with 128 fresh players each.
It checks that an immediate append leaves one unselected entry on an idle player.
On mpv 0.42, `open` consumes the initial idle notification after playlist
preparation. Other startup events remain available to the root client.
The readiness wait is bounded to two seconds and 1024 buffered events.

The POSIX harness requires pkg-config and a C compiler. It exercises the
bridge with simultaneous readers, a saturated wakeup pipe and teardown.
Sanitizers instrument the test build. A prebuilt libmpv and its dependencies
retain their original build settings. The cancellation and byte-array tests
use local POSIX utilities and skip Windows.

### Reproduce a failure or run a longer campaign

```sh
export BLOOD_TEST_TIMEOUT_MS=120000
blood test --tag model --seeds 64
blood test --tag stress --seeds 128
blood test --tag fuzz --fuzz 30s
blood run examples.measure.main --release
```

Use `--seed N` for one model or stress case, or pass the reported token to
`blood test --replay TOKEN`. The nightly and manual workflows run the longer
campaign on both macOS and Linux.

- The playlist models check IDs and selection after edits, navigation and
  removal of the playing entry. Playback stays paused to prevent EOF.
- The client model checks selection and reply routing as queues are removed.
  Generated Node trees round-trip through native user data, including bytes.
- Each stress case checks 64 replies for duplicates, missing tokens and
  incorrect types, then closes the player with an outstanding load and reads.
- The VM fuzzer generates header names, delimiters and bearer credentials.
  It does not call native code.
- The loopback server requires authentication and exercises byte ranges,
  a same-origin redirect, a missing resource and closing a stalled connection.
- The PCM test joins two generated stereo WAVs and compares every sample
  with the original ramp. It measures the PCM output of compatible tracks.
  Physical device timing, network jitter and codec padding remain separate.
- The package test installs a temporary Git snapshot in a fresh consumer,
  compiles the README example and checks compiler rejection of ownership
  and FFI misuse.

The measurement program uses `std.perf` because `blood bench` entry points
cannot require `mpv.Native`. It reports three batches on the paused fixture.
Compare timings on the same machine. Allocation counters cover the current
Blood thread only. A regression test requires zero Blood heap allocations
for warmed-up polling, scalar reads, feed writes and software rendering.
The C harness checks both wakeup pipe ends after teardown and injects each
allocation failure in turn into input trees, streams and feed registration.

For native semantics see the [client header](https://github.com/mpv-player/mpv/blob/v0.42.0/include/mpv/client.h),
[commands and properties](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/input.rst),
[options](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/options.rst)
and [upstream examples](https://github.com/mpv-player/mpv-examples/tree/master/libmpv).

## License

[MIT](LICENSE) covers this wrapper. libmpv and its dependencies are separate
and have their own [licensing terms](https://github.com/mpv-player/mpv/blob/v0.42.0/Copyright).

# blood-mpv

[![CI](https://github.com/alex-hjkl/blood-mpv/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/alex-hjkl/blood-mpv/actions/workflows/ci.yml)

Blood bindings for [libmpv](https://github.com/mpv-player/mpv). Play files and
network streams, queue gapless audio, or render video into a pixel buffer or
OpenGL framebuffer. A linear `mpv.Player` owns the native player and its event
queues. The package has no Blood dependencies.

## Requirements

- [Blood 0.0.26](https://github.com/anomalyco/blood/releases/tag/v0.0.26)
- [mpv 0.42.0](https://github.com/mpv-player/mpv/releases/tag/v0.42.0)
  with headers and a shared library (client API 2.6)
- A 64-bit target and a C11 compiler. Blood builds the native bridge automatically.

On macOS, install the Xcode Command Line Tools and run `brew install mpv`.
On Linux, install the libmpv development package and check
`pkg-config --modversion mpv`. The wrapper accepts API 2.6 or later within
major version 2. CI targets macOS and Linux. Windows is unverified.

## Try it locally

From the repository root, inspect the bundled WAV and play it twice without
using an audio device. Omit `--silent` to hear playback.

```sh
blood run examples.inspect.main -- 'fixtures/a ; b.wav'
blood run examples.play.main -- --silent 'fixtures/a ; b.wav' 'fixtures/a ; b.wav'
```

## Add to a project

The Blood package name is `mpv`. Commit the resulting `package.lock`.

```sh
blood pkg add github:alex-hjkl/blood-mpv@v0.3.0 --name mpv --allow-ffi
```

For local development, put both packages in one workspace and use the
[examples dependency declaration](examples/package.blood). The target machine
needs libmpv and its runtime dependencies.

## Play one track

This example takes a file or direct stream URL as its first argument.
Set `caps: [.Env, .Stdio]` in the application package and save the code in
its source directory as `demo.blood`. Run `blood run demo.main -- track.flac`.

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

`load` returns when mpv accepts the command. Opening or decoding can still fail,
so handle `EndFile` as well as errors from `load`. Keep the deferred close next
to construction. Blood checks that every exit consumes the player.

`--allow-ffi` grants native code the process's file and
network access. Validate untrusted sources, including redirects and nested
playlists. Keep credentials and signed URLs out of logs.

## Guides

- [Playback](docs/media.md) covers queues, seeking, gapless audio, filters, devices and tracks.
- [HTTP streaming](docs/network.md) covers credentials, caching and buffering.
- [Integration](docs/integration.md) covers events, async commands, hooks, custom streams,
  [rendering](docs/integration.md#software-rendering) and [resource limits](docs/integration.md#resource-limits).
- [Development](docs/development.md) covers setup, tests, sanitizers and benchmarks.

## Contributor commands

With [just](https://just.systems), Python 3 and the build prerequisites installed,
run `just setup` to fetch pinned packages and diagnose the environment. Run
`just check`, `just test`, `just dev`, `just bench` or `just ci`. Use
`just test -k TEXT` and `just test --failed` for short feedback loops.
A sibling still-blood checkout can run `just test-local` against saved edits.

For a release, run `just bump X.Y.Z`, review and commit the manifest and README,
then run `just release-check`. On clean main, `just release` repeats verification,
pushes main and the matching tag together, and publishes GitHub release notes
using the authenticated GitHub CLI.

## License

[MIT](LICENSE) covers the bindings. See [mpv's licensing terms](https://github.com/mpv-player/mpv/blob/v0.42.0/Copyright)
for libmpv and its dependencies.

## Rolling playback (0.2.0)

These APIs require v0.2.0 or later. The original load and append methods
remain available.

```blood
let first = player.load_with(url, mpv.LoadOptions { start: .Some(42.0) })?
let next = player.append_entry(next_url)?
```

Both IDs come from the native command result. Match them against StartFile
and EndFile events, including when a previous load still has pending events.
The start offset applies only to the first entry. Loading can still fail
asynchronously. For a two-entry rolling queue, replace_next(url) clears
everything except the playing entry before appending. Use clear_queue()
to remove the successor. These edits are not atomic.

Subscribe with player.observe_playback(1, .Paused)? and match Event.Value
by token. Paused and Buffering yield flags, Position and Duration are seconds,
and Volume is a percentage. Handle unavailable values during transitions.
Use player.unobserve(1)? to unsubscribe.

## RollingQueue (0.3.0)

Create one `mpv.RollingQueue.new()` per player. Call `queue.load(player, url, options)?`
and `queue.prepare(player, .Some(next_url))?` while paused. Pass every event to
`queue.handle(event)` in order. On `.Advanced`, prepare the next successor.
Use `.None` to clear it. On `.Failed`, stop or reload the player.
The queue tracks playlist identities and leaves event polling, pause and seek to the caller.


On the development branch, `queue.prepare_next(player, url)?` borrows the URL
and `queue.clear_next(player)?` removes the successor. `is_active()` and
`has_next()` inspect tracked entries. `reset()` forgets both without changing
the native playlist. See the [compiled example](docs/rolling.md).

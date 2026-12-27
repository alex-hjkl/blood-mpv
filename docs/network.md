# HTTP playback and buffering

Set `Config.network` before opening the player. Here `token` is a string
without the `Bearer ` prefix. `Config.network_timeout_seconds` defaults to 60
and depends on the protocol.

```blood
let config = mpv.Config { network: mpv.Network {
    headers: [("X-Client", "radio, desktop")],
    bearer_token: .Some(token.clone()),
    cache: .Memory,
    cache_seconds: .Some(30),
    max_bytes: .Some(16777216),
    max_back_bytes: .Some(4194304),
} }
let player = mpv.Player.open(config)?
defer mpv.Player.close(move player)
```

Headers apply to the **whole player**. Only load trusted HTTPS sources with
credentials. Account for redirects, playlist entries and external resources.
Use a separate player for each credential scope. Avoid logging header
properties. The [play example](../examples/play.blood) reads `MPV_PLAY_BEARER`
and also sets `X-Player` when that variable is present.

Header names must be HTTP tokens. Pass values literally, including commas,
tabs and trailing backslashes. Control characters other than tab are rejected.
Use either `bearer_token` or one `Authorization` header. Invalid headers and
tokens fail with `InvalidArgument` without echoing credentials.

## Cache

`.Auto` preserves mpv's cache settings, including those from a config file.
`.Off` disables the extra demuxer cache. `.Memory` enables caching and turns
off disk caching even if the config file enabled it.
`.Disk { directory: .None }` keeps the configured cache directory
or uses mpv's default. Pass `.Some(path)` to select a directory.
Disk caching writes media data locally and does not provide offline replay.

`cache_seconds` sets the read-ahead target. `max_bytes` and `max_back_bytes`
set mpv's forward and backward demuxer byte limits. They do not impose a
total memory or disk quota. Omit a setting to keep its native default.

## Playback state

Use `player.buffering()?` to detect a cache stall. Each additional read below
returns an optional number. Unavailable properties yield `.None`. Values can
change between reads.

| Method | Meaning |
| --- | --- |
| `buffered_seconds()` | Estimated seconds buffered ahead |
| `buffered_until()` | End of buffered media in playback timeline seconds |
| `buffering_percent()` | Progress toward resuming playback, from 0 to 100 |
| `cache_bytes_per_second()` | Estimated input rate in bytes per second |

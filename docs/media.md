# Playback and media controls

`mpv.Player.new()?` opens an unpaused, audio-only player with automatic audio
output. Pass `audio_output: .Some("null")` to `mpv.Player.open` for silent
playback, or `video: true` for mpv's own video window. See
[embedded rendering](integration.md#software-rendering) for application-owned output.

## Controls and properties

| Methods | Behavior |
| --- | --- |
| `load(source)`, `append(source)` | Replace and start, or append without starting an idle player. Pause state persists. |
| `play_index(i)`, `remove(i)`, `next()`, `previous()` | Zero-based indices. Removing the active entry may start its successor. Navigation uses mpv’s default boundary behavior. |
| `move_entry(from, to)` | Move an entry before the target index. |
| `clear_queue()`, `stop()` | Clear all except the playing entry, or stop and clear the playlist. |
| `playlist_count()`, `playlist_index()`, `entry_id(i)` | Count, optional selection and stable entry ID. |
| `set_paused(bool)`, `toggle_pause()`, `paused()` | User pause state. `buffering()` separately reports cache stalls. |
| `set_muted(bool)`, `muted()`, `set_volume(percent)`, `volume()` | 100 is nominal volume. mpv enforces its volume limit. |
| `seek_to(seconds)`, `seek_by(seconds)`, `seekable()` | Exact seeks, with signed relative offsets. Watch for `PlaybackRestart` after seeking. |
| `position()`, `duration()` | Optional seconds as f64. Unavailable values stay distinct from zero. |
| `metadata()`, `tag(key)` | One snapshot of title, artist and album, or a single tag. |
| `property(name)` | Owned UTF-8 text. Unavailable values return `.None`, unknown property names fail. |

## Gapless playback

Keep one player alive across tracks. Load the first track while paused,
append the rest, then unpause. See the [queue example](../examples/play.blood)
for handling EOF by entry ID.

```blood
let player = mpv.Player.open(paused: true)?
defer mpv.Player.close(move player)
player.load("first.flac")?
player.append("second.flac")?
player.set_paused(false)?
```

Keep servicing [events](integration.md#events-and-identity) in the same scope.
The default `gapless: .Compatible` keeps compatible outputs open. `.Always`
may resample later tracks to the first format. `.Off` disables gapless output.
Prefetch opens the next URL early. Set `prefetch: false` for expiring tokens
or metered streams. Device behavior, codec padding and network latency can
still introduce gaps.

## Audio settings

The following examples use an open player `p` and require
`needs { mpv.Native } fails { mpv.Error }`.

```blood
p.set_replaygain(.Album)?
p.set_speed(1.25)?
p.set_repeat(.All)?
p.set_audio_device("auto")?
```

- `set_replaygain` accepts `.Off`, `.Track`, or `.Album` and uses gain metadata.
  `set_normalization(true)` applies FFmpeg's dynamic audio normalizer even
  without tags. Both can run together. Pass `false` to remove the normalizer.
- `set_equalizer(100.0, 3.0, 1.0)` boosts 100 Hz by 3 dB with Q 1.
  Each call replaces the previous peaking band. `clear_equalizer()` removes it.
  These helpers reserve the filter labels `@bloodnorm` and `@bloodeq`.
- `set_audio_filters("@bass:lavfi=[bass=g=3]")` replaces the entire mpv
  audio filter chain, including helper filters. Use trusted filter strings.
  Pass `""` to clear the chain. Available filters depend on the FFmpeg build.
- `set_speed` takes a positive finite multiplier. Read the current multiplier with `speed()?`.
- `set_repeat` accepts `.Off`, `.One` (current file), or `.All` (playlist).
  It writes file and playlist loop settings separately.
- `shuffle()` randomizes the current queue once. `unshuffle()` restores order.
- `audio_devices()?` returns a list of devices. Display `device.description`,
  pass `device.name` to `set_audio_device`, or use `"auto"`. Read the setting
  with `audio_device()?` and observe `"audio-device-list"` for changes.

## Tracks and subtitles

After `.FileLoaded`, use `set_audio_track`, `set_video_track`, or
`set_subtitle_track` with `.Auto`, `.Off`, or `.Id(1)`. Choose `track.id` from
`p.tracks()?` for the desired `track.kind`. IDs differ from list indices.
Each track also exposes title, language, codec, selection and external status.

```blood
p.set_audio_track(.Id(1))?
p.add_subtitle("captions/en US.srt", true)?
p.set_subtitle_track(.Off)?
```

The subtitle path or URL is one command argument. Pass `true` to select the
new track immediately or `false` for mpv's automatic selection.

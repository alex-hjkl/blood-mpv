# Media controls

All methods below borrow a live `mpv.Player`, need `Native`, and can fail with
`mpv.Error`. For example, with a player named `p` in a fallible function you can
configure music playback before loading a file.

```blood
p.set_replaygain(.Album)?
p.set_speed(1.0)?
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
- `set_speed` takes a positive finite multiplier. mpv enforces its range.
- `set_repeat` accepts `.Off`, `.One` (current file), or `.All` (playlist).
  It writes file and playlist loop settings separately.
- `shuffle()` randomizes the current queue once. `unshuffle()` restores order.
- `set_audio_device` takes a name from mpv's `audio-device-list` or `"auto"`.

## Tracks and subtitles

After `.FileLoaded`, use `set_audio_track`, `set_video_track`, or
`set_subtitle_track` with `.Auto`, `.Off`, or `.Id(1)`. Use the positive
`track-list/N/id` for the desired type, where N is the zero-based list index.
Open with `video: true` for video playback.

```blood
p.set_audio_track(.Id(1))?
p.add_subtitle("captions/en US.srt", true)?
p.set_subtitle_track(.Off)?
```

The subtitle path or URL is one command argument. Pass `true` to select the
new track immediately or `false` for mpv's automatic selection.

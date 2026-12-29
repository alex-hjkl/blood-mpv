# Rolling playback

Use a dedicated player. Handle the events in your existing poll loop, including
events that arrive after a track has been replaced.

```blood
let queue = mpv.RollingQueue.new()
p.set_paused(true)?
queue.load(p, "first.flac", mpv.LoadOptions {})?
queue.prepare_next(p, "second.flac")?
p.set_paused(false)?
loop {
    let .Some(event) = p.wait(100) else { continue }
    match queue.handle(event) {
        .Advanced => queue.clear_next(p)?
        .Ended => break
        .Failed => { p.stop()?; break }
        .Unchanged | .Started => {}
    }
}
```

## Native playlist IDs

These APIs require v0.2.0 or later. The original load and append methods
remain available.

```blood
let first = p.load_with("first.flac", mpv.LoadOptions { start: .Some(42.0) })?
let next = p.append_entry("second.flac")?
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

## Managing the next track

Create one `mpv.RollingQueue.new()` per player. Call `queue.load(player, url, options)?`
and `queue.prepare(player, .Some(next_url))?` while paused. Pass every event to
`queue.handle(event)` in order. On `.Advanced`, prepare the next successor.
Use `.None` to clear it. On `.Failed`, stop or reload the player.
The queue tracks playlist identities and leaves event polling, pause and seek to the caller.


On the development branch, `queue.prepare_next(player, url)?` borrows the URL
and `queue.clear_next(player)?` removes the successor. `is_active()` and
`has_next()` inspect tracked entries. `reset()` forgets both without changing
the native playlist.

## Observing playback on the development branch

`Player.open_audio()?` uses the ordinary audio defaults. For a test with no
output device use `Player.open_silent()?` or pass `true` to start paused.
Give each watch its own token. A read returns `.None` for an unrelated event
and `.Some(.Unavailable)` for a missing value. The original event retains
native errors. Continue to dispatch other events to their handlers.

```blood
let watch = p.watch_playback(55, .Paused)?
if p.wait(50) is .Some(ev) && watch.read(ev) is .Some(.Paused(paused)) {
    let _ = paused
}
p.unobserve(55)?
```

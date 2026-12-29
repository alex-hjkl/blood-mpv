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

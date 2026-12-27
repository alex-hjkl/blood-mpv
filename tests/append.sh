#!/bin/sh
# Several independent cores starting together expose the race between
# mpv_initialize returning and the core preparing its initial playlist.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp -R src fixtures examples package.blood workspace.blood "$tmp/"
cat >"$tmp/examples/append.blood" <<'BLOOD'
namespace examples.append

pub fn main() -> u8 fails { mpv.Error } {
    provide { mpv.Native } {
        for _ in 0..128 {
            let p = mpv.Player.open(paused: true, audio_output: .Some("null"))?
            defer mpv.Player.close(move p)
            p.append("fixtures/a ; b.wav")?
            if p.playlist_count()? != 1 { return 1 }
            if p.property("idle-active")? != .Some("yes") { return 2 }
            if p.playlist_index()? is .Some(_) { return 3 }
        }
        0
    }
}
BLOOD
cd "$tmp"
blood build examples.append.main -o "$tmp/append"
pids=""
for i in 1 2 3 4 5 6 7 8; do
    "$tmp/append" &
    pids="$pids $!"
done
result=0
for pid in $pids; do
    wait "$pid" || result=$?
done
exit "$result"

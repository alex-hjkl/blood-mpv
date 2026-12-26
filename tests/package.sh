#!/bin/sh
# Exercise Git dependency resolution outside the development workspace.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/library" "$tmp/app"
cp -R src package.blood workspace.blood examples "$tmp/library"
(
    cd "$tmp/library"
    git init -q
    git add .
    git -c user.name=Test -c user.email=test@example.invalid commit -qm snapshot
    git tag v0.1.0
)
cp examples/inspect.blood "$tmp/app"
cp 'fixtures/a ; b.wav' "$tmp/app/track.wav"
awk '/^```blood$/ { code=1; next } /^```$/ { code=0 } code' README.md >"$tmp/app/demo.blood"
cd "$tmp/app"
echo 'Package { name: "examples", caps: [.Env, .Stdio] }' >package.blood
blood pkg add "file://$tmp/library" --name mpv --tag v0.1.0 --allow-ffi
blood check
blood build demo.main -o "$tmp/demo"
blood run examples.inspect.main -- track.wav

# Explicit config loading is opt-in. Exercise both phases with absolute paths.
printf 'volume=31\n' >initial.conf
printf 'volume=48\n' >runtime.conf
cat >config.blood <<'BLOOD'
namespace examples.config

pub fn main() -> u8 needs { std.sys.Env } fails { mpv.Error } {
    provide { mpv.Native } {
        let .Some(initial) = std.sys.Env.arg(0) else { return 2 }
        let .Some(runtime) = std.sys.Env.arg(1) else { return 2 }
        let player = mpv.Player.open(config_file: .Some(initial), audio_output: .Some("null"))?
        defer mpv.Player.close(move player)
        if player.volume()? != 31.0 { return 3 }
        player.load_config(runtime)?
        if player.volume()? != 48.0 { return 4 }
        0
    }
}
BLOOD
blood run examples.config.main -- "$PWD/initial.conf" "$PWD/runtime.conf"

# A consumer cannot drop a live player, use it after close, or bypass the wrapper.
reject() {
    printf 'namespace examples\npub fn main() fails { mpv.Error } { provide { mpv.Native } { %s } }\n' "$1" >misuse.blood
    if blood check >diagnostic 2>&1; then
        echo "Unexpectedly accepted $1" >&2
        exit 1
    fi
    grep -Eq "$2" diagnostic || { cat diagnostic >&2; exit 1; }
}
reject 'let p = mpv.Player.new()?' 'linear_not_consumed'
reject 'let p = mpv.Player.new()?; mpv.Player.close(move p); p.stop()?' 'use_after_move'
reject 'let _ = mpv.Native.create()' 'sealed_field_write'

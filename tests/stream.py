"""Exercise authenticated HTTP playback through separately linked consumers."""

import io
import os
import re
import shutil
import socketserver
import subprocess
import tempfile
import threading
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

# Untagged audio also exercises missing metadata.
audio = io.BytesIO()
with wave.open(audio, "wb") as track:
    track.setparams((1, 1, 8000, 0, "NONE", ""))
    track.writeframes(b"\x80" * 3200)

data = audio.getvalue()
token = "test.a-1_~+/=="
paths = [f"/track%20{i}.wav?token=a%2Bb&n={i};x" for i in range(2)]
received = set()
ranged = set()
rejected = []
stalled = threading.Event()
disconnected = threading.Event()


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if (self.headers.get_all("Authorization") != [f"Bearer {token}"]
                or self.headers.get_all("X-Player") != ["Blood, mpv"]):
            rejected.append(self.path)
            self.send_error(403)
            return
        received.add(self.path)
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", paths[1])
            self.end_headers()
            return
        if self.path == "/stall":
            assert self.headers.get_all("X-Test") == ["a,b\\"]
            # Withhold the response until closing the player cancels the read.
            stalled.set()
            self.connection.settimeout(12)
            try:
                if not self.connection.recv(1):
                    disconnected.set()
            except ConnectionResetError:
                disconnected.set()
            return
        if self.path not in paths:
            self.send_error(404)
            return

        start, end = 0, len(data) - 1
        requested = self.headers.get("Range")
        if requested is not None:
            match = re.fullmatch(r"bytes=(\d+)-(\d*)", requested)
            if match:
                start = int(match[1])
                end = min(end, int(match[2] or end))
            if not match or start > end:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{len(data)}")
                self.end_headers()
                return
            ranged.add(self.path)
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
        else:
            self.send_response(200)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Type", "audio/wav")
        self.send_header("Content-Length", str(end - start + 1))
        self.end_headers()
        self.wfile.write(data[start:end + 1])


class LoopbackServer(ThreadingHTTPServer):
    # Skip HTTPServer's hostname lookup so the test stays entirely offline.
    server_bind = socketserver.TCPServer.server_bind


# Keep the normal network timeout much longer than the subprocess deadline.
# Returning from main exercises Player.close while load is still pending.
close_source = r"""
namespace examples.cancel

pub fn main() -> u8 needs { std.sys.Env, std.sys.Stdio } fails { mpv.Error } {
    provide { mpv.Native } {
        let .Some(url) = std.sys.Env.arg(0) else { return 2 }
        let .Some(token) = std.sys.Env.var("MPV_PLAY_BEARER") else { return 2 }
        let config = mpv.Config { paused: true, audio_output: .Some("null") }
        config.network.bearer_token = .Some(token)
        config.network.headers = [("X-Player", "Blood, mpv"), ("X-Test", "a,b\\")]
        let player = mpv.Player.open(config)?
        defer mpv.Player.close(move player)
        player.load(url)?
        let ticks = 0u32
        while ticks < 20 {
            match player.wait(100) {
                .None => ticks += 1,
                .Some(.EndFile { .. }) | .Some(.Shutdown) => return 1,
                _ => {},
            }
        }
        0
    }
}
"""

with tempfile.TemporaryDirectory() as tmp, LoopbackServer(("127.0.0.1", 0), Handler) as server:
    root = Path(tmp)
    for directory in ("src", "examples"):
        shutil.copytree(directory, root / directory)
    for manifest in ("package.blood", "workspace.blood"):
        shutil.copy(manifest, root)
    (root / "examples/cancel.blood").write_text(close_source)
    for name in ("play", "cancel"):
        subprocess.run(["blood", "build", f"examples.{name}.main", "-o", root / name],
                       cwd=root, check=True)

    base = f"http://127.0.0.1:{server.server_address[1]}"
    env = {k: v for k, v in os.environ.items() if not k.lower().endswith("_proxy")}
    env.update(MPV_PLAY_BEARER=token, no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        result = subprocess.run([root / "play", "--silent", base + paths[0], base + "/redirect"],
                                timeout=15, text=True, env=env, stderr=subprocess.PIPE)
        assert result.returncode == 0, result.stderr
        assert result.stderr.count("Playing untitled") == 2, result.stderr
        assert received == {*paths, "/redirect"}, received
        assert ranged, "No HTTP byte range requested"

        result = subprocess.run([root / "play", "--silent", base + "/missing"],
                                timeout=15, text=True, env=env, stderr=subprocess.PIPE)
        assert "/missing" in received, received
        assert result.returncode == 1, result.stderr
        assert result.stderr.strip() and "Playing " not in result.stderr, result.stderr

        subprocess.run([root / "cancel", base + "/stall"], timeout=10, env=env, check=True)
        assert stalled.is_set(), "Player never reached the stalled endpoint"
        assert disconnected.wait(2), "Stalled connection remained open"
        assert not rejected, rejected
    finally:
        server.shutdown()

"""Check every stereo sample across a queued WAV transition through libmpv."""

import struct
import subprocess
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FRAME = struct.Struct("<hh")
SPLIT = 24013
TOTAL = SPLIT + 19117


def main():
    # Split a single deterministic ramp away from a decoder block boundary.
    expected = b"".join(FRAME.pack(i - 21000, 22000 - i) for i in range(TOTAL))
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        player = directory / "pcm"
        output = directory / "output.raw"
        tracks = [directory / "first.wav", directory / "second.wav"]
        cut = SPLIT * FRAME.size
        for path, data in zip(tracks, (expected[:cut], expected[cut:])):
            with wave.open(str(path), "wb") as track:
                track.setparams((2, 2, 48000, 0, "NONE", ""))
                track.writeframes(data)

        subprocess.run(["blood", "build", "examples.pcm.main", "-o", player],
                       cwd=ROOT, check=True)
        subprocess.run([player, output, *tracks], cwd=directory, timeout=15, check=True)
        actual = output.read_bytes()
        if len(actual) != len(expected):
            raise AssertionError(f"Expected {TOTAL} stereo frames, got "
                                 f"{len(actual)} bytes (expected {len(expected)})")
        for i, (got, want) in enumerate(zip(FRAME.iter_unpack(actual), FRAME.iter_unpack(expected))):
            if got != want:
                raise AssertionError(f"Frame {i} ({i - SPLIT:+d} from transition) "
                                     f"expected {want}, got {got}")
        print(f"Verified {TOTAL} stereo frames including the transition at frame {SPLIT}")


if __name__ == "__main__":
    main()

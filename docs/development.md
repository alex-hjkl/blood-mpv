# Development

Start with the [build requirements](../README.md#requirements). Integration
tests also use Python 3, Git, pkg-config and a POSIX shell. Run commands from
the repository root. See the [CI workflow](../.github/workflows/ci.yml) for
the macOS and Linux environments.

On Linux, prefer a system development package with client API 2.6. Blood
strips `CPATH` during compilation and some tests run without `LD_LIBRARY_PATH`.
Make sure the compiler can find `mpv/client.h`, the linker can find `libmpv.so`
and `ldconfig -p` lists `libmpv.so.2`. See the CI workflow for Linuxbrew setup
on a disposable runner.

## Quick checks

```sh
export BLOOD_NO_VERDICT_CACHE=1
blood check && blood lint
blood test --timeout 30
blood test --release --skip-tag fuzz --timeout 30
blood test --tag fuzz --fuzz 500
```

Native tests use real libmpv. Blood 0.0.26 runs the mutable `std.Tape`
fuzzer in the VM, so exclude `fuzz` from native-only runs.

## Integration tests

| Command | Checks |
| --- | --- |
| `sh tests/package.sh` | Install a local Git snapshot in a fresh consumer, check FFI permissions, compile documentation and reject invalid ownership or service use. |
| `sh tests/append.sh` | Start eight processes with 128 players each and verify immediate append leaves the queue unselected. |
| `sh tests/wakeup.sh` | Exercise concurrent reads, pipe saturation, descriptor cleanup and allocation failures in the C bridge. |
| `python3 tests/stream.py` | Serve authenticated HTTP locally, including ranges, redirects, missing files and cancellation. |
| `python3 tests/gapless.py` | Compare every PCM sample across two generated WAV files. |
| `sh tests/opengl.sh` | Render offscreen on macOS. Exit 77 means no suitable context was available. |

## Memory and concurrency

```sh
for mode in --asan --ubsan --tsan --guard --guard=underflow; do
    blood test "$mode" --skip-tag fuzz --timeout 30 || exit 1
done
sh tests/wakeup.sh -fsanitize=address,undefined
sh tests/wakeup.sh -fsanitize=thread
```

These flags instrument the test build. A prebuilt libmpv retains its original
build settings.

## Reproduce failures and run longer tests

```sh
export BLOOD_TEST_TIMEOUT_MS=120000
blood test --tag model --seeds 64
blood test --tag stress --seeds 128
blood test --tag fuzz --fuzz 30s
blood run examples.measure.main --release
```

Use `--seed N` for one model or stress case, or pass the reported token to
`blood test --replay TOKEN`. The nightly and manual workflows run the longer
campaign on both macOS and Linux.

[measure](../examples/measure.blood) times polling, position, metadata and
playlist reads on a paused track. Compare runs on the same machine. Allocation
counts cover the current Blood thread only.

## Development workflow

With Python 3 and [just](https://just.systems) installed, use `just setup`,
`just check`, `just test`, `just build` and `just ci`. Narrow tests with
`just test -k TEXT` or `just test --failed`. Run `just bench` for measurements.
From a sibling still-blood checkout, run `just local test mpv` to test saved edits.

`just upgrade-blood X.Y.Z` installs that toolchain, updates dependencies and
previews the bundled rewrites in a temporary copy. Review the diff before applying changes. Update workspace.blood,
the CI setup action and README together, then run `blood pkg update` and `just ci`.

## Release

Ordinary main pushes run Linux checks. Pull requests, manual runs and version
tags also run on macOS. When main and a version tag arrive together, a short
Linux job skips the branch build and leaves verification to the tag workflow.

1. Run `just bump X.Y.Z`. Review the manifest and installation example, then commit.
2. On clean main, run `just release`. It checks the version, runs local checks
   and tests, rejects an existing tag, then pushes main and the tag together.
   For a full local rehearsal use `just release-check`.
3. GitHub Actions verifies the tag on Linux and macOS. Only a successful
   matrix creates a GitHub draft with generated notes. Review it and select
   **Publish release**. The Git tag itself is visible immediately after the push.

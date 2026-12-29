set positional-arguments
set shell := ["bash", "-eu", "-o", "pipefail", "-c"]

default:
    @just --list

# Fetch pinned packages. Blood installs a missing pinned compiler.
setup:
    BLOOD_TOOLCHAIN_AUTO=1 blood pkg fetch
    just doctor

doctor:
    blood version
    git --version
    python3 --version
    clang --version
    pkg-config --modversion mpv

check:
    blood check
    blood lint

test *args:
    blood test --timeout 30 "$@"

dev:
    blood run --dev examples.inspect.main -- 'fixtures/a ; b.wav'

bench:
    blood run examples.measure.main --release

integration:
    sh tests/append.sh
    sh tests/wakeup.sh
    python3 tests/stream.py
    python3 tests/gapless.py
    sh tests/package.sh

sanitize:
    for mode in --asan --ubsan --tsan --guard --guard=underflow; do blood test "$mode" --skip-tag fuzz --timeout 30; done
    sh tests/wakeup.sh -fsanitize=address,undefined
    sh tests/wakeup.sh -fsanitize=thread

test-all: test
    blood test --release --skip-tag fuzz --timeout 30
    blood test --tag fuzz --fuzz 500

ci: versions check test-all integration

release-check: ci sanitize

version := `sed -n 's/^ *version: "\([^"]*\)"/\1/p' package.blood`

versions:
    @grep -Fq "setup-blood@v$(sed -n 's/.*toolchain: "\([^"]*\)".*/\1/p' workspace.blood)" .github/workflows/ci.yml
    @grep -Fq 'blood-mpv@v{{version}} ' README.md
    @if [[ "${GITHUB_REF_TYPE:-}" == tag ]]; then test "$GITHUB_REF_NAME" = "v{{version}}"; fi

# Update the package version and the installation example for review.
bump next:
    #!/usr/bin/env bash
    set -euo pipefail
    [[ "$1" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
    python3 - "$1" '{{version}}' <<'PY'
    from pathlib import Path
    import sys
    new, old = sys.argv[1:]
    changes = {}
    for file, pattern in [('package.blood', 'version: "{}"'), ('README.md', 'blood-mpv@v{} ')]:
        path = Path(file)
        text = path.read_text()
        if text.count(pattern.format(old)) != 1:
            sys.exit(f"Expected exactly one version marker in {file}")
        changes[path] = text.replace(pattern.format(old), pattern.format(new))
    for path, text in changes.items():
        path.write_text(text)
    PY
    just versions

# Publish the committed package version after the full local checks.
[confirm]
release: release-check
    #!/usr/bin/env bash
    set -euo pipefail
    [[ "$(git branch --show-current)" == main && -z "$(git status --porcelain)" ]] || {
        echo "Release requires a clean main branch" >&2
        exit 1
    }
    gh auth status
    tag='v{{version}}'
    if git show-ref --verify --quiet "refs/tags/$tag" || [[ -n "$(git ls-remote origin "refs/tags/$tag")" ]]; then
        echo "Tag $tag already exists" >&2
        exit 1
    fi
    git push --atomic origin HEAD:refs/heads/main "HEAD:refs/tags/$tag"
    git fetch origin "refs/tags/$tag:refs/tags/$tag"
    gh release create "$tag" --verify-tag --generate-notes --title "$tag"

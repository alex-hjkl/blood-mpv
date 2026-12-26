#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -pthread "$@" -Wall -Wextra -Werror tests/wakeup.c -I"$(pkg-config --variable=includedir mpv)" -L"$(pkg-config --variable=libdir mpv)" -lmpv -o "$tmp/wakeup"
"$tmp/wakeup"

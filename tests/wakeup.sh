#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for test in wakeup allocation; do
    cc -std=c11 -pthread "$@" -Wall -Wextra -Werror "tests/$test.c" -I"$(pkg-config --variable=includedir mpv)" -L"$(pkg-config --variable=libdir mpv)" -lmpv -o "$tmp/$test"
    "$tmp/$test"
done

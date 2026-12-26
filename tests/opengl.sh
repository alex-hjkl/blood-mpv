#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -Wall -Wextra -Werror tests/opengl.c -framework OpenGL \
    -I"$(pkg-config --variable=includedir mpv)" -L"$(pkg-config --variable=libdir mpv)" -lmpv -o "$tmp/opengl"
"$tmp/opengl"

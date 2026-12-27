#!/bin/sh
# CPU reference only. Does not automatically run real GPU tests.
set -eu
[ "$#" -ge 1 ] && [ "$#" -le 3 ] || {
    echo "Usage: sh run_cpu_reference.sh /absolute/CPU-only-icd.json [vulkan-include-dir] [loader-link-arg]" >&2; exit 2; }
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
icd=$1
case "$icd" in /*) ;; *) echo "Supply an absolute CPU-only ICD path" >&2; exit 2;; esac
[ -f "$icd" ] || exit 2
include=${2:-/usr/include}
loader=${3:--lvulkan}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -I"$include" "$here/visual-v2/tile_readback_v2.c" "$loader" -o "$tmp/visual"
cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -I"$include" "$here/mrt/mrt_readback.c" "$loader" -o "$tmp/mrt"
unset VK_ICD_FILENAMES VK_ADD_DRIVER_FILES
export VK_DRIVER_FILES="$icd" MESA_SHADER_CACHE_DISABLE=true LIBGL_ALWAYS_SOFTWARE=1
timeout 90 "$tmp/visual" --software
timeout 90 "$tmp/mrt" --software

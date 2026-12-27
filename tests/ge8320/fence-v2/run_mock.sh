#!/bin/sh
# Rebuild and test the patched source in a temporary copy. No device access.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cp "$repo/userspace/gpu/libt220gpu-vallas.c" "$tmp/candidate.c"
cp "$here/test_v2.c" "$tmp/"
cc -std=c11 -O2 -Wall -Wextra -Werror -DNEW_V2 -fsanitize=undefined -fno-sanitize-recover=all "$tmp/test_v2.c" -ldl -pthread -o "$tmp/test"
cc -std=c11 -O2 -Wall -Wextra -Werror -shared -fPIC "$tmp/candidate.c" -ldl -pthread -o "$tmp/candidate.so"
for mode in fast missing addfail timeout pollerr invalid interrupted hup syscallerr empty statuserror statusioctl statuszero statuslarge testonly modesettimeout multiplane singleplane replacement; do
    "$tmp/test" "$mode"
done
echo "19/19 v2 mock regressions passed"

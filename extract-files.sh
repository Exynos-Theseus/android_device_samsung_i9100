#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2026 Wilson Ying <wilson@exynos-theseus.org>
#
# Exynos Theseus: copy the Galaxy S II's proprietary files into vendor/samsung/i9100/proprietary/.
#
# usage: device/samsung/i9100/extract-files.sh <extraction output dir> [AOSP top]
#   <extraction output dir>: the Wi-Fi/Bluetooth firmware taken from the user's own stock firmware,
#   laid out as the left column of proprietary-files.txt, copied to the build machine.
#   Every file listed in proprietary-files.txt must exist; sha256 sums are written next to them.
set -euo pipefail
SRC=${1:?usage: $0 <extraction output dir> [AOSP top]}
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=${2:-$(cd "$HERE/../../.." && pwd)}
DST=$TOP/vendor/samsung/i9100/proprietary
[ -f "$TOP/vendor/samsung/i9100/i9100-vendor.mk" ] || { echo "ERROR: $TOP/vendor/samsung/i9100 is not checked out" >&2; exit 1; }
grep -v '^\s*#' "$HERE/proprietary-files.txt" | sed '/^\s*$/d' | while IFS=: read -r from to; do
	[ -f "$SRC/$from" ] || { echo "ERROR: missing $SRC/$from" >&2; exit 1; }
	mkdir -p "$DST/$(dirname "$to")"
	cp "$SRC/$from" "$DST/$to"
	echo "  $to"
done
(cd "$DST" && find . -type f ! -name SHA256SUMS | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
echo "done: $DST"

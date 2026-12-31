#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# The acceptance of a finished aircraft folder without X-Plane, at most ten minutes, then one table:
#   tools/bench/accept.sh "<aircraft folder>" [--wasm]
# --wasm: with FlyByWire's modules (A380XWasm), which only the owner's own aircraft has. All words: accept.py --help
exec python3 -B "$(dirname "$0")/accept.py" "$@"

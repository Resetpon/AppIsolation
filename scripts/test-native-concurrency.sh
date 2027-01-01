#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
CC_BIN="${CC:-cc}"
OUT="${TMPDIR:-/tmp}/appisolation-observed-event-concurrency-tests"

"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic -pthread \
  -I"$ROOT/native" \
  "$ROOT/native/observed_event_queue.c" \
  "$ROOT/native/observed_event_pipeline.c" \
  "$ROOT/tests/native/observed_event_queue_concurrency_tests.c" \
  -o "$OUT"
"$OUT"

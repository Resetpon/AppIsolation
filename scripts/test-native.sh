#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
CC_BIN="${CC:-cc}"
OUT="${TMPDIR:-/tmp}/appisolation-windows-probe-tests"

"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/tests/native/win32_shim" \
  -I"$ROOT/native" \
  "$ROOT/native/windows_probe.c" \
  "$ROOT/tests/native/windows_probe_tests.c" \
  -o "$OUT"
"$OUT"

FILE_OUT="${TMPDIR:-/tmp}/appisolation-file-identity-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/tests/native/win32_shim" \
  -I"$ROOT/native" \
  "$ROOT/native/file_identity.c" \
  "$ROOT/tests/native/file_identity_tests.c" \
  -o "$FILE_OUT"
"$FILE_OUT"

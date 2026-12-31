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

EVENT_OUT="${TMPDIR:-/tmp}/appisolation-observed-event-queue-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/native" \
  "$ROOT/native/observed_event_queue.c" \
  "$ROOT/tests/native/observed_event_queue_tests.c" \
  -o "$EVENT_OUT"
"$EVENT_OUT"

CORRELATION_OUT="${TMPDIR:-/tmp}/appisolation-process-event-correlation-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/native" \
  "$ROOT/native/process_event_correlation.c" \
  "$ROOT/tests/native/process_event_correlation_tests.c" \
  -o "$CORRELATION_OUT"
"$CORRELATION_OUT"

LIFECYCLE_OUT="${TMPDIR:-/tmp}/appisolation-source-lifecycle-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/native" \
  "$ROOT/native/source_lifecycle.c" \
  "$ROOT/tests/native/source_lifecycle_tests.c" \
  -o "$LIFECYCLE_OUT"
"$LIFECYCLE_OUT"

PIPELINE_OUT="${TMPDIR:-/tmp}/appisolation-observed-event-pipeline-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/native" \
  "$ROOT/native/observed_event_queue.c" \
  "$ROOT/native/observed_event_pipeline.c" \
  "$ROOT/tests/native/observed_event_pipeline_tests.c" \
  -o "$PIPELINE_OUT"
"$PIPELINE_OUT"

WMI_EVENT_OUT="${TMPDIR:-/tmp}/appisolation-wmi-process-event-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/native" \
  "$ROOT/native/wmi_process_event.c" \
  "$ROOT/tests/native/wmi_process_event_tests.c" \
  -o "$WMI_EVENT_OUT"
"$WMI_EVENT_OUT"

ETW_OUT="${TMPDIR:-/tmp}/appisolation-etw-access-probe-tests"
"$CC_BIN" \
  -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
  -I"$ROOT/tests/native/win32_shim" \
  -I"$ROOT/native" \
  "$ROOT/native/etw_access_probe.c" \
  "$ROOT/tests/native/etw_access_probe_tests.c" \
  -o "$ETW_OUT"
"$ETW_OUT"

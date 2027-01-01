#ifndef APPI_PROCESS_EVENT_CORRELATION_H
#define APPI_PROCESS_EVENT_CORRELATION_H

#include <stddef.h>
#include <stdint.h>

#include "observed_event_queue.h"
#include "process_inventory.h"

typedef enum ai_process_correlation_status {
    AI_PROCESS_CORRELATION_INVALID_ARGUMENT = 0u,
    AI_PROCESS_CORRELATION_VERIFIED = 1u,
    AI_PROCESS_CORRELATION_BEST_EFFORT = 2u,
    AI_PROCESS_CORRELATION_NOT_FOUND = 3u,
    AI_PROCESS_CORRELATION_AMBIGUOUS = 4u,
    AI_PROCESS_CORRELATION_PID_REUSED = 5u,
    AI_PROCESS_CORRELATION_INVALID_EVENT = 6u
} ai_process_correlation_status;

/*
 * Correlate a validated normalized event (process, file, registry or network)
 * against one bounded process snapshot. This function validates the common
 * event header and source/kind pairing; the caller must already have validated
 * the typed payload with ai_observed_event_validate.
 *
 * A verified match requires a non-zero process creation timestamp on both the
 * event and the process row, with exact equality. PID-only matches, or matches
 * where either timestamp is unavailable, are best-effort.
 *
 * row_index_out is set to SIZE_MAX on invalid, missing, ambiguous or PID-reused
 * results. Verified and best-effort matches return the matched row index.
 * Best-effort results must not be used as durable application-profile identity.
 * Duplicate PIDs in the supplied snapshot are always ambiguous.
 */
ai_process_correlation_status ai_process_correlate_event(
    ai_observed_event *event,
    const ai_process_record *records,
    size_t record_count,
    size_t *row_index_out
);

#endif

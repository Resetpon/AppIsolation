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
    AI_PROCESS_CORRELATION_PID_REUSED = 5u
} ai_process_correlation_status;

/*
 * Correlate one normalized event against one bounded process snapshot.
 *
 * A verified match requires a non-zero process creation timestamp on both the
 * event and the process row, with exact equality. PID-only matches are marked
 * best-effort and must not be used as durable application-profile identity.
 *
 * On every non-verified result, row_index_out is set to SIZE_MAX. A PID with
 * conflicting captured creation times is reported as PID_REUSED; duplicate
 * PIDs in the supplied snapshot are ambiguous and are never selected.
 */
ai_process_correlation_status ai_process_correlate_event(
    ai_observed_event *event,
    const ai_process_record *records,
    size_t record_count,
    size_t *row_index_out
);

#endif

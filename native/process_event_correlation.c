#include "process_event_correlation.h"

#include <stdint.h>

ai_process_correlation_status ai_process_correlate_event(
    ai_observed_event *event,
    const ai_process_record *records,
    size_t record_count,
    size_t *row_index_out
) {
    if (row_index_out != NULL) {
        *row_index_out = SIZE_MAX;
    }
    if (event == NULL || row_index_out == NULL
        || (record_count > 0u && records == NULL)
        || record_count > AI_PROCESS_MAX_ROWS) {
        if (event != NULL) {
            event->attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
        }
        return AI_PROCESS_CORRELATION_INVALID_ARGUMENT;
    }

    if (event->pid == 0u) {
        event->attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
        return AI_PROCESS_CORRELATION_NOT_FOUND;
    }

    size_t match_index = SIZE_MAX;
    size_t match_count = 0u;
    for (size_t i = 0u; i < record_count; ++i) {
        if (records[i].pid == event->pid) {
            match_index = i;
            ++match_count;
            if (match_count > 1u) {
                event->attribution = AI_EVENT_ATTRIBUTION_AMBIGUOUS;
                return AI_PROCESS_CORRELATION_AMBIGUOUS;
            }
        }
    }

    if (match_count == 0u) {
        event->attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
        return AI_PROCESS_CORRELATION_NOT_FOUND;
    }

    const ai_process_record *row = &records[match_index];
    if (event->process_creation_time_100ns != 0u
        && row->identity_status == AI_PROCESS_IDENTITY_CAPTURED
        && row->creation_time_100ns != 0u) {
        if (event->process_creation_time_100ns != row->creation_time_100ns) {
            event->attribution = AI_EVENT_ATTRIBUTION_AMBIGUOUS;
            return AI_PROCESS_CORRELATION_PID_REUSED;
        }
        event->attribution = AI_EVENT_ATTRIBUTION_VERIFIED;
        *row_index_out = match_index;
        return AI_PROCESS_CORRELATION_VERIFIED;
    }

    event->attribution = AI_EVENT_ATTRIBUTION_BEST_EFFORT;
    *row_index_out = match_index;
    return AI_PROCESS_CORRELATION_BEST_EFFORT;
}

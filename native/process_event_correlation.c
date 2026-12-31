#include "process_event_correlation.h"

#include <stdint.h>

static int ai_correlation_event_header_valid(const ai_observed_event *event) {
    if (event == NULL
        || event->schema_version != AI_OBSERVED_EVENT_SCHEMA_VERSION
        || event->source_session_id == 0u
        || event->source_sequence == 0u
        || event->observed_utc_100ns == 0u
        || event->observed_qpc == 0u
        || event->reserved != 0u
        || event->attribution > AI_EVENT_ATTRIBUTION_AMBIGUOUS
        || (event->flags & ~AI_EVENT_FLAG_MASK) != 0u) {
        return 0;
    }

    switch (event->kind) {
        case AI_EVENT_PROCESS_START:
        case AI_EVENT_PROCESS_STOP:
            return (event->source == AI_EVENT_SOURCE_PROCESS_ETW
                    || event->source == AI_EVENT_SOURCE_PROCESS_SNAPSHOT
                    || event->source == AI_EVENT_SOURCE_PROCESS_WMI)
                && event->payload_type == AI_EVENT_PAYLOAD_NONE
                && event->payload_length == 0u;
        case AI_EVENT_FILE_READ:
        case AI_EVENT_FILE_WRITE:
        case AI_EVENT_FILE_CREATE:
        case AI_EVENT_FILE_DELETE:
        case AI_EVENT_FILE_RENAME:
            return event->source == AI_EVENT_SOURCE_FILE_ETW
                && event->payload_type == AI_EVENT_PAYLOAD_UTF16_PATH
                && event->payload_length > 0u
                && event->payload_length <= AI_EVENT_MAX_PAYLOAD_BYTES
                && (event->payload_length & 1u) == 0u;
        case AI_EVENT_REGISTRY_CREATE_KEY:
        case AI_EVENT_REGISTRY_DELETE_KEY:
        case AI_EVENT_REGISTRY_SET_VALUE:
        case AI_EVENT_REGISTRY_DELETE_VALUE:
            return event->source == AI_EVENT_SOURCE_REGISTRY_ETW
                && event->payload_type == AI_EVENT_PAYLOAD_UTF16_PATH
                && event->payload_length > 0u
                && event->payload_length <= AI_EVENT_MAX_PAYLOAD_BYTES
                && (event->payload_length & 1u) == 0u;
        case AI_EVENT_NETWORK_CONNECT:
        case AI_EVENT_NETWORK_DISCONNECT:
            return event->source == AI_EVENT_SOURCE_NETWORK
                && event->payload_type == AI_EVENT_PAYLOAD_NETWORK_V1
                && event->payload_length == sizeof(ai_observed_network_payload_v1);
        default:
            return 0;
    }
}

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

    if (!ai_correlation_event_header_valid(event)) {
        event->attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
        return AI_PROCESS_CORRELATION_INVALID_EVENT;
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

#include "wmi_process_event.h"

#include <string.h>

ai_wmi_process_event_status ai_wmi_process_event_normalize(
    uint16_t kind,
    uint32_t process_id,
    uint32_t parent_process_id,
    int parent_process_id_available,
    uint64_t time_created_utc_100ns,
    uint64_t fallback_observed_utc_100ns,
    uint64_t observed_qpc,
    uint64_t source_session_id,
    uint64_t source_sequence,
    uint32_t exit_status,
    int exit_status_available,
    ai_observed_event *event_out
) {
    if (event_out == NULL) return AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT;
    memset(event_out, 0, sizeof(*event_out));

    if (kind != AI_EVENT_PROCESS_START && kind != AI_EVENT_PROCESS_STOP) {
        return AI_WMI_PROCESS_EVENT_INVALID_KIND;
    }
    if (process_id == 0u || source_session_id == 0u || source_sequence == 0u
        || observed_qpc == 0u) {
        return AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT;
    }
    if (time_created_utc_100ns == 0u && fallback_observed_utc_100ns == 0u) {
        return AI_WMI_PROCESS_EVENT_INVALID_TIMESTAMP;
    }

    event_out->schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event_out->kind = kind;
    event_out->source = AI_EVENT_SOURCE_PROCESS_WMI;
    event_out->source_session_id = source_session_id;
    event_out->source_event_id = 0u;
    event_out->source_sequence = source_sequence;
    event_out->observed_utc_100ns = time_created_utc_100ns != 0u
        ? time_created_utc_100ns : fallback_observed_utc_100ns;
    event_out->observed_qpc = observed_qpc;
    event_out->pid = process_id;
    event_out->parent_pid = parent_process_id;
    event_out->process_creation_time_100ns = 0u;
    event_out->attribution = AI_EVENT_ATTRIBUTION_BEST_EFFORT;
    event_out->flags = 0u;
    if (!parent_process_id_available || time_created_utc_100ns == 0u
        || (kind == AI_EVENT_PROCESS_STOP && !exit_status_available)) {
        event_out->flags |= AI_EVENT_FLAG_PARTIAL;
    }
    event_out->payload_type = AI_EVENT_PAYLOAD_NONE;
    event_out->payload_length = 0u;
    event_out->operation_status = kind == AI_EVENT_PROCESS_STOP && exit_status_available
        ? (int32_t)exit_status : 0;
    event_out->reserved = 0u;
    return AI_WMI_PROCESS_EVENT_OK;
}

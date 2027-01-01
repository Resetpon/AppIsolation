#ifndef APPI_WMI_PROCESS_EVENT_H
#define APPI_WMI_PROCESS_EVENT_H

#include "observed_event_queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ai_wmi_process_event_status {
    AI_WMI_PROCESS_EVENT_OK = 0u,
    AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT = 1u,
    AI_WMI_PROCESS_EVENT_INVALID_KIND = 2u,
    AI_WMI_PROCESS_EVENT_INVALID_TIMESTAMP = 3u
} ai_wmi_process_event_status;

/* Normalize one Win32_ProcessStartTrace / Win32_ProcessStopTrace record.
 * TIME_CREATED is UTC 100-ns ticks since 1601. A local observation timestamp
 * is used only when TIME_CREATED was absent, and the record is marked partial.
 * WMI does not supply the subject process creation FILETIME here, so identity
 * remains best-effort and process_creation_time_100ns is deliberately zero. */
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
);

#ifdef __cplusplus
}
#endif

#endif

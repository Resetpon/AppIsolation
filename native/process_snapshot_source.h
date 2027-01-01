#ifndef APPI_PROCESS_SNAPSHOT_SOURCE_H
#define APPI_PROCESS_SNAPSHOT_SOURCE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ai_process_snapshot_source_status {
    AI_PROCESS_SNAPSHOT_SOURCE_OK = 0u,
    AI_PROCESS_SNAPSHOT_SOURCE_INVALID_ARGUMENT = 1u,
    AI_PROCESS_SNAPSHOT_SOURCE_OUT_OF_MEMORY = 2u,
    AI_PROCESS_SNAPSHOT_SOURCE_TOO_MANY_INSTANCES = 3u,
    AI_PROCESS_SNAPSHOT_SOURCE_CREATE_EVENT_FAILED = 4u,
    AI_PROCESS_SNAPSHOT_SOURCE_CREATE_THREAD_FAILED = 5u,
    AI_PROCESS_SNAPSHOT_SOURCE_INVALID_HANDLE = 6u,
    AI_PROCESS_SNAPSHOT_SOURCE_WAIT_FAILED = 7u,
    AI_PROCESS_SNAPSHOT_SOURCE_STOP_TIMEOUT = 8u,
    AI_PROCESS_SNAPSHOT_SOURCE_ATOMICS_UNSUPPORTED = 9u,
    AI_PROCESS_SNAPSHOT_SOURCE_QUEUE_INVALID = 10u,
    AI_PROCESS_SNAPSHOT_SOURCE_COUNTER_EXHAUSTED = 11u
} ai_process_snapshot_source_status;

/* queue_handle must be a PROCESS_SNAPSHOT queue with this worker as its sole
 * producer. Interval is bounded to 500..60000 ms. Start returns after thread
 * creation; poll get_status for the first complete baseline and RUNNING state. */
ai_process_snapshot_source_status ai_process_snapshot_source_start(
    uint64_t queue_handle, uint32_t interval_ms, uint64_t *source_handle_out,
    uint32_t *win32_error_out
);

ai_process_snapshot_source_status ai_process_snapshot_source_get_status(
    uint64_t source_handle, uint32_t *state_out, uint32_t *win32_error_out,
    uint64_t *samples_completed_out, uint64_t *missed_samples_out,
    uint64_t *events_inferred_out, uint64_t *queue_dropped_out,
    uint64_t *last_success_utc_100ns_out, uint32_t *last_queue_status_out
);

/* A timeout leaves the source handle and queue valid; retry stop. The caller
 * owns the queue and may drain/destroy it only after stop returns OK. */
ai_process_snapshot_source_status ai_process_snapshot_source_stop(
    uint64_t source_handle, uint32_t timeout_ms, uint32_t *win32_error_out
);

#ifdef __cplusplus
}
#endif
#endif

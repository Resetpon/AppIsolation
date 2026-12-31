#ifndef APPI_WMI_PROCESS_SOURCE_H
#define APPI_WMI_PROCESS_SOURCE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Controller API contract: start/get_status/stop calls must be serialized on
 * one controller thread. The worker communicates through atomics and the
 * queue; it never resolves or frees source handles. Do not call get_status
 * concurrently with stop, and do not destroy the queue until stop succeeds. */
typedef enum ai_wmi_process_source_status {
    AI_WMI_SOURCE_OK = 0u,
    AI_WMI_SOURCE_INVALID_ARGUMENT = 1u,
    AI_WMI_SOURCE_OUT_OF_MEMORY = 2u,
    AI_WMI_SOURCE_TOO_MANY_INSTANCES = 3u,
    AI_WMI_SOURCE_CREATE_EVENT_FAILED = 4u,
    AI_WMI_SOURCE_CREATE_THREAD_FAILED = 5u,
    AI_WMI_SOURCE_INVALID_HANDLE = 6u,
    AI_WMI_SOURCE_WAIT_FAILED = 7u,
    AI_WMI_SOURCE_STOP_TIMEOUT = 8u,
    AI_WMI_SOURCE_ATOMICS_UNSUPPORTED = 9u,
    AI_WMI_SOURCE_QUEUE_INVALID = 10u
} ai_wmi_process_source_status;

/* Start a dedicated COM MTA worker that subscribes to
 * Win32_ProcessStartTrace and Win32_ProcessStopTrace in ROOT\CIMV2.
 * queue_handle must refer to a PROCESS_WMI SPSC queue whose only producer is
 * this worker and whose consumer is the controller/UI thread.
 *
 * Start returns after thread creation, not after WMI subscription succeeds.
 * Poll get_status() for STARTING/RUNNING/DEGRADED/FAILED. No elevation,
 * privilege adjustment, service installation or policy change is performed. */
ai_wmi_process_source_status ai_wmi_process_source_start(
    uint64_t queue_handle,
    uint64_t *source_handle_out,
    uint32_t *win32_error_out,
    int32_t *hresult_out
);

/* Read-only status/counters. All output pointers are required. */
ai_wmi_process_source_status ai_wmi_process_source_get_status(
    uint64_t source_handle,
    uint32_t *state_out,
    uint32_t *win32_error_out,
    int32_t *hresult_out,
    uint64_t *events_seen_out,
    uint64_t *malformed_events_out,
    uint64_t *queue_dropped_out,
    uint32_t *last_queue_status_out
);

/* Signal the worker and wait for it to leave COM and release both WMI
 * enumerators. On timeout, the source handle remains valid so stop can be
 * retried; its queue must not be destroyed while the worker is alive.
 * On success, the worker is joined and the source handle is invalidated.
 * The caller still owns queue_handle and must drain/destroy it separately. */
ai_wmi_process_source_status ai_wmi_process_source_stop(
    uint64_t source_handle,
    uint32_t timeout_ms,
    uint32_t *win32_error_out,
    int32_t *hresult_out
);

#ifdef __cplusplus
}
#endif

#endif

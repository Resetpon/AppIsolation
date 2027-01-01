#ifndef APPI_OBSERVED_EVENT_PIPELINE_H
#define APPI_OBSERVED_EVENT_PIPELINE_H

#include "observed_event_queue.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AI_EVENT_PIPELINE_MAX_CONTEXTS 4u

typedef enum ai_event_pipeline_status {
    AI_EVENT_PIPELINE_OK = 0u,
    AI_EVENT_PIPELINE_INVALID_ARGUMENT = 1u,
    AI_EVENT_PIPELINE_OUT_OF_MEMORY = 2u,
    AI_EVENT_PIPELINE_TOO_MANY_CONTEXTS = 3u,
    AI_EVENT_PIPELINE_QUEUE_INIT_FAILED = 4u,
    AI_EVENT_PIPELINE_INVALID_HANDLE = 5u,
    AI_EVENT_PIPELINE_ATOMICS_UNSUPPORTED = 6u
} ai_event_pipeline_status;

/* The returned 64-bit value is an opaque token, never a pointer, and stale
 * tokens are rejected. It is process-local and not a persistent identifier.
 * Create/destroy belong to the controller thread. Before destroy, the caller
 * MUST stop and join the queue's producer and stop its consumer. Destroy also
 * discards any records that were not drained. Exactly one producer and one
 * consumer may use each handle. */
uint64_t ai_event_pipeline_create(
    uint32_t source,
    uint64_t source_session_id,
    uint32_t record_capacity,
    uint32_t storage_capacity,
    uint32_t *status_out
);

ai_event_pipeline_status ai_event_pipeline_destroy(uint64_t handle);

ai_event_queue_status ai_event_pipeline_push(
    uint64_t handle,
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length
);

ai_event_queue_status ai_event_pipeline_pop_batch(
    uint64_t handle,
    ai_observed_event *events_out,
    size_t event_capacity,
    void *payload_storage,
    size_t payload_capacity,
    size_t *event_count_out,
    size_t *payload_bytes_out
);

ai_event_pipeline_status ai_event_pipeline_get_metrics(
    uint64_t handle,
    ai_event_queue_metrics *metrics_out
);

ai_event_pipeline_status ai_event_pipeline_get_identity(
    uint64_t handle,
    uint32_t *source_out,
    uint64_t *source_session_id_out
);

#ifdef __cplusplus
}
#endif

#endif

#include "observed_event_pipeline.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <stdint.h>

#define AI_EVENT_PIPELINE_MAGIC UINT64_C(0x41504950454C494E)

typedef struct ai_event_pipeline_context {
    uint64_t magic;
    ai_event_queue queue;
    ai_event_queue_slot *slots;
    uint8_t *storage;
} ai_event_pipeline_context;

static atomic_uint ai_event_pipeline_active_contexts = ATOMIC_VAR_INIT(0u);

static int ai_event_pipeline_reserve_context(void) {
    unsigned current = atomic_load_explicit(
        &ai_event_pipeline_active_contexts, memory_order_relaxed
    );
    while (current < AI_EVENT_PIPELINE_MAX_CONTEXTS) {
        if (atomic_compare_exchange_weak_explicit(
            &ai_event_pipeline_active_contexts, &current, current + 1u,
            memory_order_acq_rel, memory_order_relaxed
        )) {
            return 1;
        }
    }
    return 0;
}

static void ai_event_pipeline_release_context(void) {
    (void)atomic_fetch_sub_explicit(
        &ai_event_pipeline_active_contexts, 1u, memory_order_release
    );
}

/* Handles are created internally and must not be forged or reused after destroy.
 * Destroy is forbidden until the producer and consumer have both stopped. */
static ai_event_pipeline_context *ai_event_pipeline_resolve(uint64_t handle) {
    if (handle == 0u || sizeof(uintptr_t) > sizeof(uint64_t)) return NULL;
    ai_event_pipeline_context *context =
        (ai_event_pipeline_context *)(uintptr_t)handle;
    if (context->magic != AI_EVENT_PIPELINE_MAGIC) return NULL;
    return context;
}

uint64_t ai_event_pipeline_create(
    uint32_t source,
    uint64_t source_session_id,
    uint32_t record_capacity,
    uint32_t storage_capacity,
    uint32_t *status_out
) {
    if (status_out != NULL) *status_out = AI_EVENT_PIPELINE_INVALID_ARGUMENT;
    if (status_out == NULL || source_session_id == 0u
        || record_capacity == 0u || record_capacity > AI_EVENT_QUEUE_MAX_RECORDS
        || storage_capacity < sizeof(ai_observed_event)
        || storage_capacity > AI_EVENT_QUEUE_MAX_BYTES) {
        return 0u;
    }

    if (!ai_event_pipeline_reserve_context()) {
        *status_out = AI_EVENT_PIPELINE_TOO_MANY_CONTEXTS;
        return 0u;
    }

    ai_event_pipeline_context *context =
        (ai_event_pipeline_context *)calloc(1u, sizeof(*context));
    if (context == NULL) {
        ai_event_pipeline_release_context();
        *status_out = AI_EVENT_PIPELINE_OUT_OF_MEMORY;
        return 0u;
    }

    context->slots = (ai_event_queue_slot *)calloc(
        (size_t)record_capacity, sizeof(*context->slots)
    );
    context->storage = (uint8_t *)malloc((size_t)storage_capacity);
    if (context->slots == NULL || context->storage == NULL) {
        free(context->storage);
        free(context->slots);
        free(context);
        ai_event_pipeline_release_context();
        *status_out = AI_EVENT_PIPELINE_OUT_OF_MEMORY;
        return 0u;
    }

    const ai_event_queue_status queue_status = ai_event_queue_init(
        &context->queue,
        context->slots,
        record_capacity,
        context->storage,
        storage_capacity,
        source,
        source_session_id
    );
    if (queue_status != AI_EVENT_QUEUE_OK) {
        free(context->storage);
        free(context->slots);
        free(context);
        ai_event_pipeline_release_context();
        *status_out = AI_EVENT_PIPELINE_QUEUE_INIT_FAILED;
        return 0u;
    }

    context->magic = AI_EVENT_PIPELINE_MAGIC;
    *status_out = AI_EVENT_PIPELINE_OK;
    return (uint64_t)(uintptr_t)context;
}

ai_event_pipeline_status ai_event_pipeline_destroy(uint64_t handle) {
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle);
    if (context == NULL) return AI_EVENT_PIPELINE_INVALID_HANDLE;

    /* The API contract requires the producer/consumer to be stopped first. */
    context->magic = 0u;
    context->queue.initialized = 0u;
    free(context->storage);
    free(context->slots);
    free(context);
    ai_event_pipeline_release_context();
    return AI_EVENT_PIPELINE_OK;
}

ai_event_queue_status ai_event_pipeline_push(
    uint64_t handle,
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length
) {
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle);
    if (context == NULL) return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    return ai_event_queue_push(&context->queue, event, payload, payload_length);
}

ai_event_queue_status ai_event_pipeline_pop_batch(
    uint64_t handle,
    ai_observed_event *events_out,
    size_t event_capacity,
    void *payload_storage,
    size_t payload_capacity,
    size_t *event_count_out,
    size_t *payload_bytes_out
) {
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle);
    if (context == NULL) {
        if (event_count_out != NULL) *event_count_out = 0u;
        if (payload_bytes_out != NULL) *payload_bytes_out = 0u;
        return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    }
    return ai_event_queue_pop_batch(
        &context->queue,
        events_out,
        event_capacity,
        payload_storage,
        payload_capacity,
        event_count_out,
        payload_bytes_out
    );
}

ai_event_pipeline_status ai_event_pipeline_get_metrics(
    uint64_t handle,
    ai_event_queue_metrics *metrics_out
) {
    if (metrics_out == NULL) return AI_EVENT_PIPELINE_INVALID_ARGUMENT;
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle);
    if (context == NULL) {
        *metrics_out = (ai_event_queue_metrics){0};
        return AI_EVENT_PIPELINE_INVALID_HANDLE;
    }
    ai_event_queue_get_metrics(&context->queue, metrics_out);
    return AI_EVENT_PIPELINE_OK;
}

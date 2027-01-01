#include "observed_event_pipeline.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <stdint.h>

#define AI_EVENT_PIPELINE_RESERVED_HANDLE UINT64_MAX

typedef struct ai_event_pipeline_context {
    ai_event_queue queue;
    ai_event_queue_slot *slots;
    uint8_t *storage;
} ai_event_pipeline_context;

/* Registry lookups keep opaque handles independent from allocation addresses.
 * Create/destroy are serialized on the controller thread; producer/consumer
 * operations only read the published registry entry. */
static atomic_uint_fast64_t ai_event_pipeline_handles[AI_EVENT_PIPELINE_MAX_CONTEXTS] = {
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u),
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u)
};
static _Atomic(uintptr_t) ai_event_pipeline_contexts[AI_EVENT_PIPELINE_MAX_CONTEXTS] = {
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u),
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u)
};
static atomic_uint_fast64_t ai_event_pipeline_next_handle = ATOMIC_VAR_INIT(1u);

static int ai_event_pipeline_source_is_valid(uint32_t source) {
    switch (source) {
        case AI_EVENT_SOURCE_PROCESS_ETW:
        case AI_EVENT_SOURCE_FILE_ETW:
        case AI_EVENT_SOURCE_REGISTRY_ETW:
        case AI_EVENT_SOURCE_NETWORK:
        case AI_EVENT_SOURCE_PROCESS_SNAPSHOT:
        case AI_EVENT_SOURCE_PROCESS_WMI:
            return 1;
        default:
            return 0;
    }
}

static uint64_t ai_event_pipeline_allocate_handle(void) {
    uint_fast64_t current = atomic_load_explicit(
        &ai_event_pipeline_next_handle, memory_order_relaxed
    );
    while (current < (uint_fast64_t)AI_EVENT_PIPELINE_RESERVED_HANDLE) {
        if (atomic_compare_exchange_weak_explicit(
            &ai_event_pipeline_next_handle, &current, current + 1u,
            memory_order_relaxed, memory_order_relaxed
        )) {
            return (uint64_t)current;
        }
    }
    return 0u;
}

static size_t ai_event_pipeline_reserve_slot(void) {
    for (size_t index = 0u; index < AI_EVENT_PIPELINE_MAX_CONTEXTS; ++index) {
        uint_fast64_t expected = 0u;
        if (atomic_compare_exchange_strong_explicit(
            &ai_event_pipeline_handles[index],
            &expected,
            (uint_fast64_t)AI_EVENT_PIPELINE_RESERVED_HANDLE,
            memory_order_acq_rel,
            memory_order_relaxed
        )) {
            return index;
        }
    }
    return AI_EVENT_PIPELINE_MAX_CONTEXTS;
}

static void ai_event_pipeline_release_reserved_slot(size_t index) {
    atomic_store_explicit(&ai_event_pipeline_contexts[index], (uintptr_t)0u, memory_order_relaxed);
    atomic_store_explicit(&ai_event_pipeline_handles[index], 0u, memory_order_release);
}

static ai_event_pipeline_context *ai_event_pipeline_resolve(
    uint64_t handle, size_t *slot_out
) {
    if (handle == 0u || handle == AI_EVENT_PIPELINE_RESERVED_HANDLE) return NULL;
    for (size_t index = 0u; index < AI_EVENT_PIPELINE_MAX_CONTEXTS; ++index) {
        const uint_fast64_t published_handle = atomic_load_explicit(
            &ai_event_pipeline_handles[index], memory_order_acquire
        );
        if (published_handle == (uint_fast64_t)handle) {
            const uintptr_t address = atomic_load_explicit(
                &ai_event_pipeline_contexts[index], memory_order_acquire
            );
            if (address == (uintptr_t)0u) return NULL;
            if (slot_out != NULL) *slot_out = index;
            return (ai_event_pipeline_context *)address;
        }
    }
    return NULL;
}

uint64_t ai_event_pipeline_create(
    uint32_t source,
    uint64_t source_session_id,
    uint32_t record_capacity,
    uint32_t storage_capacity,
    uint32_t *status_out
) {
    if (status_out != NULL) *status_out = AI_EVENT_PIPELINE_INVALID_ARGUMENT;
    if (status_out == NULL || !ai_event_pipeline_source_is_valid(source)
        || source_session_id == 0u
        || record_capacity == 0u || record_capacity > AI_EVENT_QUEUE_MAX_RECORDS
        || storage_capacity < sizeof(ai_observed_event)
        || storage_capacity > AI_EVENT_QUEUE_MAX_BYTES) {
        return 0u;
    }
    if (!atomic_is_lock_free(&ai_event_pipeline_handles[0])
        || !atomic_is_lock_free(&ai_event_pipeline_contexts[0])) {
        *status_out = AI_EVENT_PIPELINE_ATOMICS_UNSUPPORTED;
        return 0u;
    }

    const size_t slot_index = ai_event_pipeline_reserve_slot();
    if (slot_index == AI_EVENT_PIPELINE_MAX_CONTEXTS) {
        *status_out = AI_EVENT_PIPELINE_TOO_MANY_CONTEXTS;
        return 0u;
    }

    ai_event_pipeline_context *context =
        (ai_event_pipeline_context *)calloc(1u, sizeof(*context));
    if (context == NULL) {
        ai_event_pipeline_release_reserved_slot(slot_index);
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
        ai_event_pipeline_release_reserved_slot(slot_index);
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
        ai_event_pipeline_release_reserved_slot(slot_index);
        *status_out = AI_EVENT_PIPELINE_QUEUE_INIT_FAILED;
        return 0u;
    }

    const uint64_t handle = ai_event_pipeline_allocate_handle();
    if (handle == 0u) {
        free(context->storage);
        free(context->slots);
        free(context);
        ai_event_pipeline_release_reserved_slot(slot_index);
        *status_out = AI_EVENT_PIPELINE_OUT_OF_MEMORY;
        return 0u;
    }

    atomic_store_explicit(
        &ai_event_pipeline_contexts[slot_index], (uintptr_t)context, memory_order_relaxed
    );
    atomic_store_explicit(
        &ai_event_pipeline_handles[slot_index], (uint_fast64_t)handle, memory_order_release
    );
    *status_out = AI_EVENT_PIPELINE_OK;
    return handle;
}

ai_event_pipeline_status ai_event_pipeline_destroy(uint64_t handle) {
    size_t slot_index = AI_EVENT_PIPELINE_MAX_CONTEXTS;
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle, &slot_index);
    if (context == NULL) return AI_EVENT_PIPELINE_INVALID_HANDLE;

    /* The caller must have stopped/joined the producer and stopped the consumer. */
    atomic_store_explicit(&ai_event_pipeline_handles[slot_index], 0u, memory_order_release);
    atomic_store_explicit(&ai_event_pipeline_contexts[slot_index], (uintptr_t)0u, memory_order_release);
    free(context->storage);
    free(context->slots);
    free(context);
    return AI_EVENT_PIPELINE_OK;
}

ai_event_queue_status ai_event_pipeline_push(
    uint64_t handle,
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length
) {
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle, NULL);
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
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle, NULL);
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
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle, NULL);
    if (context == NULL) {
        *metrics_out = (ai_event_queue_metrics){0};
        return AI_EVENT_PIPELINE_INVALID_HANDLE;
    }
    ai_event_queue_get_metrics(&context->queue, metrics_out);
    return AI_EVENT_PIPELINE_OK;
}

ai_event_pipeline_status ai_event_pipeline_get_identity(
    uint64_t handle,
    uint32_t *source_out,
    uint64_t *source_session_id_out
) {
    if (source_out == NULL || source_session_id_out == NULL) {
        return AI_EVENT_PIPELINE_INVALID_ARGUMENT;
    }
    *source_out = 0u;
    *source_session_id_out = 0u;
    ai_event_pipeline_context *context = ai_event_pipeline_resolve(handle, NULL);
    if (context == NULL) return AI_EVENT_PIPELINE_INVALID_HANDLE;
    *source_out = context->queue.source;
    *source_session_id_out = context->queue.source_session_id;
    return AI_EVENT_PIPELINE_OK;
}

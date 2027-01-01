#define WIN32_LEAN_AND_MEAN
#include "process_snapshot_source.h"

#include "process_inventory.h"
#include "observed_event_pipeline.h"
#include "source_lifecycle.h"

#include <windows.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES 2u
#define AI_PROCESS_SNAPSHOT_SOURCE_RESERVED_HANDLE UINT64_MAX
#define AI_PROCESS_SNAPSHOT_DEFAULT_STOP_MS 5000u
#define AI_PROCESS_SNAPSHOT_QUEUE_RECORDS 1024u
#define AI_PROCESS_SNAPSHOT_QUEUE_BYTES (1024u * 1024u)

typedef struct ai_process_snapshot_source_context {
    uint64_t queue_handle;
    uint64_t session_id;
    uint32_t interval_ms;
    HANDLE stop_event;
    HANDLE thread;
    ai_process_record *previous;
    ai_process_record *current;
    ai_process_event *events;
    atomic_uint state;
    atomic_uint win32_error;
    atomic_uint last_queue_status;
    atomic_uint_fast64_t samples_completed;
    atomic_uint_fast64_t missed_samples;
    atomic_uint_fast64_t events_inferred;
    atomic_uint_fast64_t queue_dropped;
    atomic_uint_fast64_t last_success_utc_100ns;
    uint64_t sequence; /* Worker-owned; never reset within a session. */
    uint32_t source_loss_pending; /* Worker-owned. */
} ai_process_snapshot_source_context;

static atomic_uint_fast64_t ai_ps_handles[AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES] = {
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u)
};
static _Atomic(uintptr_t) ai_ps_contexts[AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES] = {
    ATOMIC_VAR_INIT((uintptr_t)0u), ATOMIC_VAR_INIT((uintptr_t)0u)
};
static atomic_uint_fast64_t ai_ps_next_handle = ATOMIC_VAR_INIT(1u);
static atomic_uint ai_ps_atexit_registered = ATOMIC_VAR_INIT(0u);

static void ai_ps_cleanup_all(void);

static int ai_ps_register_atexit(void) {
    unsigned expected = 0u;
    if (atomic_compare_exchange_strong_explicit(
        &ai_ps_atexit_registered, &expected, 1u,
        memory_order_acq_rel, memory_order_relaxed
    )) {
        if (atexit(ai_ps_cleanup_all) != 0) {
            atomic_store_explicit(&ai_ps_atexit_registered, 0u, memory_order_release);
            return 0;
        }
    }
    return 1;
}

static uint64_t ai_ps_allocate_handle(void) {
    uint_fast64_t current = atomic_load_explicit(&ai_ps_next_handle, memory_order_relaxed);
    while (current < (uint_fast64_t)AI_PROCESS_SNAPSHOT_SOURCE_RESERVED_HANDLE) {
        if (atomic_compare_exchange_weak_explicit(
            &ai_ps_next_handle, &current, current + 1u,
            memory_order_relaxed, memory_order_relaxed
        )) return (uint64_t)current;
    }
    return 0u;
}

static size_t ai_ps_reserve_slot(void) {
    for (size_t i = 0u; i < AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES; ++i) {
        uint_fast64_t expected = 0u;
        if (atomic_compare_exchange_strong_explicit(
            &ai_ps_handles[i], &expected,
            (uint_fast64_t)AI_PROCESS_SNAPSHOT_SOURCE_RESERVED_HANDLE,
            memory_order_acq_rel, memory_order_relaxed
        )) return i;
    }
    return AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES;
}

static void ai_ps_release_slot(size_t index) {
    atomic_store_explicit(&ai_ps_contexts[index], (uintptr_t)0u, memory_order_relaxed);
    atomic_store_explicit(&ai_ps_handles[index], 0u, memory_order_release);
}

static ai_process_snapshot_source_context *ai_ps_resolve(uint64_t handle, size_t *slot_out) {
    if (handle == 0u || handle == AI_PROCESS_SNAPSHOT_SOURCE_RESERVED_HANDLE) return NULL;
    for (size_t i = 0u; i < AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES; ++i) {
        if (atomic_load_explicit(&ai_ps_handles[i], memory_order_acquire) == handle) {
            const uintptr_t address = atomic_load_explicit(&ai_ps_contexts[i], memory_order_acquire);
            if (address == (uintptr_t)0u) return NULL;
            if (slot_out != NULL) *slot_out = i;
            return (ai_process_snapshot_source_context *)address;
        }
    }
    return NULL;
}

static void ai_ps_store_error(ai_process_snapshot_source_context *context, DWORD error) {
    atomic_store_explicit(&context->win32_error, error, memory_order_relaxed);
    atomic_store_explicit(&context->state, AI_SOURCE_DEGRADED, memory_order_release);
}

static uint64_t ai_ps_filetime_now(void) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ((uint64_t)now.dwHighDateTime << 32u) | (uint64_t)now.dwLowDateTime;
}

static int ai_ps_emit(
    ai_process_snapshot_source_context *context,
    const ai_process_event *process_event
) {
    if (context->sequence == UINT64_MAX) return 0;
    ai_observed_event event;
    ZeroMemory(&event, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = (uint16_t)process_event->type;
    event.source = AI_EVENT_SOURCE_PROCESS_SNAPSHOT;
    event.source_session_id = context->session_id;
    event.source_sequence = ++context->sequence;
    event.observed_utc_100ns = process_event->detected_at_utc_100ns;
    event.observed_qpc = process_event->detected_qpc;
    if (event.observed_qpc == 0u) {
        LARGE_INTEGER qpc;
        if (QueryPerformanceCounter(&qpc) && qpc.QuadPart > 0) event.observed_qpc = (uint64_t)qpc.QuadPart;
    }
    event.pid = process_event->pid;
    event.parent_pid = process_event->parent_pid;
    event.process_creation_time_100ns =
        process_event->identity_status == AI_PROCESS_IDENTITY_CAPTURED
            ? process_event->creation_time_100ns : 0u;
    event.attribution = event.process_creation_time_100ns != 0u
        ? AI_EVENT_ATTRIBUTION_VERIFIED : AI_EVENT_ATTRIBUTION_BEST_EFFORT;
    event.flags = process_event->identity_status == AI_PROCESS_IDENTITY_CAPTURED
        ? 0u : AI_EVENT_FLAG_PARTIAL;
    if (context->source_loss_pending) event.flags |= AI_EVENT_FLAG_SOURCE_LOSS;
    event.payload_type = AI_EVENT_PAYLOAD_NONE;
    event.payload_length = 0u;

    const ai_event_queue_status status =
        ai_event_pipeline_push(context->queue_handle, &event, NULL, 0u);
    atomic_store_explicit(&context->last_queue_status, (uint32_t)status, memory_order_relaxed);
    if (status != AI_EVENT_QUEUE_OK) {
        atomic_fetch_add_explicit(&context->queue_dropped, 1u, memory_order_relaxed);
        context->source_loss_pending = 1u;
        return 0;
    }
    context->source_loss_pending = 0u;
    return 1;
}

static DWORD WINAPI ai_ps_worker(LPVOID parameter) {
    ai_process_snapshot_source_context *context = (ai_process_snapshot_source_context *)parameter;
    uint32_t baseline_count = 0u;
    int baseline_valid = 0;

    while (WaitForSingleObject(context->stop_event, 0u) == WAIT_TIMEOUT) {
        const uint32_t current_count = ai_process_snapshot(
            context->current, AI_PROCESS_MAX_ROWS
        );
        if (current_count == UINT32_MAX || current_count > AI_PROCESS_MAX_ROWS) {
            atomic_fetch_add_explicit(&context->missed_samples, 1u, memory_order_relaxed);
            context->source_loss_pending = 1u;
            ai_ps_store_error(context, current_count == UINT32_MAX ? ERROR_GEN_FAILURE : ERROR_BUFFER_OVERFLOW);
        } else if (!baseline_valid) {
            memcpy(context->previous, context->current,
                (size_t)current_count * sizeof(ai_process_record));
            baseline_count = current_count;
            baseline_valid = 1;
            atomic_store_explicit(&context->state, AI_SOURCE_RUNNING, memory_order_release);
            atomic_fetch_add_explicit(&context->samples_completed, 1u, memory_order_relaxed);
            atomic_store_explicit(&context->last_success_utc_100ns, ai_ps_filetime_now(), memory_order_relaxed);
            atomic_store_explicit(&context->win32_error, ERROR_SUCCESS, memory_order_relaxed);
        } else {
            uint32_t dropped = 0u;
            const uint32_t event_count = ai_process_diff(
                context->previous, AI_PROCESS_MAX_ROWS, baseline_count,
                context->current, AI_PROCESS_MAX_ROWS, current_count,
                context->events, AI_PROCESS_EVENT_MAX, &dropped
            );
            if (event_count == UINT32_MAX) {
                atomic_fetch_add_explicit(&context->missed_samples, 1u, memory_order_relaxed);
                context->source_loss_pending = 1u;
                ai_ps_store_error(context, ERROR_INVALID_DATA);
            } else {
                int push_failed = 0;
                atomic_fetch_add_explicit(
                    &context->events_inferred, (uint64_t)event_count + (uint64_t)dropped,
                    memory_order_relaxed
                );
                if (dropped != 0u) context->source_loss_pending = 1u;
                for (uint32_t i = 0u; i < event_count; ++i) {
                    if (!ai_ps_emit(context, &context->events[i])) {
                        push_failed = 1;
                        if (context->sequence == UINT64_MAX) {
                            ai_ps_store_error(context, ERROR_ARITHMETIC_OVERFLOW);
                            SetEvent(context->stop_event);
                            break;
                        }
                    }
                }
                if (dropped != 0u) {
                    atomic_fetch_add_explicit(&context->missed_samples, 1u, memory_order_relaxed);
                }
                memcpy(context->previous, context->current,
                    (size_t)current_count * sizeof(ai_process_record));
                baseline_count = current_count;
                atomic_fetch_add_explicit(&context->samples_completed, 1u, memory_order_relaxed);
                atomic_store_explicit(&context->last_success_utc_100ns, ai_ps_filetime_now(), memory_order_relaxed);
                if (push_failed || dropped != 0u) {
                    atomic_store_explicit(&context->state, AI_SOURCE_DEGRADED, memory_order_release);
                } else {
                    atomic_store_explicit(&context->state, AI_SOURCE_RUNNING, memory_order_release);
                    atomic_store_explicit(&context->win32_error, ERROR_SUCCESS, memory_order_relaxed);
                }
            }
        }
        if (WaitForSingleObject(context->stop_event, context->interval_ms) != WAIT_TIMEOUT) break;
    }

    atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
    return 0u;
}

static void ai_ps_remove_context(size_t index, ai_process_snapshot_source_context *context) {
    atomic_store_explicit(&ai_ps_handles[index], 0u, memory_order_release);
    atomic_store_explicit(&ai_ps_contexts[index], (uintptr_t)0u, memory_order_release);
    if (context->thread != NULL) CloseHandle(context->thread);
    if (context->stop_event != NULL) CloseHandle(context->stop_event);
    free(context->events);
    free(context->current);
    free(context->previous);
    free(context);
}

ai_process_snapshot_source_status ai_process_snapshot_source_start(
    uint64_t queue_handle, uint32_t interval_ms, uint64_t *source_handle_out,
    uint32_t *win32_error_out
) {
    if (source_handle_out != NULL) *source_handle_out = 0u;
    if (win32_error_out != NULL) *win32_error_out = 0u;
    if (source_handle_out == NULL || win32_error_out == NULL || queue_handle == 0u
        || interval_ms < 500u || interval_ms > 60000u) {
        return AI_PROCESS_SNAPSHOT_SOURCE_INVALID_ARGUMENT;
    }
    if (!atomic_is_lock_free(&ai_ps_handles[0]) || !atomic_is_lock_free(&ai_ps_contexts[0])
        || !ai_ps_register_atexit()) return AI_PROCESS_SNAPSHOT_SOURCE_ATOMICS_UNSUPPORTED;

    uint32_t queue_source = 0u;
    uint64_t session_id = 0u;
    if (ai_event_pipeline_get_identity(queue_handle, &queue_source, &session_id)
        != AI_EVENT_PIPELINE_OK || queue_source != AI_EVENT_SOURCE_PROCESS_SNAPSHOT
        || session_id == 0u) return AI_PROCESS_SNAPSHOT_SOURCE_QUEUE_INVALID;

    const size_t index = ai_ps_reserve_slot();
    if (index == AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES) return AI_PROCESS_SNAPSHOT_SOURCE_TOO_MANY_INSTANCES;

    ai_process_snapshot_source_context *context =
        (ai_process_snapshot_source_context *)calloc(1u, sizeof(*context));
    if (context == NULL) { ai_ps_release_slot(index); return AI_PROCESS_SNAPSHOT_SOURCE_OUT_OF_MEMORY; }
    context->queue_handle = queue_handle;
    context->session_id = session_id;
    context->interval_ms = interval_ms;
    context->previous = (ai_process_record *)calloc(AI_PROCESS_MAX_ROWS, sizeof(ai_process_record));
    context->current = (ai_process_record *)calloc(AI_PROCESS_MAX_ROWS, sizeof(ai_process_record));
    context->events = (ai_process_event *)calloc(AI_PROCESS_EVENT_MAX, sizeof(ai_process_event));
    if (context->previous == NULL || context->current == NULL || context->events == NULL) {
        free(context->events); free(context->current); free(context->previous); free(context);
        ai_ps_release_slot(index);
        return AI_PROCESS_SNAPSHOT_SOURCE_OUT_OF_MEMORY;
    }

    atomic_init(&context->state, AI_SOURCE_STARTING);
    atomic_init(&context->win32_error, ERROR_SUCCESS);
    atomic_init(&context->last_queue_status, AI_EVENT_QUEUE_OK);
    atomic_init(&context->samples_completed, 0u);
    atomic_init(&context->missed_samples, 0u);
    atomic_init(&context->events_inferred, 0u);
    atomic_init(&context->queue_dropped, 0u);
    atomic_init(&context->last_success_utc_100ns, 0u);

    context->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (context->stop_event == NULL) {
        *win32_error_out = GetLastError();
        free(context->events); free(context->current); free(context->previous); free(context);
        ai_ps_release_slot(index);
        return AI_PROCESS_SNAPSHOT_SOURCE_CREATE_EVENT_FAILED;
    }

    const uint64_t handle = ai_ps_allocate_handle();
    if (handle == 0u) {
        CloseHandle(context->stop_event);
        free(context->events); free(context->current); free(context->previous); free(context);
        ai_ps_release_slot(index);
        return AI_PROCESS_SNAPSHOT_SOURCE_OUT_OF_MEMORY;
    }
    atomic_store_explicit(&ai_ps_contexts[index], (uintptr_t)context, memory_order_relaxed);
    atomic_store_explicit(&ai_ps_handles[index], (uint_fast64_t)handle, memory_order_release);
    context->thread = CreateThread(NULL, 0u, ai_ps_worker, context, 0u, NULL);
    if (context->thread == NULL) {
        *win32_error_out = GetLastError();
        ai_ps_remove_context(index, context);
        return AI_PROCESS_SNAPSHOT_SOURCE_CREATE_THREAD_FAILED;
    }
    *source_handle_out = handle;
    return AI_PROCESS_SNAPSHOT_SOURCE_OK;
}

ai_process_snapshot_source_status ai_process_snapshot_source_get_status(
    uint64_t source_handle, uint32_t *state_out, uint32_t *win32_error_out,
    uint64_t *samples_completed_out, uint64_t *missed_samples_out,
    uint64_t *events_inferred_out, uint64_t *queue_dropped_out,
    uint64_t *last_success_utc_100ns_out, uint32_t *last_queue_status_out
) {
    if (state_out != NULL) *state_out = AI_SOURCE_DISABLED;
    if (win32_error_out != NULL) *win32_error_out = ERROR_SUCCESS;
    if (samples_completed_out != NULL) *samples_completed_out = 0u;
    if (missed_samples_out != NULL) *missed_samples_out = 0u;
    if (events_inferred_out != NULL) *events_inferred_out = 0u;
    if (queue_dropped_out != NULL) *queue_dropped_out = 0u;
    if (last_success_utc_100ns_out != NULL) *last_success_utc_100ns_out = 0u;
    if (last_queue_status_out != NULL) *last_queue_status_out = AI_EVENT_QUEUE_OK;
    if (state_out == NULL || win32_error_out == NULL || samples_completed_out == NULL
        || missed_samples_out == NULL || events_inferred_out == NULL
        || queue_dropped_out == NULL || last_success_utc_100ns_out == NULL
        || last_queue_status_out == NULL) return AI_PROCESS_SNAPSHOT_SOURCE_INVALID_ARGUMENT;

    ai_process_snapshot_source_context *context = ai_ps_resolve(source_handle, NULL);
    if (context == NULL) return AI_PROCESS_SNAPSHOT_SOURCE_INVALID_HANDLE;
    *state_out = atomic_load_explicit(&context->state, memory_order_acquire);
    *win32_error_out = atomic_load_explicit(&context->win32_error, memory_order_relaxed);
    *samples_completed_out = atomic_load_explicit(&context->samples_completed, memory_order_relaxed);
    *missed_samples_out = atomic_load_explicit(&context->missed_samples, memory_order_relaxed);
    *events_inferred_out = atomic_load_explicit(&context->events_inferred, memory_order_relaxed);
    *queue_dropped_out = atomic_load_explicit(&context->queue_dropped, memory_order_relaxed);
    *last_success_utc_100ns_out = atomic_load_explicit(&context->last_success_utc_100ns, memory_order_relaxed);
    *last_queue_status_out = atomic_load_explicit(&context->last_queue_status, memory_order_relaxed);
    return AI_PROCESS_SNAPSHOT_SOURCE_OK;
}

ai_process_snapshot_source_status ai_process_snapshot_source_stop(
    uint64_t source_handle, uint32_t timeout_ms, uint32_t *win32_error_out
) {
    if (win32_error_out != NULL) *win32_error_out = ERROR_SUCCESS;
    if (win32_error_out == NULL) return AI_PROCESS_SNAPSHOT_SOURCE_INVALID_ARGUMENT;
    size_t index = AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES;
    ai_process_snapshot_source_context *context = ai_ps_resolve(source_handle, &index);
    if (context == NULL) return AI_PROCESS_SNAPSHOT_SOURCE_INVALID_HANDLE;
    atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
    if (!SetEvent(context->stop_event)) {
        *win32_error_out = GetLastError();
        return AI_PROCESS_SNAPSHOT_SOURCE_WAIT_FAILED;
    }
    const DWORD wait_ms = timeout_ms == 0u ? AI_PROCESS_SNAPSHOT_DEFAULT_STOP_MS : timeout_ms;
    const DWORD wait_result = WaitForSingleObject(context->thread, wait_ms);
    if (wait_result == WAIT_TIMEOUT) return AI_PROCESS_SNAPSHOT_SOURCE_STOP_TIMEOUT;
    if (wait_result != WAIT_OBJECT_0) {
        *win32_error_out = GetLastError();
        return AI_PROCESS_SNAPSHOT_SOURCE_WAIT_FAILED;
    }
    *win32_error_out = atomic_load_explicit(&context->win32_error, memory_order_relaxed);
    ai_ps_remove_context(index, context);
    return AI_PROCESS_SNAPSHOT_SOURCE_OK;
}

static void ai_ps_cleanup_all(void) {
    for (size_t i = 0u; i < AI_PROCESS_SNAPSHOT_SOURCE_MAX_INSTANCES; ++i) {
        const uint_fast64_t handle = atomic_load_explicit(&ai_ps_handles[i], memory_order_acquire);
        if (handle == 0u || handle == (uint_fast64_t)AI_PROCESS_SNAPSHOT_SOURCE_RESERVED_HANDLE) continue;
        ai_process_snapshot_source_context *context = ai_ps_resolve((uint64_t)handle, NULL);
        if (context == NULL) continue;
        atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
        (void)SetEvent(context->stop_event);
        if (WaitForSingleObject(context->thread, AI_PROCESS_SNAPSHOT_DEFAULT_STOP_MS) == WAIT_OBJECT_0) {
            ai_ps_remove_context(i, context);
        }
        /* Never free a context still reachable by a live producer thread. */
    }
}

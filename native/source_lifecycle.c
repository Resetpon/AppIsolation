#include "source_lifecycle.h"

#include <stddef.h>
#include <stdint.h>

static int ai_source_state_is_valid(uint32_t state) {
    return state <= AI_SOURCE_FAILED;
}

static ai_source_lifecycle_status ai_source_set_state(
    ai_source_lifecycle *lifecycle, uint32_t next_state, uint32_t error_code
) {
    if (lifecycle->transition_count == UINT64_MAX) {
        return AI_SOURCE_LIFECYCLE_COUNTER_EXHAUSTED;
    }
    lifecycle->state = next_state;
    lifecycle->last_error = error_code;
    ++lifecycle->transition_count;
    return AI_SOURCE_LIFECYCLE_OK;
}

ai_source_lifecycle_status ai_source_lifecycle_init(ai_source_lifecycle *lifecycle) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    lifecycle->state = AI_SOURCE_DISABLED;
    lifecycle->last_error = 0u;
    lifecycle->generation = 0u;
    lifecycle->transition_count = 0u;
    return AI_SOURCE_LIFECYCLE_OK;
}

ai_source_lifecycle_status ai_source_lifecycle_start(ai_source_lifecycle *lifecycle) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (!ai_source_state_is_valid(lifecycle->state)
        || (lifecycle->state != AI_SOURCE_DISABLED && lifecycle->state != AI_SOURCE_FAILED)) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    if (lifecycle->generation == UINT64_MAX) {
        return AI_SOURCE_LIFECYCLE_COUNTER_EXHAUSTED;
    }
    const ai_source_lifecycle_status status =
        ai_source_set_state(lifecycle, AI_SOURCE_STARTING, 0u);
    if (status == AI_SOURCE_LIFECYCLE_OK) ++lifecycle->generation;
    return status;
}

ai_source_lifecycle_status ai_source_lifecycle_mark_running(ai_source_lifecycle *lifecycle) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (!ai_source_state_is_valid(lifecycle->state)
        || (lifecycle->state != AI_SOURCE_STARTING && lifecycle->state != AI_SOURCE_DEGRADED)) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    return ai_source_set_state(lifecycle, AI_SOURCE_RUNNING, 0u);
}

ai_source_lifecycle_status ai_source_lifecycle_mark_degraded(
    ai_source_lifecycle *lifecycle, uint32_t error_code
) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (!ai_source_state_is_valid(lifecycle->state)
        || (lifecycle->state != AI_SOURCE_STARTING && lifecycle->state != AI_SOURCE_RUNNING)) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    return ai_source_set_state(lifecycle, AI_SOURCE_DEGRADED, error_code);
}

ai_source_lifecycle_status ai_source_lifecycle_begin_stop(ai_source_lifecycle *lifecycle) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (!ai_source_state_is_valid(lifecycle->state)) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    /* Stop is idempotent for disabled/stopping sources. */
    if (lifecycle->state == AI_SOURCE_DISABLED || lifecycle->state == AI_SOURCE_STOPPING) {
        return AI_SOURCE_LIFECYCLE_OK;
    }
    if (lifecycle->state != AI_SOURCE_STARTING && lifecycle->state != AI_SOURCE_RUNNING
        && lifecycle->state != AI_SOURCE_DEGRADED && lifecycle->state != AI_SOURCE_FAILED) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    return ai_source_set_state(lifecycle, AI_SOURCE_STOPPING, lifecycle->last_error);
}

ai_source_lifecycle_status ai_source_lifecycle_finish_stop(ai_source_lifecycle *lifecycle) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (lifecycle->state != AI_SOURCE_STOPPING) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    return ai_source_set_state(lifecycle, AI_SOURCE_DISABLED, 0u);
}

ai_source_lifecycle_status ai_source_lifecycle_fail(
    ai_source_lifecycle *lifecycle, uint32_t error_code
) {
    if (lifecycle == NULL) return AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT;
    if (!ai_source_state_is_valid(lifecycle->state)
        || lifecycle->state == AI_SOURCE_DISABLED || lifecycle->state == AI_SOURCE_FAILED) {
        return AI_SOURCE_LIFECYCLE_INVALID_TRANSITION;
    }
    return ai_source_set_state(lifecycle, AI_SOURCE_FAILED, error_code);
}

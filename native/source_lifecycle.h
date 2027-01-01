#ifndef APPI_SOURCE_LIFECYCLE_H
#define APPI_SOURCE_LIFECYCLE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ai_source_state {
    AI_SOURCE_DISABLED = 0u,
    AI_SOURCE_STARTING = 1u,
    AI_SOURCE_RUNNING = 2u,
    AI_SOURCE_DEGRADED = 3u,
    AI_SOURCE_STOPPING = 4u,
    AI_SOURCE_FAILED = 5u
} ai_source_state;

typedef enum ai_source_lifecycle_status {
    AI_SOURCE_LIFECYCLE_OK = 0u,
    AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT = 1u,
    AI_SOURCE_LIFECYCLE_INVALID_TRANSITION = 2u,
    AI_SOURCE_LIFECYCLE_COUNTER_EXHAUSTED = 3u
} ai_source_lifecycle_status;

/* Controller-thread-owned state. Do not mutate it concurrently.
 * generation increments for each accepted start attempt and identifies one
 * adapter lifetime; it is not a provider event sequence or process identity.
 * Restart is permitted only after stop cleanup returns the source to Disabled. */
typedef struct ai_source_lifecycle {
    uint32_t state;
    uint32_t last_error;
    uint64_t generation;
    uint64_t transition_count;
} ai_source_lifecycle;

ai_source_lifecycle_status ai_source_lifecycle_init(ai_source_lifecycle *lifecycle);
ai_source_lifecycle_status ai_source_lifecycle_start(ai_source_lifecycle *lifecycle);
ai_source_lifecycle_status ai_source_lifecycle_mark_running(ai_source_lifecycle *lifecycle);
ai_source_lifecycle_status ai_source_lifecycle_mark_degraded(
    ai_source_lifecycle *lifecycle, uint32_t error_code);
ai_source_lifecycle_status ai_source_lifecycle_begin_stop(ai_source_lifecycle *lifecycle);
ai_source_lifecycle_status ai_source_lifecycle_finish_stop(ai_source_lifecycle *lifecycle);
ai_source_lifecycle_status ai_source_lifecycle_fail(
    ai_source_lifecycle *lifecycle, uint32_t error_code);

#ifdef __cplusplus
}
#endif

#endif

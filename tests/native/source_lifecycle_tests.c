#include "source_lifecycle.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static void test_initialization_and_argument_validation(void) {
    ai_source_lifecycle lifecycle;
    assert(ai_source_lifecycle_init(NULL) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_init(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_DISABLED);
    assert(lifecycle.last_error == 0u);
    assert(lifecycle.generation == 0u);
    assert(lifecycle.transition_count == 0u);
    assert(ai_source_lifecycle_start(NULL) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_mark_running(NULL) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_mark_degraded(NULL, 5u) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_begin_stop(NULL) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_finish_stop(NULL) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
    assert(ai_source_lifecycle_fail(NULL, 5u) == AI_SOURCE_LIFECYCLE_INVALID_ARGUMENT);
}

static void test_normal_lifecycle_and_restart_generation(void) {
    ai_source_lifecycle lifecycle;
    assert(ai_source_lifecycle_init(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_STARTING && lifecycle.generation == 1u);
    assert(ai_source_lifecycle_mark_running(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_RUNNING);
    assert(ai_source_lifecycle_begin_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_STOPPING);
    const uint64_t transitions = lifecycle.transition_count;
    assert(ai_source_lifecycle_begin_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.transition_count == transitions);
    assert(ai_source_lifecycle_finish_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_DISABLED);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.generation == 2u);
    assert(lifecycle.last_error == 0u);
}

static void test_degraded_recovery_and_failure(void) {
    ai_source_lifecycle lifecycle;
    assert(ai_source_lifecycle_init(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_mark_degraded(&lifecycle, 5u) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_DEGRADED && lifecycle.last_error == 5u);
    assert(ai_source_lifecycle_mark_running(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_RUNNING && lifecycle.last_error == 0u);
    assert(ai_source_lifecycle_fail(&lifecycle, 87u) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_FAILED && lifecycle.last_error == 87u);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_begin_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_STOPPING && lifecycle.last_error == 87u);
    assert(ai_source_lifecycle_finish_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_DISABLED && lifecycle.last_error == 0u);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.state == AI_SOURCE_STARTING && lifecycle.generation == 2u);
}

static void test_invalid_transitions(void) {
    ai_source_lifecycle lifecycle;
    assert(ai_source_lifecycle_init(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_mark_running(&lifecycle) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_mark_degraded(&lifecycle, 1u) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_finish_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_fail(&lifecycle, 1u) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_begin_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(lifecycle.transition_count == 0u);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_fail(&lifecycle, 2u) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_fail(&lifecycle, 3u) == AI_SOURCE_LIFECYCLE_INVALID_TRANSITION);
    assert(ai_source_lifecycle_begin_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    assert(ai_source_lifecycle_finish_stop(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
}

static void test_counter_exhaustion(void) {
    ai_source_lifecycle lifecycle;
    assert(ai_source_lifecycle_init(&lifecycle) == AI_SOURCE_LIFECYCLE_OK);
    lifecycle.generation = UINT64_MAX;
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_COUNTER_EXHAUSTED);
    assert(lifecycle.state == AI_SOURCE_DISABLED);
    lifecycle.generation = 0u;
    lifecycle.transition_count = UINT64_MAX;
    assert(ai_source_lifecycle_start(&lifecycle) == AI_SOURCE_LIFECYCLE_COUNTER_EXHAUSTED);
    assert(lifecycle.state == AI_SOURCE_DISABLED);
}

int main(void) {
    test_initialization_and_argument_validation();
    test_normal_lifecycle_and_restart_generation();
    test_degraded_recovery_and_failure();
    test_invalid_transitions();
    test_counter_exhaustion();
    puts("Source lifecycle tests passed.");
    return 0;
}

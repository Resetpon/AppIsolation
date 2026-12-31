#include "process_event_correlation.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static ai_observed_event make_event(uint32_t pid, uint64_t creation_time) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.pid = pid;
    event.process_creation_time_100ns = creation_time;
    event.attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
    return event;
}

static ai_process_record make_row(uint32_t pid, uint64_t creation_time, uint32_t identity_status) {
    ai_process_record row;
    memset(&row, 0, sizeof(row));
    row.pid = pid;
    row.creation_time_100ns = creation_time;
    row.identity_status = identity_status;
    return row;
}

static void test_exact_instance_match(void) {
    ai_process_record rows[2] = {
        make_row(100u, 100000u, AI_PROCESS_IDENTITY_CAPTURED),
        make_row(200u, 200000u, AI_PROCESS_IDENTITY_CAPTURED)
    };
    ai_observed_event event = make_event(200u, 200000u);
    size_t index = SIZE_MAX;
    assert(ai_process_correlate_event(&event, rows, 2u, &index)
        == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 1u);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_VERIFIED);
}

static void test_pid_reuse_is_never_attached(void) {
    ai_process_record row = make_row(300u, 300002u, AI_PROCESS_IDENTITY_CAPTURED);
    ai_observed_event event = make_event(300u, 300001u);
    size_t index = 0u;
    assert(ai_process_correlate_event(&event, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_PID_REUSED);
    assert(index == SIZE_MAX);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_AMBIGUOUS);
}

static void test_missing_identity_is_best_effort_only(void) {
    ai_process_record row = make_row(400u, 0u, AI_PROCESS_IDENTITY_UNAVAILABLE);
    ai_observed_event event = make_event(400u, 0u);
    size_t index = SIZE_MAX;
    assert(ai_process_correlate_event(&event, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_BEST_EFFORT);
    assert(index == 0u);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_BEST_EFFORT);
}

static void test_event_identity_without_snapshot_identity_is_best_effort(void) {
    ai_process_record row = make_row(500u, 0u, AI_PROCESS_IDENTITY_UNAVAILABLE);
    ai_observed_event event = make_event(500u, 500001u);
    size_t index = SIZE_MAX;
    assert(ai_process_correlate_event(&event, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_BEST_EFFORT);
    assert(index == 0u);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_BEST_EFFORT);
}

static void test_missing_and_zero_pid(void) {
    ai_process_record row = make_row(600u, 600001u, AI_PROCESS_IDENTITY_CAPTURED);
    ai_observed_event missing = make_event(601u, 600001u);
    ai_observed_event zero = make_event(0u, 0u);
    size_t index = 0u;
    assert(ai_process_correlate_event(&missing, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_NOT_FOUND);
    assert(index == SIZE_MAX);
    assert(missing.attribution == AI_EVENT_ATTRIBUTION_UNAVAILABLE);
    index = 0u;
    assert(ai_process_correlate_event(&zero, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_NOT_FOUND);
    assert(index == SIZE_MAX);
    assert(zero.attribution == AI_EVENT_ATTRIBUTION_UNAVAILABLE);
}

static void test_duplicate_pid_is_ambiguous(void) {
    ai_process_record rows[2] = {
        make_row(700u, 700001u, AI_PROCESS_IDENTITY_CAPTURED),
        make_row(700u, 700002u, AI_PROCESS_IDENTITY_CAPTURED)
    };
    ai_observed_event event = make_event(700u, 700001u);
    size_t index = 0u;
    assert(ai_process_correlate_event(&event, rows, 2u, &index)
        == AI_PROCESS_CORRELATION_AMBIGUOUS);
    assert(index == SIZE_MAX);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_AMBIGUOUS);
}

static void test_invalid_arguments(void) {
    ai_observed_event event = make_event(800u, 800001u);
    ai_process_record row = make_row(800u, 800001u, AI_PROCESS_IDENTITY_CAPTURED);
    size_t index = 0u;
    assert(ai_process_correlate_event(NULL, &row, 1u, &index)
        == AI_PROCESS_CORRELATION_INVALID_ARGUMENT);
    assert(ai_process_correlate_event(&event, NULL, 1u, &index)
        == AI_PROCESS_CORRELATION_INVALID_ARGUMENT);
    assert(index == SIZE_MAX);
    assert(ai_process_correlate_event(&event, &row, AI_PROCESS_MAX_ROWS + 1u, &index)
        == AI_PROCESS_CORRELATION_INVALID_ARGUMENT);
    assert(ai_process_correlate_event(&event, &row, 1u, NULL)
        == AI_PROCESS_CORRELATION_INVALID_ARGUMENT);
}

int main(void) {
    test_exact_instance_match();
    test_pid_reuse_is_never_attached();
    test_missing_identity_is_best_effort_only();
    test_event_identity_without_snapshot_identity_is_best_effort();
    test_missing_and_zero_pid();
    test_duplicate_pid_is_ambiguous();
    test_invalid_arguments();
    puts("Process event correlation tests passed.");
    return 0;
}

#include "process_event_correlation.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TEST_SESSION 0xC011A7Eu
#define TEST_UTC 133801234560000000ULL

static ai_observed_event make_event(uint32_t pid, uint64_t creation_time) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_PROCESS_START;
    event.source = AI_EVENT_SOURCE_PROCESS_ETW;
    event.source_session_id = TEST_SESSION;
    event.source_sequence = 1u;
    event.observed_utc_100ns = TEST_UTC;
    event.observed_qpc = 123456u;
    event.pid = pid;
    event.process_creation_time_100ns = creation_time;
    event.attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
    event.payload_type = AI_EVENT_PAYLOAD_NONE;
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

static void test_all_supported_event_sources_correlate(void) {
    ai_process_record row = make_row(900u, 900001u, AI_PROCESS_IDENTITY_CAPTURED);
    ai_observed_event snapshot = make_event(900u, 900001u);
    snapshot.source = AI_EVENT_SOURCE_PROCESS_SNAPSHOT;
    ai_observed_event wmi = make_event(900u, 900001u);
    wmi.source = AI_EVENT_SOURCE_PROCESS_WMI;

    ai_observed_event file = make_event(900u, 900001u);
    file.kind = AI_EVENT_FILE_WRITE;
    file.source = AI_EVENT_SOURCE_FILE_ETW;
    file.payload_type = AI_EVENT_PAYLOAD_UTF16_PATH;
    file.payload_length = 4u;

    ai_observed_event registry = make_event(900u, 900001u);
    registry.kind = AI_EVENT_REGISTRY_SET_VALUE;
    registry.source = AI_EVENT_SOURCE_REGISTRY_ETW;
    registry.payload_type = AI_EVENT_PAYLOAD_UTF16_PATH;
    registry.payload_length = 2u;

    ai_observed_event network = make_event(900u, 900001u);
    network.kind = AI_EVENT_NETWORK_CONNECT;
    network.source = AI_EVENT_SOURCE_NETWORK;
    network.payload_type = AI_EVENT_PAYLOAD_NETWORK_V1;
    network.payload_length = (uint32_t)sizeof(ai_observed_network_payload_v1);

    size_t index = SIZE_MAX;
    assert(ai_process_correlate_event(&snapshot, &row, 1u, &index) == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 0u);
    assert(ai_process_correlate_event(&wmi, &row, 1u, &index) == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 0u);
    assert(ai_process_correlate_event(&file, &row, 1u, &index) == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 0u);
    assert(ai_process_correlate_event(&registry, &row, 1u, &index) == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 0u);
    assert(ai_process_correlate_event(&network, &row, 1u, &index) == AI_PROCESS_CORRELATION_VERIFIED);
    assert(index == 0u);
}

static void test_invalid_event_headers_are_rejected(void) {
    ai_process_record row = make_row(1000u, 1000001u, AI_PROCESS_IDENTITY_CAPTURED);
    ai_observed_event bad = make_event(1000u, 1000001u);
    size_t index = 0u;

    bad.schema_version++;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);
    assert(index == SIZE_MAX);
    assert(bad.attribution == AI_EVENT_ATTRIBUTION_UNAVAILABLE);

    bad = make_event(1000u, 1000001u);
    bad.source = AI_EVENT_SOURCE_FILE_ETW;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);

    bad = make_event(1000u, 1000001u);
    bad.source_session_id = 0u;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);

    bad = make_event(1000u, 1000001u);
    bad.source_sequence = 0u;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);

    bad = make_event(1000u, 1000001u);
    bad.kind = 0xFFFFu;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);

    bad = make_event(1000u, 1000001u);
    bad.flags = 0x80000000u;
    assert(ai_process_correlate_event(&bad, &row, 1u, &index) == AI_PROCESS_CORRELATION_INVALID_EVENT);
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
    test_all_supported_event_sources_correlate();
    test_invalid_event_headers_are_rejected();
    test_invalid_arguments();
    puts("Process event correlation tests passed.");
    return 0;
}

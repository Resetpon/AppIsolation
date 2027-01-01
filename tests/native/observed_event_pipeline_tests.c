#include "observed_event_pipeline.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TEST_SESSION 0xBEEFu

static ai_observed_event make_event(uint64_t sequence) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_PROCESS_START;
    event.source = AI_EVENT_SOURCE_PROCESS_SNAPSHOT;
    event.source_session_id = TEST_SESSION;
    event.source_sequence = sequence;
    event.observed_utc_100ns = 133801234560000000ULL + sequence;
    event.observed_qpc = 50000u + sequence;
    event.pid = 1000u + (uint32_t)sequence;
    event.parent_pid = 100u;
    event.process_creation_time_100ns = 900000u + sequence;
    event.attribution = AI_EVENT_ATTRIBUTION_VERIFIED;
    event.payload_type = AI_EVENT_PAYLOAD_NONE;
    event.payload_length = 0u;
    return event;
}

static uint64_t create_test_pipeline(uint32_t *status_out) {
    return ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_SNAPSHOT, TEST_SESSION, 8u, 1024u, status_out
    );
}

static uint64_t create_file_test_pipeline(uint32_t *status_out) {
    return ai_event_pipeline_create(
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u, 8u, 1024u, status_out
    );
}

static ai_observed_event make_file_event(uint64_t sequence, size_t payload_length) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_FILE_WRITE;
    event.source = AI_EVENT_SOURCE_FILE_ETW;
    event.source_session_id = TEST_SESSION + 1u;
    event.source_sequence = sequence;
    event.observed_utc_100ns = 133801234560000000ULL + sequence;
    event.observed_qpc = 70000u + sequence;
    event.pid = 2200u;
    event.attribution = AI_EVENT_ATTRIBUTION_BEST_EFFORT;
    event.payload_type = AI_EVENT_PAYLOAD_UTF16_PATH;
    event.payload_length = (uint32_t)payload_length;
    return event;
}

static void test_invalid_create_and_handle(void) {
    uint32_t status = 99u;
    assert(ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_ETW, TEST_SESSION, 0u, 1024u, &status
    ) == 0u);
    assert(status == AI_EVENT_PIPELINE_INVALID_ARGUMENT);

    assert(ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_ETW, TEST_SESSION, 8u, 0u, &status
    ) == 0u);
    assert(status == AI_EVENT_PIPELINE_INVALID_ARGUMENT);

    assert(ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_ETW, 0u, 8u, 1024u, &status
    ) == 0u);
    assert(status == AI_EVENT_PIPELINE_INVALID_ARGUMENT);

    assert(ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_ETW, TEST_SESSION, 8u, 1024u, NULL
    ) == 0u);

    assert(ai_event_pipeline_create(
        999u, TEST_SESSION, 8u, 1024u, &status
    ) == 0u);
    assert(status == AI_EVENT_PIPELINE_INVALID_ARGUMENT);

    ai_event_queue_metrics metrics;
    assert(ai_event_pipeline_get_metrics(0u, &metrics) == AI_EVENT_PIPELINE_INVALID_HANDLE);
    assert(metrics.queued_records == 0u);
    assert(ai_event_pipeline_destroy(0u) == AI_EVENT_PIPELINE_INVALID_HANDLE);
    assert(ai_event_pipeline_push(0u, NULL, NULL, 0u) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
}

static void test_round_trip_and_metrics(void) {
    uint32_t create_status = 99u;
    const uint64_t handle = create_test_pipeline(&create_status);
    assert(handle != 0u);
    assert(create_status == AI_EVENT_PIPELINE_OK);

    ai_observed_event event = make_event(1u);
    assert(ai_event_pipeline_push(handle, &event, NULL, 0u) == AI_EVENT_QUEUE_OK);

    ai_observed_event output[4];
    size_t event_count = 0u;
    size_t payload_bytes = 0u;
    assert(ai_event_pipeline_pop_batch(
        handle, output, 4u, NULL, 0u, &event_count, &payload_bytes
    ) == AI_EVENT_QUEUE_OK);
    assert(event_count == 1u);
    assert(payload_bytes == 0u);
    assert(output[0].source_sequence == 1u);
    assert(output[0].source_event_id == 0u);
    assert(output[0].pid == event.pid);

    ai_event_queue_metrics metrics;
    assert(ai_event_pipeline_get_metrics(handle, &metrics) == AI_EVENT_PIPELINE_OK);
    assert(metrics.queued_records == 0u);
    assert(metrics.high_water_records == 1u);

    assert(ai_event_pipeline_destroy(handle) == AI_EVENT_PIPELINE_OK);
    assert(ai_event_pipeline_destroy(handle) == AI_EVENT_PIPELINE_INVALID_HANDLE);
    assert(ai_event_pipeline_get_metrics(handle, &metrics) == AI_EVENT_PIPELINE_INVALID_HANDLE);
    assert(metrics.queued_records == 0u);
    assert(ai_event_pipeline_push(handle, &event, NULL, 0u) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
}


static void test_payload_batch_retry_through_bridge(void) {
    uint32_t status = 99u;
    const uint64_t handle = create_file_test_pipeline(&status);
    assert(handle != 0u && status == AI_EVENT_PIPELINE_OK);

    const uint8_t path[] = {'C', 0, ':', 0, '\\', 0, 'a', 0};
    ai_observed_event event = make_file_event(1u, sizeof(path));
    assert(ai_event_pipeline_push(handle, &event, path, sizeof(path)) == AI_EVENT_QUEUE_OK);

    ai_observed_event output[2];
    uint8_t too_small[2] = {0};
    size_t event_count = 99u;
    size_t payload_bytes = 99u;
    assert(ai_event_pipeline_pop_batch(
        handle, output, 2u, too_small, sizeof(too_small),
        &event_count, &payload_bytes
    ) == AI_EVENT_QUEUE_BUFFER_TOO_SMALL);
    assert(event_count == 0u && payload_bytes == 0u);

    ai_event_queue_metrics metrics;
    assert(ai_event_pipeline_get_metrics(handle, &metrics) == AI_EVENT_PIPELINE_OK);
    assert(metrics.queued_records == 1u);

    uint8_t full_payload[sizeof(path)] = {0};
    assert(ai_event_pipeline_pop_batch(
        handle, output, 2u, full_payload, sizeof(full_payload),
        &event_count, &payload_bytes
    ) == AI_EVENT_QUEUE_OK);
    assert(event_count == 1u && payload_bytes == sizeof(path));
    assert(output[0].kind == AI_EVENT_FILE_WRITE);
    assert(output[0].payload_length == sizeof(path));
    assert(memcmp(full_payload, path, sizeof(path)) == 0);

    assert(ai_event_pipeline_destroy(handle) == AI_EVENT_PIPELINE_OK);
}

static void test_queue_identity_query(void) {
    uint32_t create_status = 0u;
    const uint64_t handle = ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_WMI, TEST_SESSION + 20u, 8u, 1024u, &create_status
    );
    assert(handle != 0u && create_status == AI_EVENT_PIPELINE_OK);
    uint32_t source = 0u;
    uint64_t session_id = 0u;
    assert(ai_event_pipeline_get_identity(handle, &source, &session_id) == AI_EVENT_PIPELINE_OK);
    assert(source == AI_EVENT_SOURCE_PROCESS_WMI);
    assert(session_id == TEST_SESSION + 20u);
    assert(ai_event_pipeline_destroy(handle) == AI_EVENT_PIPELINE_OK);
    assert(ai_event_pipeline_get_identity(handle, &source, &session_id) == AI_EVENT_PIPELINE_INVALID_HANDLE);
    assert(source == 0u && session_id == 0u);
}

static void test_context_limit_and_capacity_recovery(void) {
    uint64_t handles[AI_EVENT_PIPELINE_MAX_CONTEXTS];
    uint32_t status = 0u;
    for (size_t i = 0u; i < AI_EVENT_PIPELINE_MAX_CONTEXTS; ++i) {
        handles[i] = create_test_pipeline(&status);
        assert(handles[i] != 0u && status == AI_EVENT_PIPELINE_OK);
    }

    const uint64_t extra = create_test_pipeline(&status);
    assert(extra == 0u);
    assert(status == AI_EVENT_PIPELINE_TOO_MANY_CONTEXTS);

    for (size_t i = 0u; i < AI_EVENT_PIPELINE_MAX_CONTEXTS; ++i) {
        assert(ai_event_pipeline_destroy(handles[i]) == AI_EVENT_PIPELINE_OK);
    }

    const uint64_t recovered = create_test_pipeline(&status);
    assert(recovered != 0u && status == AI_EVENT_PIPELINE_OK);
    assert(ai_event_pipeline_destroy(recovered) == AI_EVENT_PIPELINE_OK);
}

int main(void) {
    test_invalid_create_and_handle();
    test_round_trip_and_metrics();
    test_payload_batch_retry_through_bridge();
    test_queue_identity_query();
    test_context_limit_and_capacity_recovery();
    puts("Observed-event pipeline bridge tests passed.");
    return 0;
}

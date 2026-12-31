#include "observed_event_queue.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TEST_SESSION 0xA11CEu
#define TEST_SOURCE AI_EVENT_SOURCE_PROCESS_ETW
#define TEST_UTC 133801234560000000ULL

static ai_observed_event make_process_event(uint64_t sequence, uint16_t kind) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = kind;
    event.source = TEST_SOURCE;
    event.source_session_id = TEST_SESSION;
    event.source_event_id = sequence + 100u;
    event.source_sequence = sequence;
    event.observed_utc_100ns = TEST_UTC + sequence;
    event.observed_qpc = 1000u + sequence;
    event.pid = 4000u + (uint32_t)sequence;
    event.parent_pid = 100u;
    event.process_creation_time_100ns = 900000u + sequence;
    event.attribution = AI_EVENT_ATTRIBUTION_VERIFIED;
    event.payload_type = AI_EVENT_PAYLOAD_NONE;
    event.payload_length = 0u;
    return event;
}

static ai_observed_event make_file_event(uint64_t sequence, size_t payload_length) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_FILE_WRITE;
    event.source = AI_EVENT_SOURCE_FILE_ETW;
    event.source_session_id = TEST_SESSION + 1u;
    event.source_event_id = sequence + 300u;
    event.source_sequence = sequence;
    event.observed_utc_100ns = TEST_UTC + sequence;
    event.observed_qpc = 2000u + sequence;
    event.pid = 5000u;
    event.attribution = AI_EVENT_ATTRIBUTION_BEST_EFFORT;
    event.payload_type = AI_EVENT_PAYLOAD_UTF16_PATH;
    event.payload_length = (uint32_t)payload_length;
    return event;
}

static void init_process_queue(
    ai_event_queue *queue, ai_event_queue_slot *slots, size_t slot_capacity,
    uint8_t *storage, size_t storage_capacity
) {
    assert(ai_event_queue_init(queue, slots, slot_capacity, storage, storage_capacity,
        TEST_SOURCE, TEST_SESSION) == AI_EVENT_QUEUE_OK);
}

static void test_init_validation(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[2];
    uint8_t storage[256];
    assert(ai_event_queue_init(NULL, slots, 2u, storage, sizeof(storage), TEST_SOURCE, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, NULL, 2u, storage, sizeof(storage), TEST_SOURCE, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, slots, 0u, storage, sizeof(storage), TEST_SOURCE, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, slots, AI_EVENT_QUEUE_MAX_RECORDS + 1u, storage, sizeof(storage), TEST_SOURCE, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, slots, 2u, storage, sizeof(ai_observed_event) - 1u, TEST_SOURCE, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, slots, 2u, storage, sizeof(storage), 999u, TEST_SESSION)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_init(&queue, slots, 2u, storage, sizeof(storage), TEST_SOURCE, 0u)
        == AI_EVENT_QUEUE_INVALID_ARGUMENT);
}

static void test_manual_process_snapshot_source(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[2];
    uint8_t storage[512];
    ai_observed_event output;
    size_t payload_length = 0u;
    assert(ai_event_queue_init(
        &queue, slots, 2u, storage, sizeof(storage),
        AI_EVENT_SOURCE_PROCESS_SNAPSHOT, TEST_SESSION + 9u
    ) == AI_EVENT_QUEUE_OK);
    ai_observed_event event = make_process_event(1u, AI_EVENT_PROCESS_START);
    event.source = AI_EVENT_SOURCE_PROCESS_SNAPSHOT;
    event.source_session_id = TEST_SESSION + 9u;
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &output, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(output.source == AI_EVENT_SOURCE_PROCESS_SNAPSHOT);
    assert(output.kind == AI_EVENT_PROCESS_START);
    assert(output.source_sequence == 1u);
    assert((output.flags & AI_EVENT_FLAG_SOURCE_LOSS) != 0u);
    assert((output.flags & AI_EVENT_FLAG_LATE) != 0u);
}

static void test_wmi_process_source(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[2];
    uint8_t storage[512];
    ai_observed_event output;
    size_t payload_length = 0u;
    assert(ai_event_queue_init(
        &queue, slots, 2u, storage, sizeof(storage),
        AI_EVENT_SOURCE_PROCESS_WMI, TEST_SESSION + 10u
    ) == AI_EVENT_QUEUE_OK);
    ai_observed_event event = make_process_event(1u, AI_EVENT_PROCESS_START);
    event.source = AI_EVENT_SOURCE_PROCESS_WMI;
    event.source_session_id = TEST_SESSION + 10u;
    event.flags = AI_EVENT_FLAG_SOURCE_LOSS | AI_EVENT_FLAG_LATE;
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &output, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(output.source == AI_EVENT_SOURCE_PROCESS_WMI);
    assert(output.kind == AI_EVENT_PROCESS_START);
    assert(output.source_sequence == 1u);
}

static void test_empty_and_basic_round_trip(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[512];
    ai_observed_event out;
    size_t payload_length = 99u;
    init_process_queue(&queue, slots, 4u, storage, sizeof(storage));

    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_EMPTY);
    assert(payload_length == 0u);

    ai_observed_event in = make_process_event(1u, AI_EVENT_PROCESS_START);
    assert(ai_event_queue_push(&queue, &in, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(payload_length == 0u);
    assert(out.source_sequence == 1u);
    assert(out.pid == in.pid);
    assert(out.kind == AI_EVENT_PROCESS_START);
    assert(out.process_creation_time_100ns == in.process_creation_time_100ns);
    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_EMPTY);
}

static void test_record_count_limit_and_recovery(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[1];
    uint8_t storage[512];
    ai_observed_event out;
    size_t payload_length = 0u;
    ai_event_queue_metrics metrics;
    init_process_queue(&queue, slots, 1u, storage, sizeof(storage));

    ai_observed_event first = make_process_event(1u, AI_EVENT_PROCESS_START);
    ai_observed_event second = make_process_event(2u, AI_EVENT_PROCESS_STOP);
    assert(ai_event_queue_push(&queue, &first, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &second, NULL, 0u) == AI_EVENT_QUEUE_FULL);
    ai_event_queue_get_metrics(&queue, &metrics);
    assert(metrics.queued_records == 1u);
    assert(metrics.dropped_records == 1u);

    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 1u);
    assert(ai_event_queue_push(&queue, &second, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 2u);
}

static void test_byte_limit_oversized_record_and_wraparound(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[sizeof(ai_observed_event) * 2u];
    ai_observed_event out;
    size_t payload_length = 0u;
    ai_event_queue_metrics metrics;
    init_process_queue(&queue, slots, 4u, storage, sizeof(storage));

    ai_observed_event first = make_process_event(1u, AI_EVENT_PROCESS_START);
    ai_observed_event second = make_process_event(2u, AI_EVENT_PROCESS_STOP);
    ai_observed_event third = make_process_event(3u, AI_EVENT_PROCESS_START);
    assert(ai_event_queue_push(&queue, &first, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &second, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &third, NULL, 0u) == AI_EVENT_QUEUE_FULL);
    ai_event_queue_get_metrics(&queue, &metrics);
    assert(metrics.queued_bytes == sizeof(ai_observed_event) * 2u);
    assert(metrics.dropped_records == 1u);

    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 1u);
    assert(ai_event_queue_push(&queue, &third, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 2u);
    assert(ai_event_queue_pop(&queue, &out, NULL, 0u, &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 3u);

    ai_event_queue_slot small_slots[2];
    uint8_t small_storage[sizeof(ai_observed_event)];
    ai_event_queue small_queue;
    assert(ai_event_queue_init(&small_queue, small_slots, 2u, small_storage, sizeof(small_storage),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_OK);
    const uint8_t path[8] = {'C', 0, ':', 0, '\\', 0, 'a', 0};
    ai_observed_event file = make_file_event(1u, sizeof(path));
    assert(ai_event_queue_push(&small_queue, &file, path, sizeof(path)) == AI_EVENT_QUEUE_FULL);

    /* Force a variable payload record to cross the byte-ring boundary. */
    ai_event_queue_slot wrap_slots[4];
    uint8_t wrap_storage[200];
    ai_event_queue wrap_queue;
    assert(ai_event_queue_init(&wrap_queue, wrap_slots, 4u, wrap_storage, sizeof(wrap_storage),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_OK);
    uint8_t path_out[8];
    ai_observed_event f1 = make_file_event(1u, sizeof(path));
    assert(ai_event_queue_push(&wrap_queue, &f1, path, sizeof(path)) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&wrap_queue, &out, path_out, sizeof(path_out), &payload_length) == AI_EVENT_QUEUE_OK);
    assert(memcmp(path_out, path, sizeof(path)) == 0);
    ai_observed_event f2 = make_file_event(2u, sizeof(path));
    assert(ai_event_queue_push(&wrap_queue, &f2, path, sizeof(path)) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&wrap_queue, &out, path_out, sizeof(path_out), &payload_length) == AI_EVENT_QUEUE_OK);
    assert(memcmp(path_out, path, sizeof(path)) == 0);
    const uint8_t path_b[8] = {'D', 0, ':', 0, '\\', 0, 'b', 0};
    ai_observed_event f3 = make_file_event(3u, sizeof(path_b));
    assert(ai_event_queue_push(&wrap_queue, &f3, path_b, sizeof(path_b)) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&wrap_queue, &out, path_out, sizeof(path_out), &payload_length) == AI_EVENT_QUEUE_OK);
    assert(out.source_sequence == 3u);
    assert(memcmp(path_out, path_b, sizeof(path_b)) == 0);
}

static void test_payload_buffer_too_small_preserves_record(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[2];
    uint8_t storage[256];
    ai_observed_event out;
    size_t payload_length = 0u;
    uint8_t small[2];
    uint8_t full[8];
    const uint8_t path[8] = {'C', 0, ':', 0, '\\', 0, 'x', 0};
    assert(ai_event_queue_init(&queue, slots, 2u, storage, sizeof(storage),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_OK);
    ai_observed_event file = make_file_event(1u, sizeof(path));
    assert(ai_event_queue_push(&queue, &file, path, sizeof(path)) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop(&queue, &out, small, sizeof(small), &payload_length)
        == AI_EVENT_QUEUE_BUFFER_TOO_SMALL);
    assert(payload_length == sizeof(path));
    assert(ai_event_queue_pop(&queue, &out, full, sizeof(full), &payload_length) == AI_EVENT_QUEUE_OK);
    assert(payload_length == sizeof(path));
    assert(memcmp(full, path, sizeof(path)) == 0);
}

static void test_event_validation_and_sequence_rejection(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[512];
    ai_event_queue_metrics metrics;
    init_process_queue(&queue, slots, 4u, storage, sizeof(storage));

    ai_observed_event event = make_process_event(1u, AI_EVENT_PROCESS_START);
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_DUPLICATE_SEQUENCE);
    event = make_process_event(0u, AI_EVENT_PROCESS_STOP);
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_INVALID_EVENT);
    ai_observed_event bad = make_process_event(2u, AI_EVENT_FILE_WRITE);
    assert(ai_event_queue_push(&queue, &bad, NULL, 0u) == AI_EVENT_QUEUE_INVALID_EVENT);
    bad = make_process_event(2u, AI_EVENT_PROCESS_STOP);
    bad.schema_version = 2u;
    assert(ai_event_queue_push(&queue, &bad, NULL, 0u) == AI_EVENT_QUEUE_INVALID_EVENT);
    bad = make_process_event(2u, AI_EVENT_PROCESS_STOP);
    bad.flags = 0x80000000u;
    assert(ai_event_queue_push(&queue, &bad, NULL, 0u) == AI_EVENT_QUEUE_INVALID_EVENT);

    ai_event_queue_get_metrics(&queue, &metrics);
    assert(metrics.queued_records == 1u);
    assert(metrics.duplicate_sequences == 1u);
    assert(metrics.invalid_records == 4u);
}

static void test_utf16_path_validation(void) {
    ai_observed_event event = make_file_event(1u, 4u);
    const uint8_t good[4] = {'C', 0, ':', 0};
    const uint8_t odd[3] = {'C', 0, ':'};
    const uint8_t embedded_null[4] = {'C', 0, 0, 0};
    const uint8_t unpaired_high[2] = {0x00, 0xD8};
    const uint8_t invalid_pair[4] = {0x00, 0xD8, 'A', 0};
    assert(ai_observed_event_validate(&event, good, sizeof(good),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_OK);
    assert(ai_observed_event_validate(&event, odd, sizeof(odd),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_INVALID_EVENT);
    assert(ai_observed_event_validate(&event, embedded_null, sizeof(embedded_null),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_INVALID_EVENT);
    event.payload_length = sizeof(unpaired_high);
    assert(ai_observed_event_validate(&event, unpaired_high, sizeof(unpaired_high),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_INVALID_EVENT);
    event.payload_length = sizeof(invalid_pair);
    assert(ai_observed_event_validate(&event, invalid_pair, sizeof(invalid_pair),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_INVALID_EVENT);
}

static void test_network_payload_validation(void) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_NETWORK_CONNECT;
    event.source = AI_EVENT_SOURCE_NETWORK;
    event.source_session_id = TEST_SESSION + 2u;
    event.source_sequence = 1u;
    event.observed_utc_100ns = TEST_UTC;
    event.observed_qpc = 42u;
    event.attribution = AI_EVENT_ATTRIBUTION_UNAVAILABLE;
    event.payload_type = AI_EVENT_PAYLOAD_NETWORK_V1;
    event.payload_length = sizeof(ai_observed_network_payload_v1);
    ai_observed_network_payload_v1 payload;
    memset(&payload, 0, sizeof(payload));
    payload.address_family = 4u;
    payload.protocol = 6u;
    assert(ai_observed_event_validate(&event, &payload, sizeof(payload),
        AI_EVENT_SOURCE_NETWORK, TEST_SESSION + 2u) == AI_EVENT_QUEUE_OK);
    payload.address_family = 5u;
    assert(ai_observed_event_validate(&event, &payload, sizeof(payload),
        AI_EVENT_SOURCE_NETWORK, TEST_SESSION + 2u) == AI_EVENT_QUEUE_INVALID_EVENT);
    payload.address_family = 6u;
    payload.protocol = 1u;
    assert(ai_observed_event_validate(&event, &payload, sizeof(payload),
        AI_EVENT_SOURCE_NETWORK, TEST_SESSION + 2u) == AI_EVENT_QUEUE_INVALID_EVENT);
}

static void test_metrics_and_source_session_mismatch(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[512];
    ai_event_queue_metrics metrics;
    init_process_queue(&queue, slots, 4u, storage, sizeof(storage));

    ai_observed_event event = make_process_event(1u, AI_EVENT_PROCESS_START);
    event.source_session_id++;
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_INVALID_EVENT);
    event = make_process_event(1u, AI_EVENT_PROCESS_START);
    assert(ai_event_queue_push(&queue, &event, NULL, 0u) == AI_EVENT_QUEUE_OK);
    ai_event_queue_get_metrics(&queue, &metrics);
    assert(metrics.queued_records == 1u);
    assert(metrics.queued_bytes == sizeof(ai_observed_event));
    assert(metrics.high_water_records == 1u);
    assert(metrics.high_water_bytes == sizeof(ai_observed_event));
    assert(metrics.invalid_records == 1u);
}

static void test_batch_dequeue_order_and_capacity(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[512];
    ai_observed_event events[2];
    size_t event_count = 99u;
    size_t payload_bytes = 99u;
    init_process_queue(&queue, slots, 4u, storage, sizeof(storage));

    ai_observed_event first = make_process_event(1u, AI_EVENT_PROCESS_START);
    ai_observed_event second = make_process_event(2u, AI_EVENT_PROCESS_STOP);
    assert(ai_event_queue_push(&queue, &first, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &second, NULL, 0u) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_pop_batch(&queue, events, 1u, NULL, 0u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_OK);
    assert(event_count == 1u);
    assert(payload_bytes == 0u);
    assert(events[0].source_sequence == 1u);

    assert(ai_event_queue_pop_batch(&queue, events, 2u, NULL, 0u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_OK);
    assert(event_count == 1u);
    assert(events[0].source_sequence == 2u);
    assert(ai_event_queue_pop_batch(&queue, events, 2u, NULL, 0u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_EMPTY);
    assert(event_count == 0u);
    assert(payload_bytes == 0u);
}

static void test_batch_payload_concatenation_and_partial_retry(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[4];
    uint8_t storage[512];
    ai_observed_event events[2];
    uint8_t payload_storage[16];
    size_t event_count = 0u;
    size_t payload_bytes = 0u;
    const uint8_t path_a[8] = {'C', 0, ':', 0, '\\', 0, 'a', 0};
    const uint8_t path_b[8] = {'D', 0, ':', 0, '\\', 0, 'b', 0};
    assert(ai_event_queue_init(&queue, slots, 4u, storage, sizeof(storage),
        AI_EVENT_SOURCE_FILE_ETW, TEST_SESSION + 1u) == AI_EVENT_QUEUE_OK);

    ai_observed_event first = make_file_event(1u, sizeof(path_a));
    ai_observed_event second = make_file_event(2u, sizeof(path_b));
    assert(ai_event_queue_push(&queue, &first, path_a, sizeof(path_a)) == AI_EVENT_QUEUE_OK);
    assert(ai_event_queue_push(&queue, &second, path_b, sizeof(path_b)) == AI_EVENT_QUEUE_OK);

    assert(ai_event_queue_pop_batch(&queue, events, 2u, payload_storage, 8u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_BUFFER_TOO_SMALL);
    assert(event_count == 1u);
    assert(payload_bytes == 8u);
    assert(events[0].source_sequence == 1u);
    assert(memcmp(payload_storage, path_a, sizeof(path_a)) == 0);

    assert(ai_event_queue_pop_batch(&queue, events, 2u, payload_storage, sizeof(payload_storage),
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_OK);
    assert(event_count == 1u);
    assert(payload_bytes == 8u);
    assert(events[0].source_sequence == 2u);
    assert(memcmp(payload_storage, path_b, sizeof(path_b)) == 0);
}

static void test_batch_invalid_arguments(void) {
    ai_event_queue queue;
    ai_event_queue_slot slots[2];
    uint8_t storage[256];
    ai_observed_event events[1];
    size_t event_count = 0u;
    size_t payload_bytes = 0u;
    init_process_queue(&queue, slots, 2u, storage, sizeof(storage));
    assert(ai_event_queue_pop_batch(&queue, NULL, 1u, NULL, 0u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_pop_batch(&queue, events, 0u, NULL, 0u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_pop_batch(&queue, events, 1u, NULL, 1u,
        &event_count, &payload_bytes) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
    assert(ai_event_queue_pop_batch(&queue, events, 1u, NULL, 0u,
        NULL, &payload_bytes) == AI_EVENT_QUEUE_INVALID_ARGUMENT);
}

int main(void) {
    test_init_validation();
    test_empty_and_basic_round_trip();
    test_manual_process_snapshot_source();
    test_wmi_process_source();
    test_record_count_limit_and_recovery();
    test_byte_limit_oversized_record_and_wraparound();
    test_payload_buffer_too_small_preserves_record();
    test_event_validation_and_sequence_rejection();
    test_utf16_path_validation();
    test_network_payload_validation();
    test_metrics_and_source_session_mismatch();
    test_batch_dequeue_order_and_capacity();
    test_batch_payload_concatenation_and_partial_retry();
    test_batch_invalid_arguments();
    puts("Observed-event queue tests passed.");
    return 0;
}

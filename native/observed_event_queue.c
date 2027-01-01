#include "observed_event_queue.h"

#include <limits.h>
#include <string.h>

_Static_assert(sizeof(ai_observed_event) == 88u, "ai_observed_event ABI layout changed");
_Static_assert(sizeof(ai_observed_network_payload_v1) == 44u, "network payload ABI layout changed");
_Static_assert(sizeof(ai_event_queue_slot) == 8u, "queue slot ABI layout changed");
_Static_assert(sizeof(ai_event_queue_metrics) == 56u, "queue metrics ABI layout changed");

static int ai_event_is_process_kind(uint16_t kind) {
    return kind == AI_EVENT_PROCESS_START || kind == AI_EVENT_PROCESS_STOP;
}
static int ai_event_is_file_kind(uint16_t kind) {
    return kind >= AI_EVENT_FILE_READ && kind <= AI_EVENT_FILE_RENAME;
}
static int ai_event_is_registry_kind(uint16_t kind) {
    return kind >= AI_EVENT_REGISTRY_CREATE_KEY && kind <= AI_EVENT_REGISTRY_DELETE_VALUE;
}
static int ai_event_is_network_kind(uint16_t kind) {
    return kind == AI_EVENT_NETWORK_CONNECT || kind == AI_EVENT_NETWORK_DISCONNECT;
}
static int ai_event_source_is_valid(uint32_t source) {
    return source >= AI_EVENT_SOURCE_PROCESS_ETW && source <= AI_EVENT_SOURCE_PROCESS_WMI;
}
static int ai_event_attribution_is_valid(uint32_t attribution) {
    return attribution <= AI_EVENT_ATTRIBUTION_AMBIGUOUS;
}
static uint16_t ai_read_u16le(const uint8_t *bytes) {
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8u));
}

static int ai_valid_utf16le_path(const uint8_t *bytes, size_t length) {
    if (bytes == NULL || length == 0u || (length & 1u) != 0u
        || length > AI_EVENT_MAX_PAYLOAD_BYTES) {
        return 0;
    }
    const size_t units = length / 2u;
    size_t i = 0u;
    while (i < units) {
        const uint16_t ch = ai_read_u16le(bytes + i * 2u);
        if (ch == 0u) return 0;
        if (ch >= 0xD800u && ch <= 0xDBFFu) {
            if (i + 1u >= units) return 0;
            const uint16_t low = ai_read_u16le(bytes + (i + 1u) * 2u);
            if (low < 0xDC00u || low > 0xDFFFu) return 0;
            i += 2u;
            continue;
        }
        if (ch >= 0xDC00u && ch <= 0xDFFFu) return 0;
        ++i;
    }
    return 1;
}

static void ai_atomic_update_max(atomic_uint_fast64_t *value, uint64_t candidate) {
    uint_fast64_t current = atomic_load_explicit(value, memory_order_relaxed);
    while (current < candidate
        && !atomic_compare_exchange_weak_explicit(
            value, &current, (uint_fast64_t)candidate,
            memory_order_relaxed, memory_order_relaxed
        )) {
        /* compare_exchange refreshes current on failure. */
    }
}

static void ai_ring_copy_in(
    uint8_t *storage, uint32_t capacity, uint64_t position,
    const void *source, size_t length
) {
    const size_t offset = (size_t)(position % capacity);
    const size_t first = length < ((size_t)capacity - offset)
        ? length : ((size_t)capacity - offset);
    memcpy(storage + offset, source, first);
    if (length > first) memcpy(storage, (const uint8_t *)source + first, length - first);
}

static void ai_ring_copy_out(
    const uint8_t *storage, uint32_t capacity, uint64_t position,
    void *destination, size_t length
) {
    const size_t offset = (size_t)(position % capacity);
    const size_t first = length < ((size_t)capacity - offset)
        ? length : ((size_t)capacity - offset);
    memcpy(destination, storage + offset, first);
    if (length > first) memcpy((uint8_t *)destination + first, storage, length - first);
}

ai_event_queue_status ai_observed_event_validate(
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length,
    uint32_t expected_source,
    uint64_t expected_session_id
) {
    if (event == NULL || !ai_event_source_is_valid(expected_source)
        || expected_session_id == 0u || payload_length > AI_EVENT_MAX_PAYLOAD_BYTES
        || (payload_length > 0u && payload == NULL)) {
        return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    }
    if (event->schema_version != AI_OBSERVED_EVENT_SCHEMA_VERSION
        || event->source != expected_source
        || event->source_session_id != expected_session_id
        || event->source_sequence == 0u
        || event->observed_utc_100ns == 0u
        || event->observed_qpc == 0u
        || event->payload_length != payload_length
        || event->payload_length > AI_EVENT_MAX_PAYLOAD_BYTES
        || event->reserved != 0u
        || !ai_event_attribution_is_valid(event->attribution)
        || (event->flags & ~AI_EVENT_FLAG_MASK) != 0u) {
        return AI_EVENT_QUEUE_INVALID_EVENT;
    }

    if (ai_event_is_process_kind(event->kind)) {
        return (expected_source == AI_EVENT_SOURCE_PROCESS_ETW
                || expected_source == AI_EVENT_SOURCE_PROCESS_SNAPSHOT
                || expected_source == AI_EVENT_SOURCE_PROCESS_WMI)
            && event->payload_type == AI_EVENT_PAYLOAD_NONE && payload_length == 0u
            ? AI_EVENT_QUEUE_OK : AI_EVENT_QUEUE_INVALID_EVENT;
    }
    if (ai_event_is_file_kind(event->kind)) {
        return expected_source == AI_EVENT_SOURCE_FILE_ETW
            && event->payload_type == AI_EVENT_PAYLOAD_UTF16_PATH
            && ai_valid_utf16le_path((const uint8_t *)payload, payload_length)
            ? AI_EVENT_QUEUE_OK : AI_EVENT_QUEUE_INVALID_EVENT;
    }
    if (ai_event_is_registry_kind(event->kind)) {
        return expected_source == AI_EVENT_SOURCE_REGISTRY_ETW
            && event->payload_type == AI_EVENT_PAYLOAD_UTF16_PATH
            && ai_valid_utf16le_path((const uint8_t *)payload, payload_length)
            ? AI_EVENT_QUEUE_OK : AI_EVENT_QUEUE_INVALID_EVENT;
    }
    if (ai_event_is_network_kind(event->kind)) {
        ai_observed_network_payload_v1 network;
        if (expected_source != AI_EVENT_SOURCE_NETWORK
            || event->payload_type != AI_EVENT_PAYLOAD_NETWORK_V1
            || payload_length != sizeof(network) || payload == NULL) {
            return AI_EVENT_QUEUE_INVALID_EVENT;
        }
        memcpy(&network, payload, sizeof(network));
        if ((network.address_family != 4u && network.address_family != 6u)
            || (network.protocol != 6u && network.protocol != 17u)) {
            return AI_EVENT_QUEUE_INVALID_EVENT;
        }
        return AI_EVENT_QUEUE_OK;
    }
    return AI_EVENT_QUEUE_INVALID_EVENT;
}

ai_event_queue_status ai_event_queue_init(
    ai_event_queue *queue,
    ai_event_queue_slot *slots,
    size_t slot_capacity,
    uint8_t *storage,
    size_t storage_capacity,
    uint32_t source,
    uint64_t source_session_id
) {
    if (queue == NULL || slots == NULL || storage == NULL
        || slot_capacity == 0u || slot_capacity > AI_EVENT_QUEUE_MAX_RECORDS
        || storage_capacity < sizeof(ai_observed_event)
        || storage_capacity > AI_EVENT_QUEUE_MAX_BYTES
        || storage_capacity > UINT32_MAX
        || !ai_event_source_is_valid(source) || source_session_id == 0u) {
        return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    }
    queue->slots = slots;
    queue->storage = storage;
    queue->slot_capacity = (uint32_t)slot_capacity;
    queue->storage_capacity = (uint32_t)storage_capacity;
    queue->source = source;
    queue->source_session_id = source_session_id;
    queue->last_source_sequence = 0u;
    atomic_init(&queue->write_sequence, 0u);
    atomic_init(&queue->read_sequence, 0u);
    atomic_init(&queue->write_bytes, 0u);
    atomic_init(&queue->read_bytes, 0u);
    atomic_init(&queue->dropped_count, 0u);
    atomic_init(&queue->invalid_count, 0u);
    atomic_init(&queue->duplicate_count, 0u);
    atomic_init(&queue->high_water_records, 0u);
    atomic_init(&queue->high_water_bytes, 0u);
    if (!atomic_is_lock_free(&queue->write_sequence)) {
        queue->initialized = 0u;
        return AI_EVENT_QUEUE_ATOMICS_UNSUPPORTED;
    }
    queue->initialized = 1u;
    return AI_EVENT_QUEUE_OK;
}

ai_event_queue_status ai_event_queue_push(
    ai_event_queue *queue,
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length
) {
    if (queue == NULL || queue->initialized != 1u) return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    const ai_event_queue_status validation = ai_observed_event_validate(
        event, payload, payload_length, queue->source, queue->source_session_id
    );
    if (validation != AI_EVENT_QUEUE_OK) {
        if (validation == AI_EVENT_QUEUE_INVALID_ARGUMENT || validation == AI_EVENT_QUEUE_INVALID_EVENT)
            (void)atomic_fetch_add_explicit(&queue->invalid_count, 1u, memory_order_relaxed);
        return validation;
    }
    if (event->source_sequence <= queue->last_source_sequence) {
        (void)atomic_fetch_add_explicit(&queue->duplicate_count, 1u, memory_order_relaxed);
        return AI_EVENT_QUEUE_DUPLICATE_SEQUENCE;
    }
    const size_t record_size = sizeof(*event) + payload_length;
    if (record_size > queue->storage_capacity) {
        (void)atomic_fetch_add_explicit(&queue->dropped_count, 1u, memory_order_relaxed);
        return AI_EVENT_QUEUE_FULL;
    }

    const uint64_t write_sequence = atomic_load_explicit(&queue->write_sequence, memory_order_relaxed);
    const uint64_t read_sequence = atomic_load_explicit(&queue->read_sequence, memory_order_acquire);
    const uint64_t write_bytes = atomic_load_explicit(&queue->write_bytes, memory_order_relaxed);
    const uint64_t read_bytes = atomic_load_explicit(&queue->read_bytes, memory_order_acquire);
    const uint64_t used_bytes = write_bytes - read_bytes;
    if (write_sequence - read_sequence >= queue->slot_capacity
        || used_bytes > queue->storage_capacity
        || (uint64_t)record_size > (uint64_t)queue->storage_capacity - used_bytes) {
        (void)atomic_fetch_add_explicit(&queue->dropped_count, 1u, memory_order_relaxed);
        return AI_EVENT_QUEUE_FULL;
    }

    const uint32_t slot_index = (uint32_t)(write_sequence % queue->slot_capacity);
    const uint32_t offset = (uint32_t)(write_bytes % queue->storage_capacity);
    ai_ring_copy_in(queue->storage, queue->storage_capacity, write_bytes, event, sizeof(*event));
    if (payload_length > 0u) {
        ai_ring_copy_in(queue->storage, queue->storage_capacity,
            write_bytes + sizeof(*event), payload, payload_length);
    }
    queue->slots[slot_index].offset = offset;
    queue->slots[slot_index].size = (uint32_t)record_size;

    const uint64_t new_write_bytes = write_bytes + (uint64_t)record_size;
    const uint64_t new_record_count = write_sequence - read_sequence + 1u;
    const uint64_t new_queued_bytes = new_write_bytes - read_bytes;
    queue->last_source_sequence = event->source_sequence;
    atomic_store_explicit(&queue->write_bytes, new_write_bytes, memory_order_relaxed);
    atomic_store_explicit(&queue->write_sequence, write_sequence + 1u, memory_order_release);
    ai_atomic_update_max(&queue->high_water_records, new_record_count);
    ai_atomic_update_max(&queue->high_water_bytes, new_queued_bytes);
    return AI_EVENT_QUEUE_OK;
}

ai_event_queue_status ai_event_queue_pop(
    ai_event_queue *queue,
    ai_observed_event *event_out,
    void *payload_out,
    size_t payload_capacity,
    size_t *payload_length_out
) {
    if (queue == NULL || queue->initialized != 1u || event_out == NULL
        || payload_length_out == NULL || (payload_capacity > 0u && payload_out == NULL)) {
        return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    }
    const uint64_t read_sequence = atomic_load_explicit(&queue->read_sequence, memory_order_relaxed);
    const uint64_t write_sequence = atomic_load_explicit(&queue->write_sequence, memory_order_acquire);
    if (read_sequence == write_sequence) {
        *payload_length_out = 0u;
        return AI_EVENT_QUEUE_EMPTY;
    }
    if (write_sequence - read_sequence > queue->slot_capacity) return AI_EVENT_QUEUE_CORRUPT;

    const uint32_t slot_index = (uint32_t)(read_sequence % queue->slot_capacity);
    const ai_event_queue_slot slot = queue->slots[slot_index];
    const uint64_t read_bytes = atomic_load_explicit(&queue->read_bytes, memory_order_relaxed);
    const uint64_t write_bytes = atomic_load_explicit(&queue->write_bytes, memory_order_acquire);
    if (slot.size < sizeof(*event_out) || slot.size > queue->storage_capacity
        || slot.offset >= queue->storage_capacity
        || slot.offset != (uint32_t)(read_bytes % queue->storage_capacity)
        || write_bytes - read_bytes < slot.size) {
        return AI_EVENT_QUEUE_CORRUPT;
    }

    ai_observed_event event;
    ai_ring_copy_out(queue->storage, queue->storage_capacity, read_bytes, &event, sizeof(event));
    const size_t payload_length = event.payload_length;
    if (payload_length > AI_EVENT_MAX_PAYLOAD_BYTES
        || slot.size != sizeof(event) + payload_length) {
        return AI_EVENT_QUEUE_CORRUPT;
    }
    *payload_length_out = payload_length;
    if (payload_length > payload_capacity) return AI_EVENT_QUEUE_BUFFER_TOO_SMALL;
    if (payload_length > 0u) {
        ai_ring_copy_out(queue->storage, queue->storage_capacity,
            read_bytes + sizeof(event), payload_out, payload_length);
    }
    if (ai_observed_event_validate(
        &event, payload_out, payload_length, queue->source, queue->source_session_id
    ) != AI_EVENT_QUEUE_OK) {
        return AI_EVENT_QUEUE_CORRUPT;
    }
    *event_out = event;
    atomic_store_explicit(&queue->read_bytes, read_bytes + slot.size, memory_order_release);
    atomic_store_explicit(&queue->read_sequence, read_sequence + 1u, memory_order_release);
    return AI_EVENT_QUEUE_OK;
}

ai_event_queue_status ai_event_queue_pop_batch(
    ai_event_queue *queue,
    ai_observed_event *events_out,
    size_t event_capacity,
    void *payload_storage,
    size_t payload_capacity,
    size_t *event_count_out,
    size_t *payload_bytes_out
) {
    if (event_count_out != NULL) *event_count_out = 0u;
    if (payload_bytes_out != NULL) *payload_bytes_out = 0u;
    if (queue == NULL || queue->initialized != 1u
        || events_out == NULL || event_capacity == 0u
        || event_capacity > AI_EVENT_QUEUE_MAX_RECORDS
        || (payload_capacity > 0u && payload_storage == NULL)
        || event_count_out == NULL || payload_bytes_out == NULL) {
        return AI_EVENT_QUEUE_INVALID_ARGUMENT;
    }

    size_t count = 0u;
    size_t bytes_used = 0u;
    while (count < event_capacity) {
        size_t next_payload_length = 0u;
        void *next_payload = payload_storage == NULL
            ? NULL : (uint8_t *)payload_storage + bytes_used;
        const size_t remaining = payload_capacity - bytes_used;
        const ai_event_queue_status status = ai_event_queue_pop(
            queue, &events_out[count], next_payload, remaining, &next_payload_length
        );
        if (status == AI_EVENT_QUEUE_EMPTY) {
            *event_count_out = count;
            *payload_bytes_out = bytes_used;
            return count == 0u ? AI_EVENT_QUEUE_EMPTY : AI_EVENT_QUEUE_OK;
        }
        if (status == AI_EVENT_QUEUE_BUFFER_TOO_SMALL) {
            *event_count_out = count;
            *payload_bytes_out = bytes_used;
            return AI_EVENT_QUEUE_BUFFER_TOO_SMALL;
        }
        if (status != AI_EVENT_QUEUE_OK) {
            *event_count_out = count;
            *payload_bytes_out = bytes_used;
            return status;
        }
        if (next_payload_length > remaining) {
            *event_count_out = count;
            *payload_bytes_out = bytes_used;
            return AI_EVENT_QUEUE_CORRUPT;
        }
        bytes_used += next_payload_length;
        ++count;
    }

    *event_count_out = count;
    *payload_bytes_out = bytes_used;
    return AI_EVENT_QUEUE_OK;
}

void ai_event_queue_get_metrics(const ai_event_queue *queue, ai_event_queue_metrics *metrics_out) {
    if (metrics_out == NULL) return;
    memset(metrics_out, 0, sizeof(*metrics_out));
    if (queue == NULL || queue->initialized != 1u) return;

    /* Read consumer cursors first so a concurrent pop cannot make the sampled
     * producer cursor appear older and cause an unsigned occupancy underflow. */
    const uint64_t read_sequence = atomic_load_explicit(&queue->read_sequence, memory_order_acquire);
    const uint64_t write_sequence = atomic_load_explicit(&queue->write_sequence, memory_order_acquire);
    const uint64_t read_bytes = atomic_load_explicit(&queue->read_bytes, memory_order_acquire);
    const uint64_t write_bytes = atomic_load_explicit(&queue->write_bytes, memory_order_acquire);
    const uint64_t sampled_records = write_sequence - read_sequence;
    const uint64_t sampled_bytes = write_bytes - read_bytes;
    /* Metrics are an approximate concurrent snapshot: a fast consumer and
     * producer can each advance between cursor loads. Clamp occupancy to the
     * actual capacities so observers never see impossible values. */
    metrics_out->queued_records = sampled_records > queue->slot_capacity
        ? queue->slot_capacity : sampled_records;
    metrics_out->queued_bytes = sampled_bytes > queue->storage_capacity
        ? queue->storage_capacity : sampled_bytes;
    metrics_out->dropped_records = atomic_load_explicit(&queue->dropped_count, memory_order_relaxed);
    metrics_out->invalid_records = atomic_load_explicit(&queue->invalid_count, memory_order_relaxed);
    metrics_out->duplicate_sequences = atomic_load_explicit(&queue->duplicate_count, memory_order_relaxed);
    metrics_out->high_water_records = atomic_load_explicit(&queue->high_water_records, memory_order_relaxed);
    metrics_out->high_water_bytes = atomic_load_explicit(&queue->high_water_bytes, memory_order_relaxed);
}

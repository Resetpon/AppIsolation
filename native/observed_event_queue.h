#ifndef APPI_OBSERVED_EVENT_QUEUE_H
#define APPI_OBSERVED_EVENT_QUEUE_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AI_OBSERVED_EVENT_SCHEMA_VERSION 1u
#define AI_EVENT_QUEUE_MAX_RECORDS 4096u
#define AI_EVENT_QUEUE_MAX_BYTES (8u * 1024u * 1024u)
#define AI_EVENT_MAX_PAYLOAD_BYTES (64u * 1024u)

typedef enum ai_event_source {
    AI_EVENT_SOURCE_PROCESS_ETW = 1u,
    AI_EVENT_SOURCE_FILE_ETW = 2u,
    AI_EVENT_SOURCE_REGISTRY_ETW = 3u,
    AI_EVENT_SOURCE_NETWORK = 4u,
    AI_EVENT_SOURCE_PROCESS_SNAPSHOT = 5u,
    AI_EVENT_SOURCE_PROCESS_WMI = 6u
} ai_event_source;

typedef enum ai_event_kind {
    AI_EVENT_PROCESS_START = 1u,
    AI_EVENT_PROCESS_STOP = 2u,
    AI_EVENT_FILE_READ = 16u,
    AI_EVENT_FILE_WRITE = 17u,
    AI_EVENT_FILE_CREATE = 18u,
    AI_EVENT_FILE_DELETE = 19u,
    AI_EVENT_FILE_RENAME = 20u,
    AI_EVENT_REGISTRY_CREATE_KEY = 32u,
    AI_EVENT_REGISTRY_DELETE_KEY = 33u,
    AI_EVENT_REGISTRY_SET_VALUE = 34u,
    AI_EVENT_REGISTRY_DELETE_VALUE = 35u,
    AI_EVENT_NETWORK_CONNECT = 48u,
    AI_EVENT_NETWORK_DISCONNECT = 49u
} ai_event_kind;

typedef enum ai_event_attribution {
    AI_EVENT_ATTRIBUTION_UNAVAILABLE = 0u,
    AI_EVENT_ATTRIBUTION_BEST_EFFORT = 1u,
    AI_EVENT_ATTRIBUTION_VERIFIED = 2u,
    AI_EVENT_ATTRIBUTION_AMBIGUOUS = 3u
} ai_event_attribution;

typedef enum ai_event_payload_type {
    AI_EVENT_PAYLOAD_NONE = 0u,
    AI_EVENT_PAYLOAD_UTF16_PATH = 1u, /* UTF-16LE bytes, no trailing NUL. */
    AI_EVENT_PAYLOAD_NETWORK_V1 = 2u /* Exact ai_observed_network_payload_v1 layout. */
} ai_event_payload_type;

enum {
    AI_EVENT_FLAG_TRUNCATED = 1u << 0,
    AI_EVENT_FLAG_LATE = 1u << 1,
    AI_EVENT_FLAG_DUPLICATE = 1u << 2,
    AI_EVENT_FLAG_SOURCE_LOSS = 1u << 3,
    AI_EVENT_FLAG_PARTIAL = 1u << 4,
    AI_EVENT_FLAG_MASK = (1u << 5) - 1u
};

/* Fixed-width and pointer-free for a future native/Blood FFI boundary. */
typedef struct ai_observed_event {
    uint16_t schema_version;
    uint16_t kind;
    uint32_t source;
    uint64_t source_session_id;
    uint64_t source_event_id; /* Zero when the provider has no stable event ID. */
    uint64_t source_sequence; /* Strictly increasing within source_session_id. */
    uint64_t observed_utc_100ns;
    uint64_t observed_qpc;
    uint32_t pid;
    uint32_t parent_pid;
    uint64_t process_creation_time_100ns; /* Zero when unavailable. */
    uint32_t attribution;
    uint32_t flags;
    uint32_t payload_type;
    uint32_t payload_length;
    int32_t operation_status;
    uint32_t reserved;
} ai_observed_event;

typedef struct ai_observed_network_payload_v1 {
    uint16_t address_family; /* 4 or 6, not platform AF_* constants. */
    uint16_t protocol;       /* IP protocol: 6 (TCP) or 17 (UDP). */
    uint32_t state;          /* Provider-defined; zero means unavailable. */
    uint16_t local_port;     /* Host byte order. */
    uint16_t remote_port;    /* Host byte order. */
    uint8_t local_address[16];
    uint8_t remote_address[16];
} ai_observed_network_payload_v1;

typedef struct ai_event_queue_slot {
    uint32_t offset;
    uint32_t size;
} ai_event_queue_slot;

/* One producer and one consumer only; use one queue per source/session.
 * All memory is caller-owned. No allocation or locks occur in push/pop.
 * Initialize/reset only when both producer and consumer are stopped. */
typedef struct ai_event_queue {
    ai_event_queue_slot *slots;
    uint8_t *storage;
    uint32_t slot_capacity;
    uint32_t storage_capacity;
    uint32_t source;
    uint64_t source_session_id;
    uint64_t last_source_sequence; /* Producer-owned under the SPSC contract. */
    atomic_uint_fast64_t write_sequence;
    atomic_uint_fast64_t read_sequence;
    atomic_uint_fast64_t write_bytes;
    atomic_uint_fast64_t read_bytes;
    atomic_uint_fast64_t dropped_count;
    atomic_uint_fast64_t invalid_count;
    atomic_uint_fast64_t duplicate_count;
    atomic_uint_fast64_t high_water_records;
    atomic_uint_fast64_t high_water_bytes;
    uint32_t initialized;
} ai_event_queue;

typedef enum ai_event_queue_status {
    AI_EVENT_QUEUE_OK = 0u,
    AI_EVENT_QUEUE_EMPTY = 1u,
    AI_EVENT_QUEUE_FULL = 2u,
    AI_EVENT_QUEUE_INVALID_ARGUMENT = 3u,
    AI_EVENT_QUEUE_INVALID_EVENT = 4u,
    AI_EVENT_QUEUE_DUPLICATE_SEQUENCE = 5u,
    AI_EVENT_QUEUE_BUFFER_TOO_SMALL = 6u,
    AI_EVENT_QUEUE_CORRUPT = 7u,
    AI_EVENT_QUEUE_ATOMICS_UNSUPPORTED = 8u
} ai_event_queue_status;

typedef struct ai_event_queue_metrics {
    uint64_t queued_records;
    uint64_t queued_bytes;
    uint64_t dropped_records;
    uint64_t invalid_records;
    uint64_t duplicate_sequences;
    uint64_t high_water_records;
    uint64_t high_water_bytes;
} ai_event_queue_metrics;

ai_event_queue_status ai_event_queue_init(
    ai_event_queue *queue,
    ai_event_queue_slot *slots,
    size_t slot_capacity,
    uint8_t *storage,
    size_t storage_capacity,
    uint32_t source,
    uint64_t source_session_id
);

ai_event_queue_status ai_observed_event_validate(
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length,
    uint32_t expected_source,
    uint64_t expected_session_id
);

ai_event_queue_status ai_event_queue_push(
    ai_event_queue *queue,
    const ai_observed_event *event,
    const void *payload,
    size_t payload_length
);

/* On BUFFER_TOO_SMALL, payload_length_out receives the required size and the
 * record remains queued. NULL payload_out is valid for an empty payload only. */
ai_event_queue_status ai_event_queue_pop(
    ai_event_queue *queue,
    ai_observed_event *event_out,
    void *payload_out,
    size_t payload_capacity,
    size_t *payload_length_out
);

/* Drain up to event_capacity records. Payloads are concatenated in payload_storage
 * in event order; each event's payload_length determines its slice. On
 * BUFFER_TOO_SMALL, any earlier records in this call have been consumed and
 * their counts/bytes are returned, while the first non-fitting record remains
 * queued. A full event array returns OK; call again to drain more. */
ai_event_queue_status ai_event_queue_pop_batch(
    ai_event_queue *queue,
    ai_observed_event *events_out,
    size_t event_capacity,
    void *payload_storage,
    size_t payload_capacity,
    size_t *event_count_out,
    size_t *payload_bytes_out
);

void ai_event_queue_get_metrics(const ai_event_queue *queue, ai_event_queue_metrics *metrics_out);

#ifdef __cplusplus
}
#endif

#endif

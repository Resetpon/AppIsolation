#ifndef APPI_PROCESS_INVENTORY_H
#define APPI_PROCESS_INVENTORY_H

#include <stddef.h>
#include <stdint.h>

#define AI_PROCESS_IMAGE_NAME_UNITS 260u
#define AI_PROCESS_PATH_UNITS 2048u
#define AI_PROCESS_MAX_ROWS 512u
#define AI_PROCESS_EVENT_MAX 1024u
#define AI_PROCESS_IDENTITY_UNAVAILABLE 0u
#define AI_PROCESS_IDENTITY_CAPTURED 1u

/* Flat, fixed-width process entry shared with Blood through the C ABI. */
typedef struct ai_process_record {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t thread_count;
    int32_t base_priority;
    uint64_t creation_time_100ns;
    uint32_t identity_status;
    uint32_t identity_error;
    uint32_t established_tcp_count;
    uint16_t image_name[AI_PROCESS_IMAGE_NAME_UNITS];
} ai_process_record;

#define AI_PROCESS_EVENT_STARTED 1u
#define AI_PROCESS_EVENT_EXITED 2u

typedef struct ai_process_event {
    uint32_t type;
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t identity_status;
    uint64_t creation_time_100ns;
    uint16_t image_name[AI_PROCESS_IMAGE_NAME_UNITS];
    uint16_t detected_at_utc[25];
    uint64_t detected_at_utc_100ns;
    uint64_t detected_qpc;
} ai_process_event;

#define AI_INSPECT_OK 0u
#define AI_INSPECT_INVALID_ARGUMENT 1u
#define AI_INSPECT_OPEN_FAILED 2u
#define AI_INSPECT_PATH_FAILED 3u
#define AI_INSPECT_TIMES_FAILED 4u
#define AI_INSPECT_PATH_TOO_LONG 5u
#define AI_INSPECT_IMAGE_MISMATCH 6u
#define AI_INSPECT_INSTANCE_MISMATCH 7u

uint32_t ai_process_snapshot(ai_process_record *records, size_t capacity);
uint32_t ai_format_utc_filetime(uint64_t utc_filetime_100ns, uint16_t output[25]);

uint32_t ai_process_diff(
    const ai_process_record *previous,
    size_t previous_capacity,
    size_t previous_count,
    const ai_process_record *current,
    size_t current_capacity,
    size_t current_count,
    ai_process_event *events,
    size_t event_capacity,
    uint32_t *events_dropped
);
uint32_t ai_process_tcp_counts(
    ai_process_record *records,
    size_t capacity,
    size_t process_count,
    uint32_t *established_total,
    uint32_t *win32_error
);
uint32_t ai_process_inspect(
    uint32_t pid,
    const uint16_t *expected_name,
    size_t expected_name_len,
    uint64_t expected_creation_time_100ns,
    uint16_t *path,
    size_t path_capacity,
    uint64_t *creation_time_100ns,
    uint32_t *win32_error
);

#endif

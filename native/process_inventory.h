#ifndef APPI_PROCESS_INVENTORY_H
#define APPI_PROCESS_INVENTORY_H

#include <stddef.h>
#include <stdint.h>

#define AI_PROCESS_IMAGE_NAME_UNITS 80u
#define AI_PROCESS_PATH_UNITS 2048u

/* Flat, fixed-width process entry shared with Blood through the C ABI. */
typedef struct ai_process_record {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t thread_count;
    int32_t base_priority;
    uint16_t image_name[AI_PROCESS_IMAGE_NAME_UNITS];
} ai_process_record;

/* Process-inspection status values. */
#define AI_INSPECT_OK 0u
#define AI_INSPECT_INVALID_ARGUMENT 1u
#define AI_INSPECT_OPEN_FAILED 2u
#define AI_INSPECT_PATH_FAILED 3u
#define AI_INSPECT_TIMES_FAILED 4u
#define AI_INSPECT_PATH_TOO_LONG 5u
#define AI_INSPECT_IMAGE_MISMATCH 6u

/* Returns the total number of entries, even when capacity truncates the output.
 * UINT32_MAX denotes an enumeration or argument error. */
uint32_t ai_process_snapshot(ai_process_record *records, size_t capacity);

/* Opens the target with PROCESS_QUERY_LIMITED_INFORMATION only. expected_name is the
 * basename from the Toolhelp snapshot. On success, returns a NUL-terminated Win32 path,
 * a process creation FILETIME (100 ns ticks since 1601-01-01 UTC), and ERROR_SUCCESS.
 * No process memory is read or written. path_capacity is measured in UTF-16 code units. */
uint32_t ai_process_inspect(
    uint32_t pid,
    const uint16_t *expected_name,
    size_t expected_name_len,
    uint16_t *path,
    size_t path_capacity,
    uint64_t *creation_time_100ns,
    uint32_t *win32_error
);

#endif

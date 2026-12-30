#ifndef APPI_PROCESS_INVENTORY_H
#define APPI_PROCESS_INVENTORY_H

#include <stddef.h>
#include <stdint.h>

#define AI_PROCESS_IMAGE_NAME_UNITS 80u

/* Flat, fixed-width record shared with Blood through the C ABI. */
typedef struct ai_process_record {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t thread_count;
    int32_t base_priority;
    uint16_t image_name[AI_PROCESS_IMAGE_NAME_UNITS];
} ai_process_record;

/* Returns the total number of entries, even when capacity truncates the output.
 * UINT32_MAX denotes an enumeration or argument error. */
uint32_t ai_process_snapshot(ai_process_record *records, size_t capacity);

#endif

#ifndef APPI_TEST_PROCESS_INVENTORY_H
#define APPI_TEST_PROCESS_INVENTORY_H
#include <stddef.h>
#include <stdint.h>
#define AI_PROCESS_IMAGE_NAME_UNITS 80u
typedef struct ai_process_record {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t thread_count;
    int32_t base_priority;
    uint16_t image_name[AI_PROCESS_IMAGE_NAME_UNITS];
} ai_process_record;
uint32_t ai_process_snapshot(ai_process_record *records, size_t capacity);
#endif

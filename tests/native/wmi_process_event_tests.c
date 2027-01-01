#include "wmi_process_event.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_start_with_full_fields(void) {
    ai_observed_event event;
    memset(&event, 0xA5, sizeof(event));
    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 4200u, 1200u, 1,
        133801234560000000ULL, 133801234560000111ULL, 900000u,
        17u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_OK);
    assert(event.schema_version == AI_OBSERVED_EVENT_SCHEMA_VERSION);
    assert(event.kind == AI_EVENT_PROCESS_START);
    assert(event.source == AI_EVENT_SOURCE_PROCESS_WMI);
    assert(event.source_session_id == 17u);
    assert(event.source_event_id == 0u);
    assert(event.source_sequence == 1u);
    assert(event.observed_utc_100ns == 133801234560000000ULL);
    assert(event.observed_qpc == 900000u);
    assert(event.pid == 4200u && event.parent_pid == 1200u);
    assert(event.process_creation_time_100ns == 0u);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_BEST_EFFORT);
    assert(event.flags == 0u);
    assert(event.payload_type == AI_EVENT_PAYLOAD_NONE);
    assert(event.payload_length == 0u);
    assert(event.operation_status == 0);
    assert(event.reserved == 0u);
}

static void test_stop_with_exit_status(void) {
    ai_observed_event event;
    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_STOP, 4200u, 1200u, 1,
        133801234560000000ULL, 0u, 900001u,
        17u, 2u, 0xC0000005u, 1, &event
    ) == AI_WMI_PROCESS_EVENT_OK);
    assert(event.kind == AI_EVENT_PROCESS_STOP);
    assert(event.operation_status == (int32_t)0xC0000005u);
    assert(event.flags == 0u);
}

static void test_missing_optional_fields_are_explicit(void) {
    ai_observed_event event;
    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 4200u, 0u, 0,
        0u, 133801234560000111ULL, 900002u,
        18u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_OK);
    assert(event.observed_utc_100ns == 133801234560000111ULL);
    assert((event.flags & AI_EVENT_FLAG_PARTIAL) != 0u);
    assert(event.process_creation_time_100ns == 0u);
    assert(event.attribution == AI_EVENT_ATTRIBUTION_BEST_EFFORT);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_STOP, 4200u, 1200u, 1,
        133801234560000000ULL, 0u, 900003u,
        18u, 2u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_OK);
    assert((event.flags & AI_EVENT_FLAG_PARTIAL) != 0u);
}

static void test_invalid_inputs_clear_output(void) {
    ai_observed_event event;
    memset(&event, 0xA5, sizeof(event));
    assert(ai_wmi_process_event_normalize(
        99u, 4200u, 1u, 1, 100u, 100u, 1u, 1u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_KIND);
    const ai_observed_event zero = {0};
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 0u, 1u, 1, 100u, 100u, 1u, 1u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT);
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 1u, 1u, 1, 100u, 100u, 0u, 1u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT);
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 1u, 1u, 1, 0u, 0u, 1u, 1u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_TIMESTAMP);
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 1u, 1u, 1, 100u, 100u, 1u, 0u, 1u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT);
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 1u, 1u, 1, 100u, 100u, 1u, 1u, 0u, 0u, 0, &event
    ) == AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT);
    assert(memcmp(&event, &zero, sizeof(event)) == 0);

    assert(ai_wmi_process_event_normalize(
        AI_EVENT_PROCESS_START, 1u, 1u, 1, 100u, 100u, 1u, 1u, 1u, 0u, 0, NULL
    ) == AI_WMI_PROCESS_EVENT_INVALID_ARGUMENT);
}

int main(void) {
    test_start_with_full_fields();
    test_stop_with_exit_status();
    test_missing_optional_fields_are_explicit();
    test_invalid_inputs_clear_output();
    puts("WMI process event normalization tests passed.");
    return 0;
}

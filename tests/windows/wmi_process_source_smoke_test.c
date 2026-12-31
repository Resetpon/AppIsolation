#define _WIN32_DCOM

#include "observed_event_pipeline.h"
#include "wmi_process_source.h"
#include "source_lifecycle.h"

#include <windows.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TEST_SOURCE_SESSION_ID UINT64_C(0x4150504957490001)
#define TEST_QUEUE_RECORD_CAPACITY 1024u
#define TEST_QUEUE_STORAGE_CAPACITY 90112u
#define TEST_EVENT_BATCH_CAPACITY 32u
#define TEST_CHILD_COUNT 12u
#define TEST_STARTUP_TIMEOUT_MS 10000u
#define TEST_PROCESS_TIMEOUT_MS 15000u
#define TEST_EVENT_TIMEOUT_MS 10000u

typedef struct test_observations {
    uint32_t child_pids[TEST_CHILD_COUNT];
    int process_exited[TEST_CHILD_COUNT];
    int start_seen[TEST_CHILD_COUNT];
    int stop_seen[TEST_CHILD_COUNT];
    uint32_t child_count;
    uint32_t queue_error;
} test_observations;

static size_t find_child_index(const test_observations *observations, uint32_t pid) {
    for (size_t index = 0u; index < observations->child_count; ++index) {
        if (observations->child_pids[index] == pid) return index;
    }
    return TEST_CHILD_COUNT;
}

static void drain_test_events(uint64_t queue_handle, test_observations *observations) {
    ai_observed_event events[TEST_EVENT_BATCH_CAPACITY];
    for (;;) {
        size_t event_count = 0u;
        size_t payload_bytes = 0u;
        const ai_event_queue_status status = ai_event_pipeline_pop_batch(
            queue_handle,
            events,
            TEST_EVENT_BATCH_CAPACITY,
            NULL,
            0u,
            &event_count,
            &payload_bytes
        );

        if (status == AI_EVENT_QUEUE_EMPTY) return;
        if (status != AI_EVENT_QUEUE_OK || payload_bytes != 0u) {
            observations->queue_error = (uint32_t)status;
            return;
        }
        if (event_count == 0u || event_count > TEST_EVENT_BATCH_CAPACITY) {
            observations->queue_error = AI_EVENT_QUEUE_CORRUPT;
            return;
        }

        for (size_t index = 0u; index < event_count; ++index) {
            const ai_observed_event *event = &events[index];
            if (event->source != AI_EVENT_SOURCE_PROCESS_WMI) continue;

            const size_t child_index = find_child_index(observations, event->pid);
            if (child_index >= observations->child_count) continue;

            if (event->kind == AI_EVENT_PROCESS_START) {
                observations->start_seen[child_index] = 1;
            } else if (event->kind == AI_EVENT_PROCESS_STOP) {
                observations->stop_seen[child_index] = 1;
            }
        }
    }
}

static int all_children_observed(const test_observations *observations) {
    if (observations->child_count != TEST_CHILD_COUNT) return 0;
    for (size_t index = 0u; index < observations->child_count; ++index) {
        if (!observations->process_exited[index]
            || !observations->start_seen[index]
            || !observations->stop_seen[index]) {
            return 0;
        }
    }
    return 1;
}

static uint32_t count_child_flags(
    const int flags[TEST_CHILD_COUNT],
    const test_observations *observations
) {
    uint32_t count = 0u;
    for (size_t index = 0u; index < observations->child_count; ++index) {
        if (flags[index]) ++count;
    }
    return count;
}

static int stop_source_and_drain(
    uint64_t source_handle,
    uint64_t queue_handle,
    uint32_t *win32_error,
    int32_t *hresult,
    test_observations *observations
) {
    for (unsigned attempt = 0u; attempt < 3u; ++attempt) {
        const ai_wmi_process_source_status status = ai_wmi_process_source_stop(
            source_handle, 5000u, win32_error, hresult
        );
        if (status == AI_WMI_SOURCE_OK) {
            drain_test_events(queue_handle, observations);
            return 1;
        }
        if (status != AI_WMI_SOURCE_STOP_TIMEOUT
            && status != AI_WMI_SOURCE_WAIT_FAILED) {
            return 0;
        }
    }
    return 0;
}

static void print_result(
    int passed,
    const test_observations *observations,
    uint32_t source_state,
    uint64_t events_seen,
    uint64_t malformed_events,
    uint64_t source_dropped,
    const ai_event_queue_metrics *metrics,
    uint32_t source_status,
    uint32_t win32_error,
    int32_t hresult,
    uint32_t queue_status
) {
    const uint32_t exited_count = count_child_flags(observations->process_exited, observations);
    const uint32_t start_count = count_child_flags(observations->start_seen, observations);
    const uint32_t stop_count = count_child_flags(observations->stop_seen, observations);

    printf(
        "{\"test\":\"native WMI process burst smoke test\","
        "\"passed\":%s,"
        "\"expected_children\":%u,"
        "\"created_children\":%u,"
        "\"naturally_exited_children\":%u,"
        "\"start_events_seen\":%u,"
        "\"stop_events_seen\":%u,"
        "\"children\":[",
        passed ? "true" : "false",
        (unsigned)TEST_CHILD_COUNT,
        (unsigned)observations->child_count,
        (unsigned)exited_count,
        (unsigned)start_count,
        (unsigned)stop_count
    );

    for (size_t index = 0u; index < observations->child_count; ++index) {
        printf(
            "%s{\"pid\":%lu,\"process_exited\":%s,\"start_event_seen\":%s,\"stop_event_seen\":%s}",
            index == 0u ? "" : ",",
            (unsigned long)observations->child_pids[index],
            observations->process_exited[index] ? "true" : "false",
            observations->start_seen[index] ? "true" : "false",
            observations->stop_seen[index] ? "true" : "false"
        );
    }

    printf(
        "],"
        "\"source_state\":%lu,"
        "\"events_seen\":%llu,"
        "\"malformed_events\":%llu,"
        "\"source_queue_dropped\":%llu,"
        "\"queue_dropped_records\":%llu,"
        "\"queue_invalid_records\":%llu,"
        "\"queue_duplicate_sequences\":%llu,"
        "\"queue_high_water_records\":%llu,"
        "\"source_status\":%lu,"
        "\"win32_error\":%lu,"
        "\"hresult\":%ld,"
        "\"queue_status\":%lu}\n",
        (unsigned long)source_state,
        (unsigned long long)events_seen,
        (unsigned long long)malformed_events,
        (unsigned long long)source_dropped,
        (unsigned long long)metrics->dropped_records,
        (unsigned long long)metrics->invalid_records,
        (unsigned long long)metrics->duplicate_sequences,
        (unsigned long long)metrics->high_water_records,
        (unsigned long)source_status,
        (unsigned long)win32_error,
        (long)hresult,
        (unsigned long)queue_status
    );
}

int main(void) {
    test_observations observations;
    PROCESS_INFORMATION process_info[TEST_CHILD_COUNT];
    STARTUPINFOW startup_info;
    ZeroMemory(&observations, sizeof(observations));
    ZeroMemory(process_info, sizeof(process_info));
    ZeroMemory(&startup_info, sizeof(startup_info));
    startup_info.cb = sizeof(startup_info);

    uint32_t create_status = 0u;
    const uint64_t queue_handle = ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_WMI,
        TEST_SOURCE_SESSION_ID,
        TEST_QUEUE_RECORD_CAPACITY,
        TEST_QUEUE_STORAGE_CAPACITY,
        &create_status
    );
    if (queue_handle == 0u || create_status != AI_EVENT_PIPELINE_OK) {
        const ai_event_queue_metrics empty_metrics = {0};
        print_result(
            0, &observations, AI_SOURCE_FAILED, 0u, 0u, 0u,
            &empty_metrics, create_status, 0u, 0, 0u
        );
        return 1;
    }

    uint64_t source_handle = 0u;
    uint32_t win32_error = 0u;
    int32_t hresult = 0;
    const ai_wmi_process_source_status start_status = ai_wmi_process_source_start(
        queue_handle, &source_handle, &win32_error, &hresult
    );
    if (start_status != AI_WMI_SOURCE_OK || source_handle == 0u) {
        const ai_event_queue_metrics empty_metrics = {0};
        (void)ai_event_pipeline_destroy(queue_handle);
        print_result(
            0, &observations, AI_SOURCE_FAILED, 0u, 0u, 0u,
            &empty_metrics, (uint32_t)start_status, win32_error, hresult, 0u
        );
        return 2;
    }

    uint32_t source_state = AI_SOURCE_STARTING;
    uint64_t events_seen = 0u;
    uint64_t malformed_events = 0u;
    uint64_t source_dropped = 0u;
    uint32_t queue_status = 0u;
    const ULONGLONG startup_deadline = GetTickCount64() + TEST_STARTUP_TIMEOUT_MS;
    while (GetTickCount64() < startup_deadline) {
        const ai_wmi_process_source_status status = ai_wmi_process_source_get_status(
            source_handle,
            &source_state,
            &win32_error,
            &hresult,
            &events_seen,
            &malformed_events,
            &source_dropped,
            &queue_status
        );
        if (status != AI_WMI_SOURCE_OK
            || source_state == AI_SOURCE_RUNNING
            || source_state == AI_SOURCE_DEGRADED
            || source_state == AI_SOURCE_FAILED) {
            break;
        }
        Sleep(50u);
    }

    if (source_state == AI_SOURCE_RUNNING || source_state == AI_SOURCE_DEGRADED) {
        for (size_t index = 0u; index < TEST_CHILD_COUNT; ++index) {
            WCHAR command_line[] =
                L"cmd.exe /d /c \"ping -n 3 127.0.0.1 > nul\"";
            if (!CreateProcessW(
                NULL,
                command_line,
                NULL,
                NULL,
                FALSE,
                CREATE_NO_WINDOW,
                NULL,
                NULL,
                &startup_info,
                &process_info[index]
            )) {
                win32_error = GetLastError();
                break;
            }

            observations.child_pids[index] = process_info[index].dwProcessId;
            ++observations.child_count;
            CloseHandle(process_info[index].hThread);
            process_info[index].hThread = NULL;
        }
    }

    const ULONGLONG process_deadline = GetTickCount64() + TEST_PROCESS_TIMEOUT_MS;
    while (observations.child_count > 0u
        && GetTickCount64() < process_deadline) {
        drain_test_events(queue_handle, &observations);

        uint32_t active_processes = 0u;
        for (size_t index = 0u; index < observations.child_count; ++index) {
            if (observations.process_exited[index] || process_info[index].hProcess == NULL) {
                continue;
            }

            const DWORD wait_result = WaitForSingleObject(process_info[index].hProcess, 0u);
            if (wait_result == WAIT_OBJECT_0) {
                observations.process_exited[index] = 1;
                CloseHandle(process_info[index].hProcess);
                process_info[index].hProcess = NULL;
            } else if (wait_result == WAIT_FAILED) {
                win32_error = GetLastError();
            } else {
                ++active_processes;
            }
        }

        if (active_processes == 0u) break;
        Sleep(50u);
    }

    for (size_t index = 0u; index < observations.child_count; ++index) {
        if (process_info[index].hProcess != NULL) {
            (void)TerminateProcess(process_info[index].hProcess, ERROR_TIMEOUT);
            (void)WaitForSingleObject(process_info[index].hProcess, 5000u);
            CloseHandle(process_info[index].hProcess);
            process_info[index].hProcess = NULL;
        }
    }

    if (observations.child_count > 0u) {
        const ULONGLONG event_deadline = GetTickCount64() + TEST_EVENT_TIMEOUT_MS;
        while (GetTickCount64() < event_deadline
            && !all_children_observed(&observations)) {
            drain_test_events(queue_handle, &observations);
            if (observations.queue_error != 0u) break;
            Sleep(50u);
        }
    }

    const ai_wmi_process_source_status snapshot_status = ai_wmi_process_source_get_status(
        source_handle,
        &source_state,
        &win32_error,
        &hresult,
        &events_seen,
        &malformed_events,
        &source_dropped,
        &queue_status
    );
    if (snapshot_status != AI_WMI_SOURCE_OK) source_state = AI_SOURCE_FAILED;

    const int stopped = stop_source_and_drain(
        source_handle, queue_handle, &win32_error, &hresult, &observations
    );

    ai_event_queue_metrics metrics = {0};
    const ai_event_pipeline_status metrics_status =
        ai_event_pipeline_get_metrics(queue_handle, &metrics);

    const uint32_t observed_exits = count_child_flags(observations.process_exited, &observations);
    const int passed = observations.child_count == TEST_CHILD_COUNT
        && observed_exits == TEST_CHILD_COUNT
        && all_children_observed(&observations)
        && source_state == AI_SOURCE_RUNNING
        && observations.queue_error == 0u
        && malformed_events == 0u
        && source_dropped == 0u
        && queue_status == AI_EVENT_QUEUE_OK
        && metrics_status == AI_EVENT_PIPELINE_OK
        && metrics.dropped_records == 0u
        && metrics.invalid_records == 0u
        && metrics.duplicate_sequences == 0u
        && stopped;

    if (!stopped) {
        print_result(
            0, &observations, source_state, events_seen, malformed_events,
            source_dropped, &metrics, (uint32_t)AI_WMI_SOURCE_STOP_TIMEOUT,
            win32_error, hresult, observations.queue_error
        );
        /* Do not destroy a queue that may still have a live worker producer. */
        return 3;
    }

    const ai_event_pipeline_status destroy_status =
        ai_event_pipeline_destroy(queue_handle);
    print_result(
        passed && destroy_status == AI_EVENT_PIPELINE_OK,
        &observations, source_state, events_seen, malformed_events,
        source_dropped, &metrics, (uint32_t)snapshot_status, win32_error, hresult,
        observations.queue_error != 0u ? observations.queue_error
            : (queue_status != 0u ? queue_status : (uint32_t)destroy_status)
    );

    return passed && destroy_status == AI_EVENT_PIPELINE_OK ? 0 : 4;
}

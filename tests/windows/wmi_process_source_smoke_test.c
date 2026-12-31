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
#define TEST_STARTUP_TIMEOUT_MS 10000u
#define TEST_PROCESS_TIMEOUT_MS 15000u
#define TEST_EVENT_TIMEOUT_MS 7000u

typedef struct test_observations {
    uint32_t child_pid;
    int start_seen;
    int stop_seen;
    uint32_t queue_error;
} test_observations;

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
            if (event->source != AI_EVENT_SOURCE_PROCESS_WMI
                || event->pid != observations->child_pid) {
                continue;
            }
            if (event->kind == AI_EVENT_PROCESS_START) observations->start_seen = 1;
            if (event->kind == AI_EVENT_PROCESS_STOP) observations->stop_seen = 1;
        }
    }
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
    uint32_t child_pid,
    int process_exited,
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
    printf(
        "{\"test\":\"native WMI process source smoke test\","
        "\"passed\":%s,"
        "\"child_pid\":%lu,"
        "\"process_exited\":%s,"
        "\"start_event_seen\":%s,"
        "\"stop_event_seen\":%s,"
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
        passed ? "true" : "false",
        (unsigned long)child_pid,
        process_exited ? "true" : "false",
        observations->start_seen ? "true" : "false",
        observations->stop_seen ? "true" : "false",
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
        const test_observations empty_observations = {0};
        print_result(
            0, 0u, 0, &empty_observations, AI_SOURCE_FAILED,
            0u, 0u, 0u, &empty_metrics,
            create_status, 0u, 0, 0u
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
        const test_observations empty_observations = {0};
        (void)ai_event_pipeline_destroy(queue_handle);
        print_result(
            0, 0u, 0, &empty_observations, AI_SOURCE_FAILED,
            0u, 0u, 0u, &empty_metrics,
            (uint32_t)start_status, win32_error, hresult, 0u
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
        if (status != AI_WMI_SOURCE_OK || (source_state == AI_SOURCE_RUNNING || source_state == AI_SOURCE_DEGRADED)
            || source_state == AI_SOURCE_FAILED) {
            break;
        }
        Sleep(50u);
    }

    test_observations observations = {0};
    observations.queue_error = 0u;
    int process_exited = 0;
    int process_started = 0;
    PROCESS_INFORMATION process_info;
    STARTUPINFOW startup_info;
    ZeroMemory(&process_info, sizeof(process_info));
    ZeroMemory(&startup_info, sizeof(startup_info));
    startup_info.cb = sizeof(startup_info);

    if (source_state == AI_SOURCE_RUNNING || source_state == AI_SOURCE_DEGRADED) {
        WCHAR command_line[] =
            L"cmd.exe /d /c \"ping -n 3 127.0.0.1 > nul\"";
        if (CreateProcessW(
            NULL,
            command_line,
            NULL,
            NULL,
            FALSE,
            CREATE_NO_WINDOW,
            NULL,
            NULL,
            &startup_info,
            &process_info
        )) {
            process_started = 1;
            observations.child_pid = process_info.dwProcessId;
            const ULONGLONG process_deadline =
                GetTickCount64() + TEST_PROCESS_TIMEOUT_MS;
            while (GetTickCount64() < process_deadline) {
                drain_test_events(queue_handle, &observations);
                const DWORD wait_result = WaitForSingleObject(process_info.hProcess, 0u);
                if (wait_result == WAIT_OBJECT_0) {
                    process_exited = 1;
                    break;
                }
                if (wait_result == WAIT_FAILED) {
                win32_error = GetLastError();
                break;
            }
                Sleep(50u);
            }

            if (!process_exited) {
                (void)TerminateProcess(process_info.hProcess, ERROR_TIMEOUT);
                (void)WaitForSingleObject(process_info.hProcess, 5000u);
            }
            CloseHandle(process_info.hThread);
            CloseHandle(process_info.hProcess);
        } else {
            win32_error = GetLastError();
        }
    }

    if (process_started && process_exited) {
        const ULONGLONG event_deadline = GetTickCount64() + TEST_EVENT_TIMEOUT_MS;
        while (GetTickCount64() < event_deadline
            && (!observations.start_seen || !observations.stop_seen)) {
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

    const int passed = process_started && process_exited
        && observations.start_seen && observations.stop_seen
        && observations.queue_error == 0u
        && stopped
        && metrics_status == AI_EVENT_PIPELINE_OK;

    if (!stopped) {
        print_result(
            0, observations.child_pid, process_exited, &observations,
            source_state, events_seen, malformed_events, source_dropped,
            &metrics, (uint32_t)AI_WMI_SOURCE_STOP_TIMEOUT,
            win32_error, hresult, observations.queue_error
        );
        /* Do not destroy a queue that may still have a live worker producer. */
        return 3;
    }

    const ai_event_pipeline_status destroy_status =
        ai_event_pipeline_destroy(queue_handle);
    print_result(
        passed && destroy_status == AI_EVENT_PIPELINE_OK,
        observations.child_pid, process_exited, &observations,
        source_state, events_seen, malformed_events, source_dropped,
        &metrics, (uint32_t)start_status, win32_error, hresult,
        observations.queue_error != 0u ? observations.queue_error
            : (queue_status != 0u ? queue_status : (uint32_t)destroy_status)
    );

    return passed && destroy_status == AI_EVENT_PIPELINE_OK ? 0 : 4;
}

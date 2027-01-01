#include "observed_event_pipeline.h"
#include "process_snapshot_source.h"
#include "source_lifecycle.h"

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TEST_SESSION_ID UINT64_C(0x41505050534e4150)
#define TEST_QUEUE_RECORDS 1024u
#define TEST_QUEUE_BYTES (1024u * 1024u)
#define TEST_INTERVAL_MS 500u
#define TEST_TIMEOUT_MS 20000u
#define TEST_BATCH 64u

static int is_effective_administrator(void) {
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID administrators = NULL;
    BOOL member = FALSE;
    if (!AllocateAndInitializeSid(&authority, 2u, SECURITY_BUILTIN_DOMAIN_RID,
        DOMAIN_ALIAS_RID_ADMINS, 0u, 0u, 0u, 0u, 0u, 0u, &administrators)) return -1;
    const BOOL checked = CheckTokenMembership(NULL, administrators, &member);
    FreeSid(administrators);
    return checked ? (member ? 1 : 0) : -1;
}

static int drain_for_pid(uint64_t queue, uint32_t pid, int *started, int *stopped) {
    ai_observed_event events[TEST_BATCH];
    for (;;) {
        size_t count = 0u, bytes = 0u;
        const ai_event_queue_status status = ai_event_pipeline_pop_batch(
            queue, events, TEST_BATCH, NULL, 0u, &count, &bytes);
        if (status == AI_EVENT_QUEUE_EMPTY) return 1;
        if (status != AI_EVENT_QUEUE_OK || bytes != 0u) return 0;
        for (size_t i = 0u; i < count; ++i) {
            if (events[i].source != AI_EVENT_SOURCE_PROCESS_SNAPSHOT || events[i].pid != pid) continue;
            if (events[i].kind == AI_EVENT_PROCESS_START) *started = 1;
            if (events[i].kind == AI_EVENT_PROCESS_STOP) *stopped = 1;
        }
    }
}

int main(void) {
    const int admin = is_effective_administrator();
    if (admin != 0) {
        printf("{\"test\":\"unprivileged Toolhelp snapshot source smoke test\",\"passed\":false,\"reason\":\"effective token is elevated or membership check failed\",\"administrator_role_detected\":%s}\n", admin == 1 ? "true" : "unknown");
        return 2;
    }
    uint32_t queue_status = 0u;
    const uint64_t queue = ai_event_pipeline_create(AI_EVENT_SOURCE_PROCESS_SNAPSHOT,
        TEST_SESSION_ID, TEST_QUEUE_RECORDS, TEST_QUEUE_BYTES, &queue_status);
    if (queue == 0u || queue_status != AI_EVENT_PIPELINE_OK) return 3;

    uint64_t source = 0u;
    uint32_t win32_error = 0u;
    const ai_process_snapshot_source_status invalid_interval =
        ai_process_snapshot_source_start(queue, 499u, &source, &win32_error);
    if (invalid_interval != AI_PROCESS_SNAPSHOT_SOURCE_INVALID_ARGUMENT || source != 0u) {
        (void)ai_event_pipeline_destroy(queue); return 4;
    }
    const ai_process_snapshot_source_status start_status =
        ai_process_snapshot_source_start(queue, TEST_INTERVAL_MS, &source, &win32_error);
    if (start_status != AI_PROCESS_SNAPSHOT_SOURCE_OK || source == 0u) {
        (void)ai_event_pipeline_destroy(queue);
        printf("{\"test\":\"unprivileged Toolhelp snapshot source smoke test\",\"passed\":false,\"stage\":\"start\",\"source_status\":%u,\"win32_error\":%lu}\n", (unsigned)start_status, (unsigned long)win32_error);
        return 5;
    }

    uint32_t state = AI_SOURCE_STARTING, last_queue_status = 0u;
    uint64_t samples = 0u, missed = 0u, inferred = 0u, dropped = 0u, last_success = 0u;
    ULONGLONG deadline = GetTickCount64() + TEST_TIMEOUT_MS;
    do {
        (void)ai_process_snapshot_source_get_status(source, &state, &win32_error,
            &samples, &missed, &inferred, &dropped, &last_success, &last_queue_status);
        if (samples > 0u && state != AI_SOURCE_STARTING) break;
        Sleep(25u);
    } while (GetTickCount64() < deadline);
    if (samples == 0u || (state != AI_SOURCE_RUNNING && state != AI_SOURCE_DEGRADED)) {
        uint32_t stop_error = 0u;
        (void)ai_process_snapshot_source_stop(source, 5000u, &stop_error);
        (void)ai_event_pipeline_destroy(queue);
        printf("{\"test\":\"unprivileged Toolhelp snapshot source smoke test\",\"passed\":false,\"stage\":\"baseline\",\"state\":%u,\"samples\":%llu,\"missed\":%llu,\"win32_error\":%lu}\n", state, (unsigned long long)samples, (unsigned long long)missed, (unsigned long)win32_error);
        return 6;
    }

    STARTUPINFOW startup; PROCESS_INFORMATION process;
    ZeroMemory(&startup, sizeof(startup)); ZeroMemory(&process, sizeof(process)); startup.cb = sizeof(startup);
    WCHAR command[] = L"cmd.exe /d /c \"ping -n 6 127.0.0.1 > nul\"";
    if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        win32_error = GetLastError(); uint32_t stop_error = 0u;
        (void)ai_process_snapshot_source_stop(source, 5000u, &stop_error);
        (void)ai_event_pipeline_destroy(queue); return 7;
    }
    const uint32_t child_pid = process.dwProcessId; CloseHandle(process.hThread);
    int start_seen = 0, stop_seen = 0, child_exited = 0;
    deadline = GetTickCount64() + TEST_TIMEOUT_MS;
    while (GetTickCount64() < deadline && !stop_seen) {
        if (!drain_for_pid(queue, child_pid, &start_seen, &stop_seen)) break;
        const DWORD wait = WaitForSingleObject(process.hProcess, 0u);
        if (wait == WAIT_OBJECT_0) child_exited = 1;
        Sleep(50u);
    }
    if (!child_exited) { (void)TerminateProcess(process.hProcess, ERROR_TIMEOUT); (void)WaitForSingleObject(process.hProcess, 5000u); }
    CloseHandle(process.hProcess);
    deadline = GetTickCount64() + TEST_TIMEOUT_MS;
    while (GetTickCount64() < deadline && !stop_seen) { if (!drain_for_pid(queue, child_pid, &start_seen, &stop_seen)) break; Sleep(50u); }

    const ai_process_snapshot_source_status stop_status = ai_process_snapshot_source_stop(source, 5000u, &win32_error);
    if (stop_status == AI_PROCESS_SNAPSHOT_SOURCE_OK) (void)drain_for_pid(queue, child_pid, &start_seen, &stop_seen);
    ai_event_queue_metrics metrics; ZeroMemory(&metrics, sizeof(metrics));
    (void)ai_event_pipeline_get_metrics(queue, &metrics);
    const int passed = child_exited && start_seen && stop_seen && stop_status == AI_PROCESS_SNAPSHOT_SOURCE_OK
        && samples >= 2u && last_success != 0u && dropped == 0u && metrics.dropped_records == 0u
        && metrics.invalid_records == 0u && metrics.duplicate_sequences == 0u;
    printf("{\"test\":\"unprivileged Toolhelp snapshot source smoke test\",\"passed\":%s,\"administrator_role_detected\":false,\"child_pid\":%lu,\"child_exited_naturally\":%s,\"start_event_seen\":%s,\"stop_event_seen\":%s,\"source_state_before_stop\":%u,\"samples_completed\":%llu,\"missed_samples\":%llu,\"events_inferred\":%llu,\"source_queue_dropped\":%llu,\"queue_dropped_records\":%llu,\"queue_invalid_records\":%llu,\"queue_duplicate_sequences\":%llu,\"last_success_utc_100ns\":%llu,\"last_queue_status\":%u,\"stop_status\":%u,\"win32_error\":%lu}\n",
        passed ? "true" : "false", (unsigned long)child_pid, child_exited ? "true" : "false",
        start_seen ? "true" : "false", stop_seen ? "true" : "false", state,
        (unsigned long long)samples, (unsigned long long)missed, (unsigned long long)inferred,
        (unsigned long long)dropped, (unsigned long long)metrics.dropped_records,
        (unsigned long long)metrics.invalid_records, (unsigned long long)metrics.duplicate_sequences,
        (unsigned long long)last_success, last_queue_status, (unsigned)stop_status, (unsigned long)win32_error);
    const ai_event_pipeline_status destroy_status = ai_event_pipeline_destroy(queue);
    return passed && destroy_status == AI_EVENT_PIPELINE_OK ? 0 : 8;
}

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>
#include <iphlpapi.h>
#include <stdint.h>
#include <limits.h>
#include <string.h>
#include "process_inventory.h"

/*
 * Read-only telemetry bridge for the Blood application.
 * Process inspection requests only PROCESS_QUERY_LIMITED_INFORMATION.
 * No process memory is read or written; no process is suspended or terminated.
 * No files, registry keys, firewall settings or network traffic are modified.
 */

_Static_assert(sizeof(ai_process_record) == 560u, "ai_process_record ABI layout changed");
_Static_assert(offsetof(ai_process_record, image_name) == 36u, "ai_process_record field offsets changed");
_Static_assert(sizeof(ai_process_event) == 616u, "ai_process_event ABI layout changed");
_Static_assert(offsetof(ai_process_event, image_name) == 24u, "ai_process_event field offsets changed");
_Static_assert(offsetof(ai_process_event, detected_at_utc) == 544u, "ai_process_event field offsets changed");
_Static_assert(sizeof(WCHAR) == sizeof(uint16_t), "Windows WCHAR must be 16 bits");

static void ai_copy_process_entry(ai_process_record *out, const PROCESSENTRY32W *entry) {
    ZeroMemory(out, sizeof(*out));
    out->pid = entry->th32ProcessID;
    out->parent_pid = entry->th32ParentProcessID;
    out->thread_count = entry->cntThreads;
    out->base_priority = (int32_t)entry->pcPriClassBase;

    /* Keep a NUL-terminated UTF-16 basename. Never copy beyond the ABI field. */
    for (size_t i = 0u; i + 1u < AI_PROCESS_IMAGE_NAME_UNITS; ++i) {
        const WCHAR ch = entry->szExeFile[i];
        out->image_name[i] = (uint16_t)ch;
        if (ch == 0) {
            return;
        }
    }
    out->image_name[AI_PROCESS_IMAGE_NAME_UNITS - 1u] = 0u;
}

/* Capture a best-effort instance baseline while the row is being built.
 * Access-denied and exited processes remain visible but have an unavailable identity. */
static void ai_capture_process_identity(ai_process_record *out) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, out->pid);
    if (process == NULL) {
        out->identity_error = GetLastError();
        return;
    }
    FILETIME creation_time;
    FILETIME exit_time;
    FILETIME kernel_time;
    FILETIME user_time;
    if (!GetProcessTimes(process, &creation_time, &exit_time, &kernel_time, &user_time)) {
        out->identity_error = GetLastError();
        CloseHandle(process);
        return;
    }
    out->creation_time_100ns =
        ((uint64_t)creation_time.dwHighDateTime << 32u)
        | (uint64_t)creation_time.dwLowDateTime;
    out->identity_status = AI_PROCESS_IDENTITY_CAPTURED;
    out->identity_error = ERROR_SUCCESS;
    CloseHandle(process);
}

uint32_t ai_process_snapshot(ai_process_record *records, size_t capacity) {
    if (records == NULL && capacity != 0u) {
        return UINT32_MAX;
    }

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return UINT32_MAX;
    }

    PROCESSENTRY32W entry;
    ZeroMemory(&entry, sizeof(entry));
    entry.dwSize = sizeof(entry);

    uint32_t count = 0u;
    BOOL has_entry = Process32FirstW(snapshot, &entry);
    if (!has_entry) {
        const DWORD first_error = GetLastError();
        CloseHandle(snapshot);
        return first_error == ERROR_NO_MORE_FILES ? 0u : UINT32_MAX;
    }

    do {
        if (count >= UINT32_MAX - 1u) {
            CloseHandle(snapshot);
            return UINT32_MAX;
        }
        if (records != NULL && (size_t)count < capacity) {
            ai_copy_process_entry(&records[count], &entry);
            ai_capture_process_identity(&records[count]);
        }
        ++count;
        SetLastError(ERROR_SUCCESS);
    } while (Process32NextW(snapshot, &entry));

    const DWORD enumeration_error = GetLastError();
    CloseHandle(snapshot);
    return enumeration_error == ERROR_NO_MORE_FILES ? count : UINT32_MAX;
}

uint32_t ai_process_count(void) {
    return ai_process_snapshot(NULL, 0u);
}


#define AI_PROCESS_DIFF_BUCKET_COUNT 1024u

typedef struct ai_process_diff_bucket {
    uint32_t pid;
    uint32_t row_index_plus_one;
} ai_process_diff_bucket;

static size_t ai_process_diff_hash(uint32_t pid) {
    return (size_t)((pid * 2654435761u) & (AI_PROCESS_DIFF_BUCKET_COUNT - 1u));
}

static size_t ai_process_name_length(const uint16_t *name) {
    size_t length = 0u;
    while (length < AI_PROCESS_IMAGE_NAME_UNITS && name[length] != 0u) {
        ++length;
    }
    return length;
}

static BOOL ai_process_image_name_changed(const ai_process_record *left, const ai_process_record *right) {
    const size_t left_length = ai_process_name_length(left->image_name);
    const size_t right_length = ai_process_name_length(right->image_name);
    if (left_length == 0u || right_length == 0u) {
        return left_length != right_length ? TRUE : FALSE;
    }
    if (left_length > (size_t)INT_MAX || right_length > (size_t)INT_MAX) {
        return FALSE;
    }
    const int comparison = CompareStringOrdinal(
        (LPCWCH)left->image_name, (int)left_length,
        (LPCWCH)right->image_name, (int)right_length,
        TRUE
    );
    return comparison == 0 || comparison == CSTR_EQUAL ? FALSE : TRUE;
}

static void ai_format_event_detection_time(const FILETIME *time_value, uint16_t output[25]) {
    SYSTEMTIME utc;
    ZeroMemory(&utc, sizeof(utc));
    if (!FileTimeToSystemTime(time_value, &utc)) {
        return;
    }
    const WORD year = utc.wYear;
    output[0] = (uint16_t)('0' + ((year / 1000u) % 10u));
    output[1] = (uint16_t)('0' + ((year / 100u) % 10u));
    output[2] = (uint16_t)('0' + ((year / 10u) % 10u));
    output[3] = (uint16_t)('0' + (year % 10u));
    output[4] = '-';
    output[5] = (uint16_t)('0' + (utc.wMonth / 10u));
    output[6] = (uint16_t)('0' + (utc.wMonth % 10u));
    output[7] = '-';
    output[8] = (uint16_t)('0' + (utc.wDay / 10u));
    output[9] = (uint16_t)('0' + (utc.wDay % 10u));
    output[10] = ' ';
    output[11] = (uint16_t)('0' + (utc.wHour / 10u));
    output[12] = (uint16_t)('0' + (utc.wHour % 10u));
    output[13] = ':';
    output[14] = (uint16_t)('0' + (utc.wMinute / 10u));
    output[15] = (uint16_t)('0' + (utc.wMinute % 10u));
    output[16] = ':';
    output[17] = (uint16_t)('0' + (utc.wSecond / 10u));
    output[18] = (uint16_t)('0' + (utc.wSecond % 10u));
    output[19] = ' ';
    output[20] = 'U';
    output[21] = 'T';
    output[22] = 'C';
    output[23] = 0u;
}

uint32_t ai_format_utc_filetime(uint64_t utc_filetime_100ns, uint16_t output[25]) {
    if (output == NULL) return 1u;
    ZeroMemory(output, 25u * sizeof(output[0]));
    if (utc_filetime_100ns == 0u) return 1u;
    FILETIME file_time;
    file_time.dwLowDateTime = (DWORD)(utc_filetime_100ns & 0xFFFFFFFFu);
    file_time.dwHighDateTime = (DWORD)(utc_filetime_100ns >> 32u);
    ai_format_event_detection_time(&file_time, output);
    return output[22] == (uint16_t)'C' && output[23] == 0u ? 0u : 2u;
}

static void ai_emit_process_event(
    const ai_process_record *row,
    uint32_t type,
    const FILETIME *detected_at,
    uint64_t detected_qpc,
    ai_process_event *events,
    size_t event_capacity,
    uint32_t *stored_count,
    uint32_t *events_dropped
) {
    if ((size_t)*stored_count >= event_capacity) {
        if (*events_dropped != UINT32_MAX) {
            ++(*events_dropped);
        }
        return;
    }

    ai_process_event *event = &events[*stored_count];
    ZeroMemory(event, sizeof(*event));
    event->type = type;
    event->pid = row->pid;
    event->parent_pid = row->parent_pid;
    event->identity_status = row->identity_status;
    event->creation_time_100ns = row->creation_time_100ns;
    memcpy(event->image_name, row->image_name, sizeof(event->image_name));
    ai_format_event_detection_time(detected_at, event->detected_at_utc);
    event->detected_at_utc_100ns =
        ((uint64_t)detected_at->dwHighDateTime << 32u)
        | (uint64_t)detected_at->dwLowDateTime;
    event->detected_qpc = detected_qpc;
    ++(*stored_count);
}

/* Compare two successful, bounded snapshots. This reports observed deltas, not
 * real-time ETW events: a process that starts and exits between snapshots is unseen.
 * Equal PIDs with unavailable timestamps and the same basename are treated as the
 * same instance because the available evidence cannot prove PID reuse. */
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
) {
    if (events_dropped == NULL) {
        return UINT32_MAX;
    }
    *events_dropped = 0u;
    if (previous_capacity > AI_PROCESS_MAX_ROWS || current_capacity > AI_PROCESS_MAX_ROWS
        || previous_count > previous_capacity || current_count > current_capacity
        || previous_count > AI_PROCESS_MAX_ROWS || current_count > AI_PROCESS_MAX_ROWS
        || (previous_count > 0u && previous == NULL)
        || (current_count > 0u && current == NULL)
        || event_capacity > AI_PROCESS_EVENT_MAX
        || (event_capacity > 0u && events == NULL)) {
        return UINT32_MAX;
    }

    ai_process_diff_bucket current_buckets[AI_PROCESS_DIFF_BUCKET_COUNT];
    ai_process_diff_bucket previous_buckets[AI_PROCESS_DIFF_BUCKET_COUNT];
    BOOL current_matched[AI_PROCESS_MAX_ROWS];
    ZeroMemory(current_buckets, sizeof(current_buckets));
    ZeroMemory(previous_buckets, sizeof(previous_buckets));
    ZeroMemory(current_matched, sizeof(current_matched));

    for (size_t i = 0u; i < current_count; ++i) {
        size_t slot = ai_process_diff_hash(current[i].pid);
        size_t probes = 0u;
        while (probes < AI_PROCESS_DIFF_BUCKET_COUNT
            && current_buckets[slot].row_index_plus_one != 0u
            && current_buckets[slot].pid != current[i].pid) {
            slot = (slot + 1u) & (AI_PROCESS_DIFF_BUCKET_COUNT - 1u);
            ++probes;
        }
        if (probes == AI_PROCESS_DIFF_BUCKET_COUNT
            || current_buckets[slot].row_index_plus_one != 0u) {
            return UINT32_MAX; /* Invalid or duplicate PID in current snapshot. */
        }
        current_buckets[slot].pid = current[i].pid;
        current_buckets[slot].row_index_plus_one = (uint32_t)i + 1u;
    }

    for (size_t i = 0u; i < previous_count; ++i) {
        size_t slot = ai_process_diff_hash(previous[i].pid);
        size_t probes = 0u;
        while (probes < AI_PROCESS_DIFF_BUCKET_COUNT
            && previous_buckets[slot].row_index_plus_one != 0u
            && previous_buckets[slot].pid != previous[i].pid) {
            slot = (slot + 1u) & (AI_PROCESS_DIFF_BUCKET_COUNT - 1u);
            ++probes;
        }
        if (probes == AI_PROCESS_DIFF_BUCKET_COUNT
            || previous_buckets[slot].row_index_plus_one != 0u) {
            return UINT32_MAX; /* Invalid or duplicate PID in previous snapshot. */
        }
        previous_buckets[slot].pid = previous[i].pid;
        previous_buckets[slot].row_index_plus_one = (uint32_t)i + 1u;
    }

    FILETIME detected_at;
    LARGE_INTEGER detected_qpc;
    GetSystemTimeAsFileTime(&detected_at);
    ZeroMemory(&detected_qpc, sizeof(detected_qpc));
    (void)QueryPerformanceCounter(&detected_qpc);
    const uint64_t detected_qpc_value = detected_qpc.QuadPart > 0
        ? (uint64_t)detected_qpc.QuadPart : 0u;
    uint32_t stored_count = 0u;

    /* Exits are emitted before starts, so PID reuse appears as an exit/start pair. */
    for (size_t i = 0u; i < previous_count; ++i) {
        const ai_process_record *old_row = &previous[i];
        size_t slot = ai_process_diff_hash(old_row->pid);
        size_t probes = 0u;
        while (probes < AI_PROCESS_DIFF_BUCKET_COUNT
            && current_buckets[slot].row_index_plus_one != 0u
            && current_buckets[slot].pid != old_row->pid) {
            slot = (slot + 1u) & (AI_PROCESS_DIFF_BUCKET_COUNT - 1u);
            ++probes;
        }
        if (probes == AI_PROCESS_DIFF_BUCKET_COUNT
            || current_buckets[slot].row_index_plus_one == 0u) {
            ai_emit_process_event(
                old_row, AI_PROCESS_EVENT_EXITED, &detected_at, detected_qpc_value,
                events, event_capacity, &stored_count, events_dropped
            );
            continue;
        }

        const size_t current_index = (size_t)current_buckets[slot].row_index_plus_one - 1u;
        const ai_process_record *new_row = &current[current_index];
        current_matched[current_index] = TRUE;
        const BOOL creation_time_changed =
            old_row->creation_time_100ns != 0u
            && new_row->creation_time_100ns != 0u
            && old_row->creation_time_100ns != new_row->creation_time_100ns;
        const BOOL image_name_changed = ai_process_image_name_changed(old_row, new_row);
        if (creation_time_changed || image_name_changed) {
            ai_emit_process_event(
                old_row, AI_PROCESS_EVENT_EXITED, &detected_at, detected_qpc_value,
                events, event_capacity, &stored_count, events_dropped
            );
            ai_emit_process_event(
                new_row, AI_PROCESS_EVENT_STARTED, &detected_at, detected_qpc_value,
                events, event_capacity, &stored_count, events_dropped
            );
        }
    }

    for (size_t i = 0u; i < current_count; ++i) {
        if (!current_matched[i]) {
            ai_emit_process_event(
                &current[i], AI_PROCESS_EVENT_STARTED, &detected_at, detected_qpc_value,
                events, event_capacity, &stored_count, events_dropped
            );
        }
    }
    return stored_count;
}

static uint32_t ai_inspect_fail(uint32_t status, DWORD error, uint32_t *win32_error) {
    *win32_error = error;
    return status;
}

uint32_t ai_process_inspect(
    uint32_t pid,
    const uint16_t *expected_name,
    size_t expected_name_len,
    uint64_t expected_creation_time_100ns,
    uint16_t *path,
    size_t path_capacity,
    uint64_t *creation_time_100ns,
    uint32_t *win32_error
) {
    if (pid == 0u || expected_name == NULL || expected_name_len == 0u
        || expected_name_len > (size_t)INT_MAX || path == NULL || path_capacity < 2u
        || path_capacity > (size_t)INT_MAX || creation_time_100ns == NULL
        || win32_error == NULL) {
        return AI_INSPECT_INVALID_ARGUMENT;
    }

    *creation_time_100ns = 0u;
    *win32_error = ERROR_SUCCESS;
    path[0] = 0u;

    /* Query-only access: deliberately excludes VM_READ/VM_WRITE/TERMINATE rights. */
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == NULL) {
        return ai_inspect_fail(AI_INSPECT_OPEN_FAILED, GetLastError(), win32_error);
    }

    DWORD path_chars = (DWORD)path_capacity;
    if (!QueryFullProcessImageNameW(process, 0u, (LPWSTR)path, &path_chars)) {
        const DWORD error = GetLastError();
        CloseHandle(process);
        path[0] = 0u;
        return ai_inspect_fail(
            error == ERROR_INSUFFICIENT_BUFFER ? AI_INSPECT_PATH_TOO_LONG : AI_INSPECT_PATH_FAILED,
            error,
            win32_error
        );
    }

    if (path_chars == 0u || (size_t)path_chars >= path_capacity) {
        CloseHandle(process);
        path[0] = 0u;
        return ai_inspect_fail(AI_INSPECT_PATH_FAILED, ERROR_INVALID_DATA, win32_error);
    }
    path[path_chars] = 0u;

    FILETIME creation_time;
    FILETIME exit_time;
    FILETIME kernel_time;
    FILETIME user_time;
    if (!GetProcessTimes(process, &creation_time, &exit_time, &kernel_time, &user_time)) {
        const DWORD error = GetLastError();
        CloseHandle(process);
        path[0] = 0u;
        return ai_inspect_fail(AI_INSPECT_TIMES_FAILED, error, win32_error);
    }

    const uint64_t actual_creation_time_100ns =
        ((uint64_t)creation_time.dwHighDateTime << 32u)
        | (uint64_t)creation_time.dwLowDateTime;
    /* A nonzero snapshot baseline detects PID reuse after the baseline was captured.
     * Zero means Windows denied or could not provide query access during refresh. */
    if (expected_creation_time_100ns != 0u
        && actual_creation_time_100ns != expected_creation_time_100ns) {
        *creation_time_100ns = actual_creation_time_100ns;
        CloseHandle(process);
        path[0] = 0u;
        return AI_INSPECT_INSTANCE_MISMATCH;
    }
    /* Compare the path basename against the Toolhelp snapshot, ordinally and case-insensitively. */
    size_t basename_start = 0u;
    for (size_t i = 0u; i < (size_t)path_chars; ++i) {
        if (path[i] == (uint16_t)'\\' || path[i] == (uint16_t)'/') {
            basename_start = i + 1u;
        }
    }
    const size_t basename_len = (size_t)path_chars - basename_start;
    const int compare_result = CompareStringOrdinal(
        (LPCWCH)(path + basename_start),
        (int)basename_len,
        (LPCWCH)expected_name,
        (int)expected_name_len,
        TRUE
    );
    if (compare_result == 0) {
        const DWORD error = GetLastError();
        CloseHandle(process);
        path[0] = 0u;
        return ai_inspect_fail(AI_INSPECT_PATH_FAILED, error, win32_error);
    }
    if (compare_result != CSTR_EQUAL) {
        CloseHandle(process);
        path[0] = 0u;
        return AI_INSPECT_IMAGE_MISMATCH;
    }

    *creation_time_100ns = actual_creation_time_100ns;
    CloseHandle(process);
    return AI_INSPECT_OK;
}


#define AI_TCP_TABLE_MAX_BYTES (32u * 1024u * 1024u)
#define AI_PROCESS_PID_BUCKET_COUNT 1024u

typedef struct ai_process_pid_bucket {
    uint32_t pid;
    uint32_t row_index_plus_one;
} ai_process_pid_bucket;

static size_t ai_process_pid_hash(uint32_t pid) {
    return (size_t)((pid * 2654435761u) & (AI_PROCESS_PID_BUCKET_COUNT - 1u));
}

/* Load one bounded IPv4 owner-PID TCP-table snapshot. */
static DWORD ai_load_tcp_table(PMIB_TCPTABLE_OWNER_PID *out_table, DWORD *out_bytes) {
    *out_table = NULL;
    *out_bytes = 0u;

    DWORD required = 0u;
    DWORD result = GetExtendedTcpTable(
        NULL, &required, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0
    );
    if (result == NO_ERROR) {
        return required == 0u ? NO_ERROR : ERROR_INVALID_DATA;
    }
    if (result != ERROR_INSUFFICIENT_BUFFER) {
        return result;
    }

    const size_t table_offset = offsetof(MIB_TCPTABLE_OWNER_PID, table);
    if ((size_t)required < table_offset) {
        return ERROR_INVALID_DATA;
    }
    if (required > AI_TCP_TABLE_MAX_BYTES) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    PMIB_TCPTABLE_OWNER_PID table = (PMIB_TCPTABLE_OWNER_PID)HeapAlloc(
        GetProcessHeap(), HEAP_ZERO_MEMORY, (size_t)required
    );
    if (table == NULL) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    DWORD actual_bytes = required;
    result = GetExtendedTcpTable(
        table, &actual_bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0
    );
    if (result != NO_ERROR) {
        (void)HeapFree(GetProcessHeap(), 0u, table);
        return result;
    }
    if ((size_t)actual_bytes < table_offset || actual_bytes > required
        || table->dwNumEntries > ((size_t)actual_bytes - table_offset) / sizeof(MIB_TCPROW_OWNER_PID)) {
        (void)HeapFree(GetProcessHeap(), 0u, table);
        return ERROR_INVALID_DATA;
    }

    *out_table = table;
    *out_bytes = actual_bytes;
    return NO_ERROR;
}

/* Return a Win32 status; 0 means the PID-mapped IPv4 TCP snapshot is valid. */
uint32_t ai_process_tcp_counts(
    ai_process_record *records,
    size_t capacity,
    size_t process_count,
    uint32_t *established_total,
    uint32_t *win32_error
) {
    if (established_total == NULL || win32_error == NULL
        || (records == NULL && (capacity != 0u || process_count != 0u))
        || process_count > capacity || process_count > AI_PROCESS_MAX_ROWS) {
        if (win32_error != NULL) {
            *win32_error = ERROR_INVALID_PARAMETER;
        }
        return ERROR_INVALID_PARAMETER;
    }

    *established_total = 0u;
    *win32_error = ERROR_SUCCESS;

    ai_process_pid_bucket buckets[AI_PROCESS_PID_BUCKET_COUNT];
    ZeroMemory(buckets, sizeof(buckets));

    for (size_t i = 0u; i < process_count; ++i) {
        records[i].established_tcp_count = 0u;
        const uint32_t pid = records[i].pid;
        if (pid == 0u) {
            continue;
        }

        size_t slot = ai_process_pid_hash(pid);
        size_t probes = 0u;
        while (probes < AI_PROCESS_PID_BUCKET_COUNT
            && buckets[slot].pid != 0u && buckets[slot].pid != pid) {
            slot = (slot + 1u) & (AI_PROCESS_PID_BUCKET_COUNT - 1u);
            ++probes;
        }
        if (probes == AI_PROCESS_PID_BUCKET_COUNT) {
            *win32_error = ERROR_INVALID_DATA;
            return ERROR_INVALID_DATA;
        }
        buckets[slot].pid = pid;
        buckets[slot].row_index_plus_one = (uint32_t)i + 1u;
    }

    PMIB_TCPTABLE_OWNER_PID table = NULL;
    DWORD table_bytes = 0u;
    DWORD result = ai_load_tcp_table(&table, &table_bytes);
    if (result != NO_ERROR) {
        *win32_error = result;
        return result;
    }
    if (table == NULL) {
        return NO_ERROR;
    }

    const size_t table_offset = offsetof(MIB_TCPTABLE_OWNER_PID, table);
    const size_t available_rows =
        ((size_t)table_bytes - table_offset) / sizeof(MIB_TCPROW_OWNER_PID);

    if ((size_t)table->dwNumEntries > available_rows) {
        result = ERROR_INVALID_DATA;
        goto cleanup_tcp_table;
    }

    for (DWORD i = 0u; i < table->dwNumEntries; ++i) {
        const MIB_TCPROW_OWNER_PID *connection = &table->table[i];
        if (connection->dwState != MIB_TCP_STATE_ESTAB) {
            continue;
        }
        if (*established_total == UINT32_MAX) {
            result = ERROR_ARITHMETIC_OVERFLOW;
            goto cleanup_tcp_table;
        }
        ++(*established_total);

        const uint32_t pid = connection->dwOwningPid;
        if (pid == 0u || process_count == 0u) {
            continue;
        }

        size_t slot = ai_process_pid_hash(pid);
        size_t probes = 0u;
        while (probes < AI_PROCESS_PID_BUCKET_COUNT && buckets[slot].pid != 0u) {
            if (buckets[slot].pid == pid) {
                const uint32_t row_index = buckets[slot].row_index_plus_one - 1u;
                if (records[row_index].established_tcp_count == UINT32_MAX) {
                    result = ERROR_ARITHMETIC_OVERFLOW;
                    goto cleanup_tcp_table;
                }
                ++records[row_index].established_tcp_count;
                break;
            }
            slot = (slot + 1u) & (AI_PROCESS_PID_BUCKET_COUNT - 1u);
            ++probes;
        }
    }

cleanup_tcp_table:
    (void)HeapFree(GetProcessHeap(), 0u, table);
    if (result != NO_ERROR) {
        *win32_error = result;
        *established_total = 0u;
        for (size_t i = 0u; i < process_count; ++i) {
            records[i].established_tcp_count = 0u;
        }
    }
    return result;
}

uint32_t ai_established_tcp_count(void) {
    uint32_t total = 0u;
    uint32_t win32_error = ERROR_SUCCESS;
    const uint32_t result = ai_process_tcp_counts(NULL, 0u, 0u, &total, &win32_error);
    return result == NO_ERROR ? total : UINT32_MAX;
}

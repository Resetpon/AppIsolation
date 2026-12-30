#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>
#include <iphlpapi.h>
#include <stdint.h>
#include <limits.h>
#include "process_inventory.h"

/*
 * Read-only telemetry bridge for the Blood application.
 * Process inspection requests only PROCESS_QUERY_LIMITED_INFORMATION.
 * No process memory is read or written; no process is suspended or terminated.
 * No files, registry keys, firewall settings or network traffic are modified.
 */

_Static_assert(sizeof(ai_process_record) == 552u, "ai_process_record ABI layout changed");
_Static_assert(offsetof(ai_process_record, image_name) == 32u, "ai_process_record field offsets changed");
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

uint32_t ai_established_tcp_count(void) {
    DWORD bytes = 0;
    DWORD result = GetExtendedTcpTable(
        NULL,
        &bytes,
        FALSE,
        AF_INET,
        TCP_TABLE_OWNER_PID_ALL,
        0
    );
    if (result == NO_ERROR && bytes == 0) {
        return 0;
    }
    if (result != ERROR_INSUFFICIENT_BUFFER || bytes == 0) {
        return UINT32_MAX;
    }

    PMIB_TCPTABLE_OWNER_PID table = (PMIB_TCPTABLE_OWNER_PID)HeapAlloc(
        GetProcessHeap(),
        HEAP_ZERO_MEMORY,
        bytes
    );
    if (table == NULL) {
        return UINT32_MAX;
    }

    result = GetExtendedTcpTable(
        table,
        &bytes,
        FALSE,
        AF_INET,
        TCP_TABLE_OWNER_PID_ALL,
        0
    );

    uint32_t count = UINT32_MAX;
    if (result == NO_ERROR) {
        count = 0;
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            if (table->table[i].dwState == MIB_TCP_STATE_ESTAB && count < UINT32_MAX - 1u) {
                ++count;
            }
        }
    }

    HeapFree(GetProcessHeap(), 0, table);
    return count;
}

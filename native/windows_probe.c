#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>
#include <iphlpapi.h>
#include <stdint.h>
#include "process_inventory.h"

/*
 * Read-only telemetry bridge for the Blood application.
 * No process handles are opened for modification, no files/registry keys are
 * changed, and no network traffic is intercepted.
 */

_Static_assert(sizeof(ai_process_record) == 176u, "ai_process_record ABI layout changed");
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
        }
        ++count;
        /* Toolhelp's FALSE return is considered normal only for NO_MORE_FILES. */
        SetLastError(ERROR_SUCCESS);
    } while (Process32NextW(snapshot, &entry));

    const DWORD enumeration_error = GetLastError();
    CloseHandle(snapshot);
    return enumeration_error == ERROR_NO_MORE_FILES ? count : UINT32_MAX;
}

uint32_t ai_process_count(void) {
    return ai_process_snapshot(NULL, 0u);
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

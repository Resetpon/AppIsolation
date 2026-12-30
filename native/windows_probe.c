#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>
#include <iphlpapi.h>
#include <stdint.h>

/*
 * Read-only telemetry bridge for the Blood application.
 * No process handles are opened for modification, no files/registry keys are
 * changed, and no network traffic is intercepted.
 */

uint32_t ai_process_count(void) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return UINT32_MAX;
    }

    PROCESSENTRY32W entry;
    ZeroMemory(&entry, sizeof(entry));
    entry.dwSize = sizeof(entry);

    uint32_t count = 0;
    if (!Process32FirstW(snapshot, &entry)) {
        CloseHandle(snapshot);
        return UINT32_MAX;
    }

    do {
        if (count < UINT32_MAX - 1u) {
            ++count;
        }
        SetLastError(ERROR_SUCCESS);
    } while (Process32NextW(snapshot, &entry));

    /* FALSE is the normal end only when Toolhelp reports ERROR_NO_MORE_FILES. */
    const DWORD enumeration_error = GetLastError();
    CloseHandle(snapshot);
    return enumeration_error == ERROR_NO_MORE_FILES ? count : UINT32_MAX;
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

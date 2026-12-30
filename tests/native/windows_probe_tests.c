#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "windows.h"
#include "tlhelp32.h"
#include "iphlpapi.h"

uint32_t ai_process_count(void);
uint32_t ai_established_tcp_count(void);

enum {
    TEST_OK = 0,
    TEST_SNAPSHOT_FAIL = 1,
    TEST_PROCESS_FIRST_FAIL = 2,
    TEST_TCP_QUERY_FAIL = 3,
    TEST_TCP_SECOND_QUERY_FAIL = 4,
    TEST_PROCESS_NEXT_FAIL = 5
};

static int g_mode;
static unsigned g_processes;
static unsigned g_process_cursor;
static unsigned g_close_count;
static unsigned g_heap_alloc_count;
static unsigned g_heap_free_count;
static int g_heap_alloc_fail;
static unsigned g_tcp_states[16];
static unsigned g_tcp_entries;
static unsigned g_tcp_call_count;
static DWORD g_last_error;

static HANDLE test_handle(void) { return (HANDLE)(uintptr_t)0x1234u; }

HANDLE GetProcessHeap(void) { return (HANDLE)(uintptr_t)0x4321u; }

void SetLastError(DWORD error) { g_last_error = error; }
DWORD GetLastError(void) { return g_last_error; }

void *HeapAlloc(HANDLE heap, DWORD flags, size_t bytes) {
    (void)heap;
    ++g_heap_alloc_count;
    if (g_heap_alloc_fail) return NULL;
    if ((flags & HEAP_ZERO_MEMORY) != 0u) return calloc(1u, bytes);
    return malloc(bytes);
}

BOOL HeapFree(HANDLE heap, DWORD flags, void *memory) {
    (void)heap;
    (void)flags;
    ++g_heap_free_count;
    free(memory);
    return TRUE;
}

HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD process_id) {
    (void)process_id;
    assert(flags == TH32CS_SNAPPROCESS);
    if (g_mode == TEST_SNAPSHOT_FAIL) return INVALID_HANDLE_VALUE;
    g_process_cursor = 0u;
    return test_handle();
}

BOOL Process32FirstW(HANDLE snapshot, PROCESSENTRY32W *entry) {
    assert(snapshot == test_handle());
    assert(entry != NULL);
    if (g_mode == TEST_PROCESS_FIRST_FAIL || g_processes == 0u) return FALSE;
    ++g_process_cursor;
    return TRUE;
}

BOOL Process32NextW(HANDLE snapshot, PROCESSENTRY32W *entry) {
    assert(snapshot == test_handle());
    assert(entry != NULL);
    if (g_mode == TEST_PROCESS_NEXT_FAIL) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (g_process_cursor >= g_processes) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    ++g_process_cursor;
    return TRUE;
}

BOOL CloseHandle(HANDLE handle) {
    assert(handle == test_handle());
    ++g_close_count;
    return TRUE;
}

DWORD GetExtendedTcpTable(
    void *table,
    DWORD *size,
    BOOL order,
    DWORD address_family,
    DWORD table_class,
    DWORD reserved
) {
    (void)order;
    (void)reserved;
    ++g_tcp_call_count;
    assert(size != NULL);
    assert(address_family == AF_INET);
    assert(table_class == TCP_TABLE_OWNER_PID_ALL);

    if (g_mode == TEST_TCP_QUERY_FAIL) return 87u;
    if (g_tcp_entries == 0u && table == NULL) {
        *size = 0u;
        return NO_ERROR;
    }
    if (table == NULL || *size < sizeof(DWORD) + ((size_t)g_tcp_entries * sizeof(MIB_TCPROW_OWNER_PID))) {
        *size = (DWORD)(sizeof(DWORD) + ((size_t)g_tcp_entries * sizeof(MIB_TCPROW_OWNER_PID)));
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if (g_mode == TEST_TCP_SECOND_QUERY_FAIL) return 87u;

    MIB_TCPTABLE_OWNER_PID *out = (MIB_TCPTABLE_OWNER_PID *)table;
    out->dwNumEntries = g_tcp_entries;
    for (unsigned i = 0u; i < g_tcp_entries; ++i) {
        memset(&out->table[i], 0, sizeof(out->table[i]));
        out->table[i].dwState = g_tcp_states[i];
    }
    return 0u;
}

static void reset(void) {
    g_mode = TEST_OK;
    g_processes = 0u;
    g_process_cursor = 0u;
    g_close_count = 0u;
    g_heap_alloc_count = 0u;
    g_heap_free_count = 0u;
    g_heap_alloc_fail = 0;
    memset(g_tcp_states, 0, sizeof(g_tcp_states));
    g_tcp_entries = 0u;
    g_tcp_call_count = 0u;
    g_last_error = ERROR_SUCCESS;
}

static void test_process_count(void) {
    reset();
    g_processes = 4u;
    assert(ai_process_count() == 4u);
    assert(g_close_count == 1u);

    reset();
    g_processes = 1u;
    assert(ai_process_count() == 1u);
    assert(g_close_count == 1u);

    reset();
    g_mode = TEST_SNAPSHOT_FAIL;
    assert(ai_process_count() == UINT32_MAX);
    assert(g_close_count == 0u);

    reset();
    g_mode = TEST_PROCESS_FIRST_FAIL;
    assert(ai_process_count() == UINT32_MAX);
    assert(g_close_count == 1u);

    reset();
    g_processes = 3u;
    g_mode = TEST_PROCESS_NEXT_FAIL;
    assert(ai_process_count() == UINT32_MAX);
    assert(g_close_count == 1u);
}

static void test_established_tcp_count(void) {
    reset();
    assert(ai_established_tcp_count() == 0u);
    assert(g_tcp_call_count == 1u);
    assert(g_heap_alloc_count == 0u);

    reset();
    g_tcp_entries = 5u;
    g_tcp_states[0] = MIB_TCP_STATE_ESTAB;
    g_tcp_states[1] = 2u; /* LISTEN */
    g_tcp_states[2] = MIB_TCP_STATE_ESTAB;
    g_tcp_states[3] = 3u; /* SYN_SENT */
    g_tcp_states[4] = MIB_TCP_STATE_ESTAB;
    assert(ai_established_tcp_count() == 3u);
    assert(g_heap_alloc_count == 1u);
    assert(g_heap_free_count == 1u);

    reset();
    g_mode = TEST_TCP_QUERY_FAIL;
    assert(ai_established_tcp_count() == UINT32_MAX);
    assert(g_heap_alloc_count == 0u);

    reset();
    g_tcp_entries = 2u;
    g_mode = TEST_TCP_SECOND_QUERY_FAIL;
    assert(ai_established_tcp_count() == UINT32_MAX);
    assert(g_heap_alloc_count == 1u);
    assert(g_heap_free_count == 1u);

    reset();
    g_tcp_entries = 2u;
    g_heap_alloc_fail = 1;
    assert(ai_established_tcp_count() == UINT32_MAX);
    assert(g_heap_alloc_count == 1u);
    assert(g_heap_free_count == 0u);
}

int main(void) {
    test_process_count();
    test_established_tcp_count();
    puts("windows_probe: all tests passed");
    return 0;
}

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "windows.h"
#include "tlhelp32.h"
#include "iphlpapi.h"
#include "process_inventory.h"

uint32_t ai_process_count(void);
uint32_t ai_established_tcp_count(void);
uint32_t ai_process_diff(const ai_process_record *previous,size_t previous_capacity,size_t previous_count,
 const ai_process_record *current,size_t current_capacity,size_t current_count,
 ai_process_event *events,size_t event_capacity,uint32_t *events_dropped);
uint32_t ai_process_tcp_counts(ai_process_record *records,size_t capacity,size_t process_count,uint32_t *established_total,uint32_t *win32_error);

enum {
    TEST_OK = 0,
    TEST_SNAPSHOT_FAIL,
    TEST_PROCESS_FIRST_FAIL,
    TEST_TCP_QUERY_FAIL,
    TEST_TCP_SECOND_QUERY_FAIL,
    TEST_PROCESS_NEXT_FAIL
};

typedef struct test_process {
    DWORD pid;
    DWORD parent_pid;
    DWORD threads;
    LONG priority;
    WCHAR name[MAX_PATH];
} test_process;

static int g_mode;
static unsigned g_processes;
static unsigned g_process_cursor;
static unsigned g_close_count;
static unsigned g_heap_alloc_count;
static unsigned g_heap_free_count;
static int g_heap_alloc_fail;
static test_process g_test_processes[16];
static unsigned g_tcp_states[16];
static DWORD g_tcp_pids[16];
static unsigned g_tcp_entries;
static DWORD g_tcp_reported_bytes;
static unsigned g_tcp_call_count;
static DWORD g_last_error;
static int g_event_time_conversion_fail;

static int g_inspect_open_fail;
static int g_inspect_path_fail;
static int g_inspect_times_fail;
static DWORD g_inspect_pid;
static DWORD g_current_process_pid;
static DWORD g_inspect_creation_low;
static DWORD g_inspect_creation_high;
static WCHAR g_inspect_path[256];
static DWORD g_inspect_path_len;

static HANDLE snapshot_handle(void) {
    return (HANDLE)(uintptr_t)0x1234u;
}
static HANDLE process_handle(void) {
    return (HANDLE)(uintptr_t)0x5678u;
}

static void fill_entry(PROCESSENTRY32W *entry, unsigned index) {
    assert(index < g_processes);
    assert(entry->dwSize == sizeof(*entry));

    entry->th32ProcessID = g_test_processes[index].pid;
    entry->th32ParentProcessID = g_test_processes[index].parent_pid;
    entry->cntThreads = g_test_processes[index].threads;
    entry->pcPriClassBase = g_test_processes[index].priority;
    memcpy(entry->szExeFile, g_test_processes[index].name, sizeof(entry->szExeFile));
}

static void set_process(
    unsigned index,
    DWORD pid,
    DWORD parent_pid,
    DWORD threads,
    LONG priority,
    const char *name
) {
    assert(index < 16u);
    assert(name != NULL);

    test_process *process = &g_test_processes[index];
    memset(process, 0, sizeof(*process));
    process->pid = pid;
    process->parent_pid = parent_pid;
    process->threads = threads;
    process->priority = priority;

    size_t i = 0u;
    while (name[i] != '\0' && i + 1u < MAX_PATH) {
        process->name[i] = (WCHAR)(unsigned char)name[i];
        ++i;
    }
}

static void set_inspect_path(const char *text) {
    memset(g_inspect_path, 0, sizeof(g_inspect_path));

    size_t i = 0u;
    while (text[i] != '\0' && i + 1u < 256u) {
        g_inspect_path[i] = (WCHAR)(unsigned char)text[i];
        ++i;
    }
    g_inspect_path_len = (DWORD)i;
}

/* Win32 process and heap shims. */

HANDLE GetProcessHeap(void) {
    return (HANDLE)(uintptr_t)0x4321u;
}

void SetLastError(DWORD error) {
    g_last_error = error;
}

DWORD GetLastError(void) {
    return g_last_error;
}
void GetSystemTimeAsFileTime(FILETIME *file_time) {
    assert(file_time != NULL);
    file_time->dwLowDateTime = 0x12345678u;
    file_time->dwHighDateTime = 0x23456789u;
}
BOOL QueryPerformanceCounter(LARGE_INTEGER *counter) {
    assert(counter != NULL);
    counter->QuadPart = 9876543210LL;
    return TRUE;
}
BOOL FileTimeToSystemTime(const FILETIME *file_time, SYSTEMTIME *system_time) {
    assert(file_time != NULL && system_time != NULL);
    if (g_event_time_conversion_fail) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    memset(system_time, 0, sizeof(*system_time));
    system_time->wYear = 2026u;
    system_time->wMonth = 12u;
    system_time->wDay = 31u;
    system_time->wHour = 22u;
    system_time->wMinute = 10u;
    system_time->wSecond = 5u;
    return TRUE;
}

void *HeapAlloc(HANDLE heap, DWORD flags, size_t bytes) {
    (void)heap;
    ++g_heap_alloc_count;

    if (g_heap_alloc_fail) {
        return NULL;
    }
    return (flags & HEAP_ZERO_MEMORY) != 0u ? calloc(1u, bytes) : malloc(bytes);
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

    if (g_mode == TEST_SNAPSHOT_FAIL) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }

    g_process_cursor = 0u;
    return snapshot_handle();
}

BOOL Process32FirstW(HANDLE snapshot, PROCESSENTRY32W *entry) {
    assert(snapshot == snapshot_handle());
    assert(entry != NULL);

    if (g_mode == TEST_PROCESS_FIRST_FAIL) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (g_processes == 0u) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }

    fill_entry(entry, 0u);
    g_process_cursor = 1u;
    return TRUE;
}

BOOL Process32NextW(HANDLE snapshot, PROCESSENTRY32W *entry) {
    assert(snapshot == snapshot_handle());
    assert(entry != NULL);

    if (g_mode == TEST_PROCESS_NEXT_FAIL) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (g_process_cursor >= g_processes) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }

    fill_entry(entry, g_process_cursor);
    ++g_process_cursor;
    return TRUE;
}

BOOL CloseHandle(HANDLE handle) {
    assert(handle == snapshot_handle() || handle == process_handle());
    ++g_close_count;
    return TRUE;
}

/* Limited-information inspection shims. */

HANDLE OpenProcess(DWORD desired_access, BOOL inherit_handle, DWORD process_id) {
    assert(desired_access == PROCESS_QUERY_LIMITED_INFORMATION);
    assert(inherit_handle == FALSE);

    g_current_process_pid = process_id;
    if (g_inspect_open_fail && process_id == g_inspect_pid) {
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    return process_handle();
}

BOOL QueryFullProcessImageNameW(
    HANDLE process,
    DWORD flags,
    LPWSTR image_name,
    DWORD *size
) {
    assert(process == process_handle());
    assert(flags == 0u);
    assert(image_name != NULL);
    assert(size != NULL);

    if (g_inspect_path_fail) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (*size <= g_inspect_path_len) {
        *size = g_inspect_path_len + 1u;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    for (DWORD i = 0u; i < g_inspect_path_len; ++i) {
        image_name[i] = g_inspect_path[i];
    }
    image_name[g_inspect_path_len] = 0u;
    *size = g_inspect_path_len;
    return TRUE;
}

BOOL GetProcessTimes(
    HANDLE process,
    FILETIME *creation,
    FILETIME *exit_time,
    FILETIME *kernel_time,
    FILETIME *user_time
) {
    assert(process == process_handle());
    assert(creation != NULL);
    assert(exit_time != NULL);
    assert(kernel_time != NULL);
    assert(user_time != NULL);

    if (g_inspect_times_fail && g_current_process_pid == g_inspect_pid) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    creation->dwLowDateTime = g_inspect_creation_low;
    creation->dwHighDateTime = g_inspect_creation_high;
    memset(exit_time, 0, sizeof(*exit_time));
    memset(kernel_time, 0, sizeof(*kernel_time));
    memset(user_time, 0, sizeof(*user_time));
    return TRUE;
}

static WCHAR fold_ascii(WCHAR value) {
    if (value >= (WCHAR)'A' && value <= (WCHAR)'Z') {
        return (WCHAR)(value + ('a' - 'A'));
    }
    return value;
}

int CompareStringOrdinal(
    LPCWCH first,
    int first_len,
    LPCWCH second,
    int second_len,
    BOOL ignore_case
) {
    if (first == NULL || second == NULL || first_len < 0 || second_len < 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    const int common_len = first_len < second_len ? first_len : second_len;
    for (int i = 0; i < common_len; ++i) {
        const WCHAR a = ignore_case ? fold_ascii(first[i]) : first[i];
        const WCHAR b = ignore_case ? fold_ascii(second[i]) : second[i];

        if (a < b) {
            return CSTR_LESS_THAN;
        }
        if (a > b) {
            return CSTR_GREATER_THAN;
        }
    }

    if (first_len == second_len) {
        return CSTR_EQUAL;
    }
    return first_len < second_len ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
}

/* IP Helper TCP-table shim. */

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

    if (g_mode == TEST_TCP_QUERY_FAIL) {
        return ERROR_INVALID_PARAMETER;
    }
    if (g_tcp_entries == 0u && table == NULL) {
        *size = 0u;
        return NO_ERROR;
    }
    if (table == NULL
        || *size < sizeof(DWORD) + (size_t)g_tcp_entries * sizeof(MIB_TCPROW_OWNER_PID)) {
        *size = (DWORD)(sizeof(DWORD)
            + (size_t)g_tcp_entries * sizeof(MIB_TCPROW_OWNER_PID));
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if (g_mode == TEST_TCP_SECOND_QUERY_FAIL) {
        return ERROR_INVALID_PARAMETER;
    }

    MIB_TCPTABLE_OWNER_PID *output = table;
    output->dwNumEntries = g_tcp_entries;
    for (unsigned i = 0u; i < g_tcp_entries; ++i) {
        memset(&output->table[i], 0, sizeof(output->table[i]));
        output->table[i].dwState = g_tcp_states[i];
        output->table[i].dwOwningPid = g_tcp_pids[i];
    }
    if (g_tcp_reported_bytes != 0u) {
        *size = g_tcp_reported_bytes;
    }
    return NO_ERROR;
}

static void reset(void) {
    g_mode = TEST_OK;
    g_processes = 0u;
    g_process_cursor = 0u;
    g_close_count = 0u;
    g_heap_alloc_count = 0u;
    g_heap_free_count = 0u;
    g_heap_alloc_fail = 0;
    memset(g_test_processes, 0, sizeof(g_test_processes));
    memset(g_tcp_states, 0, sizeof(g_tcp_states));
    memset(g_tcp_pids, 0, sizeof(g_tcp_pids));
    g_tcp_entries = 0u;
    g_tcp_reported_bytes = 0u;
    g_tcp_call_count = 0u;
    g_last_error = ERROR_SUCCESS;
    g_event_time_conversion_fail = 0;

    g_inspect_open_fail = 0;
    g_inspect_path_fail = 0;
    g_inspect_times_fail = 0;
    g_inspect_pid = 4242u;
    g_current_process_pid = 0u;
    g_inspect_creation_low = 0x55667788u;
    g_inspect_creation_high = 0x11223344u;
    memset(g_inspect_path, 0, sizeof(g_inspect_path));
    g_inspect_path_len = 0u;
}

static void test_process_snapshot(void) {
    reset();
    g_processes = 3u;
    set_process(0u, 4u, 0u, 100u, 8, "System");
    set_process(1u, 4242u, 4u, 6u, 10, "example.exe");
    set_process(2u, 9000u, 4242u, 2u, 8, "worker.exe");
    g_test_processes[1].name[0] = 0x0416u;

    ai_process_record rows[2];
    memset(rows, 0xA5, sizeof(rows));
    assert(ai_process_snapshot(rows, 2u) == 3u);
    assert(g_close_count == 3u);
    assert(rows[0].identity_status == AI_PROCESS_IDENTITY_CAPTURED);
    assert(rows[0].identity_error == ERROR_SUCCESS);
    assert(rows[0].creation_time_100ns == (((uint64_t)0x11223344u << 32u) | 0x55667788u));
    assert(rows[0].pid == 4u);
    assert(rows[0].parent_pid == 0u);
    assert(rows[0].thread_count == 100u);
    assert(rows[0].base_priority == 8);
    assert(rows[0].image_name[0] == (uint16_t)'S');
    assert(rows[0].image_name[6] == 0u);
    assert(rows[1].pid == 4242u);
    assert(rows[1].parent_pid == 4u);
    assert(rows[1].thread_count == 6u);
    assert(rows[1].base_priority == 10);
    assert(rows[1].image_name[0] == 0x0416u);
    assert(rows[1].image_name[1] == (uint16_t)'x');
    assert(rows[1].image_name[259] == 0u);
    assert(rows[1].identity_status == AI_PROCESS_IDENTITY_CAPTURED);

    reset();
    g_processes = 3u;
    for (unsigned i = 0u; i < 3u; ++i) {
        set_process(i, 200u + i, 4u, 1u, 8, "x.exe");
    }
    assert(ai_process_snapshot(NULL, 0u) == 3u);
    assert(g_close_count == 1u);

    reset();
    assert(ai_process_snapshot(NULL, 1u) == UINT32_MAX);
    assert(g_close_count == 0u);

    reset();
    assert(ai_process_count() == 0u);
    assert(g_close_count == 1u);

    reset();
    g_mode = TEST_SNAPSHOT_FAIL;
    assert(ai_process_snapshot(NULL, 0u) == UINT32_MAX);

    reset();
    g_mode = TEST_PROCESS_FIRST_FAIL;
    assert(ai_process_snapshot(NULL, 0u) == UINT32_MAX);
    assert(g_close_count == 1u);

    reset();
    g_processes = 2u;
    set_process(0u, 1u, 0u, 1u, 8, "x");
    set_process(1u, 2u, 1u, 1u, 8, "y");
    g_mode = TEST_PROCESS_NEXT_FAIL;
    ai_process_record row;
    assert(ai_process_snapshot(&row, 1u) == UINT32_MAX);
    assert(g_close_count == 2u);
    reset();
    g_processes = 1u;
    set_process(0u, 4242u, 4u, 1u, 8, "example.exe");
    g_inspect_open_fail = 1;
    ai_process_record unavailable;
    assert(ai_process_snapshot(&unavailable, 1u) == 1u);
    assert(unavailable.identity_status == AI_PROCESS_IDENTITY_UNAVAILABLE);
    assert(unavailable.creation_time_100ns == 0u);
    assert(unavailable.identity_error == ERROR_ACCESS_DENIED);
    assert(g_close_count == 1u);

    reset();
    g_processes = 1u;
    set_process(0u, 4242u, 4u, 1u, 8, "example.exe");
    g_inspect_times_fail = 1;
    ai_process_record time_unavailable;
    assert(ai_process_snapshot(&time_unavailable, 1u) == 1u);
    assert(time_unavailable.identity_status == AI_PROCESS_IDENTITY_UNAVAILABLE);
    assert(time_unavailable.creation_time_100ns == 0u);
    assert(time_unavailable.identity_error == ERROR_ACCESS_DENIED);
    assert(g_close_count == 2u); /* process and Toolhelp handles */
}


static void set_diff_record(ai_process_record *record, uint32_t pid, uint32_t parent_pid,
    uint64_t creation_time, const char *name) {
    memset(record, 0, sizeof(*record));
    record->pid = pid;
    record->parent_pid = parent_pid;
    record->creation_time_100ns = creation_time;
    record->identity_status = creation_time != 0u ? 1u : 0u;
    size_t i = 0u;
    while (name[i] != '\0' && i + 1u < AI_PROCESS_IMAGE_NAME_UNITS) {
        record->image_name[i] = (uint16_t)(unsigned char)name[i];
        ++i;
    }
}

static int event_name_is(const ai_process_event *event, const char *name) {
    size_t i = 0u;
    while (name[i] != '\0') {
        if (event->image_name[i] != (uint16_t)(unsigned char)name[i]) return 0;
        ++i;
    }
    return event->image_name[i] == 0u;
}

static int event_time_is(const ai_process_event *event, const char *text) {
    size_t i = 0u;
    while (text[i] != '\0') {
        if (event->detected_at_utc[i] != (uint16_t)(unsigned char)text[i]) return 0;
        ++i;
    }
    return event->detected_at_utc[i] == 0u;
}

static void test_format_utc_filetime(void) {
    uint16_t output[25];
    memset(output, 0xA5, sizeof(output));
    const uint64_t value = ((uint64_t)0x23456789u << 32u) | 0x12345678u;
    assert(ai_format_utc_filetime(value, output) == 0u);
    ai_process_event formatted;
    memset(&formatted, 0, sizeof(formatted));
    memcpy(formatted.detected_at_utc, output, sizeof(output));
    assert(event_time_is(&formatted, "2026-12-31 22:10:05 UTC"));

    memset(output, 0xA5, sizeof(output));
    assert(ai_format_utc_filetime(0u, output) == 1u);
    for (size_t i = 0u; i < 25u; ++i) assert(output[i] == 0u);
    assert(ai_format_utc_filetime(value, NULL) == 1u);
}

static void test_process_diff(void) {
    reset();
    ai_process_record previous[2];
    ai_process_record current[3];
    ai_process_event events[AI_PROCESS_EVENT_MAX];
    uint32_t dropped = 99u;
    set_diff_record(&previous[0], 10u, 1u, 100u, "app.exe");
    set_diff_record(&previous[1], 20u, 1u, 200u, "stable.exe");
    set_diff_record(&current[0], 20u, 1u, 200u, "stable.exe");
    set_diff_record(&current[1], 10u, 1u, 300u, "app.exe");
    set_diff_record(&current[2], 30u, 10u, 400u, "new.exe");

    uint32_t count = ai_process_diff(previous, 2u, 2u, current, 3u, 3u, events, AI_PROCESS_EVENT_MAX, &dropped);
    assert(count == 3u && dropped == 0u);
    assert(events[0].type == AI_PROCESS_EVENT_EXITED && events[0].pid == 10u);
    assert(events[0].creation_time_100ns == 100u && event_name_is(&events[0], "app.exe"));
    assert(events[1].type == AI_PROCESS_EVENT_STARTED && events[1].pid == 10u);
    assert(events[1].creation_time_100ns == 300u && event_name_is(&events[1], "app.exe"));
    assert(events[2].type == AI_PROCESS_EVENT_STARTED && events[2].pid == 30u);
    assert(event_name_is(&events[2], "new.exe"));
    assert(events[0].detected_at_utc_100ns
        == (((uint64_t)0x23456789u << 32u) | 0x12345678u));
    assert(events[0].detected_qpc == 9876543210ULL);
    assert(event_time_is(&events[0], "2026-12-31 22:10:05 UTC"));
    assert(event_time_is(&events[1], "2026-12-31 22:10:05 UTC"));

    reset();
    assert(ai_process_diff(NULL, 0u, 0u, current, 3u, 3u, events, AI_PROCESS_EVENT_MAX, &dropped) == 3u);
    assert(events[0].type == AI_PROCESS_EVENT_STARTED && events[2].pid == 30u);
    assert(ai_process_diff(previous, 2u, 2u, NULL, 0u, 0u, events, AI_PROCESS_EVENT_MAX, &dropped) == 2u);
    assert(events[0].type == AI_PROCESS_EVENT_EXITED && events[1].type == AI_PROCESS_EVENT_EXITED);

    reset();
    ai_process_record same_pid_previous;
    ai_process_record same_pid_current;
    set_diff_record(&same_pid_previous, 42u, 1u, 0u, "same.exe");
    set_diff_record(&same_pid_current, 42u, 1u, 0u, "same.exe");
    assert(ai_process_diff(&same_pid_previous, 1u, 1u, &same_pid_current, 1u, 1u,
        events, AI_PROCESS_EVENT_MAX, &dropped) == 0u);
    set_diff_record(&same_pid_current, 42u, 1u, 0u, "renamed.exe");
    count = ai_process_diff(&same_pid_previous, 1u, 1u, &same_pid_current, 1u, 1u,
        events, AI_PROCESS_EVENT_MAX, &dropped);
    assert(count == 2u);
    assert(events[0].type == AI_PROCESS_EVENT_EXITED);
    assert(events[1].type == AI_PROCESS_EVENT_STARTED);

    reset();
    ai_process_record pid_zero;
    set_diff_record(&pid_zero, 0u, 4u, 1u, "System Idle Process");
    assert(ai_process_diff(NULL, 0u, 0u, &pid_zero, 1u, 1u, events, AI_PROCESS_EVENT_MAX, &dropped) == 1u);
    assert(events[0].pid == 0u && events[0].type == AI_PROCESS_EVENT_STARTED);

    reset();
    set_diff_record(&same_pid_previous, 7u, 1u, 0u, "same.exe");
    set_diff_record(&same_pid_current, 7u, 1u, 10u, "same.exe");
    assert(ai_process_diff(&same_pid_previous, 1u, 1u, &same_pid_current, 1u, 1u,
        events, AI_PROCESS_EVENT_MAX, &dropped) == 0u);
    set_diff_record(&same_pid_previous, 7u, 1u, 10u, "same.exe");
    set_diff_record(&same_pid_current, 7u, 1u, 20u, "same.exe");
    assert(ai_process_diff(&same_pid_previous, 1u, 1u, &same_pid_current, 1u, 1u,
        events, AI_PROCESS_EVENT_MAX, &dropped) == 2u);

    reset();
    count = ai_process_diff(previous, 2u, 2u, current, 3u, 3u, events, 1u, &dropped);
    assert(count == 1u && dropped == 2u);
    assert(events[0].type == AI_PROCESS_EVENT_EXITED);

    reset();
    g_event_time_conversion_fail = 1;
    count = ai_process_diff(NULL, 0u, 0u, current, 1u, 1u, events, AI_PROCESS_EVENT_MAX, &dropped);
    assert(count == 1u && events[0].detected_at_utc[0] == 0u);

    reset();
    ai_process_record duplicate[2];
    set_diff_record(&duplicate[0], 3u, 1u, 1u, "one.exe");
    set_diff_record(&duplicate[1], 3u, 1u, 2u, "two.exe");
    assert(ai_process_diff(NULL, 0u, 0u, duplicate, 2u, 2u, events, AI_PROCESS_EVENT_MAX, &dropped) == UINT32_MAX);
    assert(ai_process_diff(duplicate, 2u, 2u, NULL, 0u, 0u, events, AI_PROCESS_EVENT_MAX, &dropped) == UINT32_MAX);
    assert(ai_process_diff(NULL, 0u, 1u, NULL, 0u, 0u, events, AI_PROCESS_EVENT_MAX, &dropped) == UINT32_MAX);
    assert(ai_process_diff(NULL, 0u, 0u, NULL, 0u, 0u, NULL, 1u, &dropped) == UINT32_MAX);
    assert(ai_process_diff(NULL, 0u, 0u, NULL, 0u, 0u, events, AI_PROCESS_EVENT_MAX + 1u, &dropped) == UINT32_MAX);
    assert(ai_process_diff(NULL, 0u, 0u, NULL, 0u, 0u, events, 0u, NULL) == UINT32_MAX);
    assert(ai_process_diff(previous, 1u, 2u, current, 3u, 3u, events, AI_PROCESS_EVENT_MAX, &dropped) == UINT32_MAX);
}

static void test_process_inspect(void) {
    reset();
    set_inspect_path("C:\\Program Files\\Example\\example.EXE");

    const uint16_t expected_name[] = {
        'e', 'x', 'a', 'm', 'p', 'l', 'e', '.', 'e', 'x', 'e'
    };
    uint16_t path[128];
    memset(path, 0xA5, sizeof(path));
    uint64_t creation_time = 0u;
    DWORD win32_error = 999u;

    const uint64_t expected_creation_time =
        ((uint64_t)0x11223344u << 32u) | 0x55667788u;
    uint32_t status = ai_process_inspect(
        4242u,
        expected_name,
        sizeof(expected_name) / sizeof(expected_name[0]),
        expected_creation_time,
        path,
        128u,
        &creation_time,
        &win32_error
    );

    assert(status == AI_INSPECT_OK);
    assert(win32_error == ERROR_SUCCESS);
    assert(g_close_count == 1u);
    assert(creation_time == (((uint64_t)0x11223344u << 32u) | 0x55667788u));
    assert(path[g_inspect_path_len] == 0u);
    assert(path[0] == (uint16_t)'C');
    assert(path[1] == (uint16_t)':');

    reset();
    set_inspect_path("C:\\app\\example.exe");
    g_inspect_open_fail = 1;
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_OPEN_FAILED);
    assert(win32_error == ERROR_ACCESS_DENIED);
    assert(g_close_count == 0u);

    reset();
    set_inspect_path("C:\\app\\example.exe");
    g_inspect_path_fail = 1;
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_PATH_FAILED);
    assert(win32_error == ERROR_INVALID_PARAMETER);
    assert(g_close_count == 1u);
    assert(path[0] == 0u);

    reset();
    set_inspect_path("C:\\app\\example.exe");
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, path, 8u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_PATH_TOO_LONG);
    assert(win32_error == ERROR_INSUFFICIENT_BUFFER);
    assert(g_close_count == 1u);
    assert(path[0] == 0u);

    reset();
    set_inspect_path("C:\\app\\example.exe");
    g_inspect_times_fail = 1;
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_TIMES_FAILED);
    assert(win32_error == ERROR_ACCESS_DENIED);
    assert(g_close_count == 1u);
    assert(path[0] == 0u);

    reset();
    set_inspect_path("C:\\app\\other.exe");
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_IMAGE_MISMATCH);
    assert(g_close_count == 1u);
    assert(path[0] == 0u);
    assert(creation_time == 0u);

    reset();
    set_inspect_path("C:\\app\\example.exe");
    status = ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time + 1u,
        path, 128u, &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_INSTANCE_MISMATCH);
    assert(g_close_count == 1u);
    assert(path[0] == 0u);
    assert(creation_time == expected_creation_time);
    reset();
    set_inspect_path("C:\\app\\example.exe");
    status = ai_process_inspect(
        4242u, expected_name, 11u, 0u, path, 128u,
        &creation_time, &win32_error
    );
    assert(status == AI_INSPECT_OK);
    assert(creation_time == expected_creation_time);
    reset();
    assert(ai_process_inspect(
        0u, expected_name, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    ) == AI_INSPECT_INVALID_ARGUMENT);
    assert(ai_process_inspect(
        4242u, NULL, 11u, expected_creation_time, path, 128u,
        &creation_time, &win32_error
    ) == AI_INSPECT_INVALID_ARGUMENT);
    assert(ai_process_inspect(
        4242u, expected_name, 11u, expected_creation_time, NULL, 128u,
        &creation_time, &win32_error
    ) == AI_INSPECT_INVALID_ARGUMENT);
}

static void test_process_tcp_counts(void) {
    reset();
    ai_process_record rows[3];
    memset(rows, 0, sizeof(rows));
    rows[0].pid = 4242u;
    rows[1].pid = 9000u;
    rows[2].pid = 7u;
    g_tcp_entries = 5u;
    g_tcp_states[0] = MIB_TCP_STATE_ESTAB; g_tcp_pids[0] = 4242u;
    g_tcp_states[1] = 2u;                  g_tcp_pids[1] = 4242u;
    g_tcp_states[2] = MIB_TCP_STATE_ESTAB; g_tcp_pids[2] = 9000u;
    g_tcp_states[3] = MIB_TCP_STATE_ESTAB; g_tcp_pids[3] = 7777u;
    g_tcp_states[4] = 3u;                  g_tcp_pids[4] = 9000u;

    uint32_t total = 0u;
    DWORD error = 999u;
    assert(ai_process_tcp_counts(rows, 3u, 3u, &total, &error) == NO_ERROR);
    assert(error == ERROR_SUCCESS);
    assert(total == 3u);
    assert(rows[0].established_tcp_count == 1u);
    assert(rows[1].established_tcp_count == 1u);
    assert(rows[2].established_tcp_count == 0u);
    assert(g_tcp_call_count == 2u);
    assert(g_heap_alloc_count == 1u && g_heap_free_count == 1u);

    reset();
    ai_process_record collisions[2];
    memset(collisions, 0, sizeof(collisions));
    collisions[0].pid = 1u;
    collisions[1].pid = 1025u; /* Same initial bucket in the PID hash table. */
    g_tcp_entries = 2u;
    g_tcp_states[0] = MIB_TCP_STATE_ESTAB; g_tcp_pids[0] = 1u;
    g_tcp_states[1] = MIB_TCP_STATE_ESTAB; g_tcp_pids[1] = 1025u;
    assert(ai_process_tcp_counts(collisions, 2u, 2u, &total, &error) == NO_ERROR);
    assert(total == 2u);
    assert(collisions[0].established_tcp_count == 1u);
    assert(collisions[1].established_tcp_count == 1u);

    reset();
    ai_process_record empty_row;
    memset(&empty_row, 0xA5, sizeof(empty_row));
    empty_row.pid = 42u;
    assert(ai_process_tcp_counts(&empty_row, 1u, 1u, &total, &error) == NO_ERROR);
    assert(total == 0u && empty_row.established_tcp_count == 0u);
    assert(g_heap_alloc_count == 0u);

    reset();
    ai_process_record failed_row;
    memset(&failed_row, 0, sizeof(failed_row));
    failed_row.pid = 123u;
    failed_row.established_tcp_count = 99u;
    g_tcp_entries = 1u;
    g_tcp_states[0] = MIB_TCP_STATE_ESTAB;
    g_tcp_pids[0] = 123u;
    g_heap_alloc_fail = 1;
    assert(ai_process_tcp_counts(&failed_row, 1u, 1u, &total, &error) == ERROR_NOT_ENOUGH_MEMORY);
    assert(error == ERROR_NOT_ENOUGH_MEMORY);
    assert(total == 0u && failed_row.established_tcp_count == 0u);

    reset();
    g_tcp_entries = 2u;
    g_tcp_states[0] = MIB_TCP_STATE_ESTAB;
    g_tcp_states[1] = MIB_TCP_STATE_ESTAB;
    g_tcp_pids[0] = 123u;
    g_tcp_pids[1] = 123u;
    failed_row.established_tcp_count = 99u;
    g_tcp_reported_bytes = (DWORD)(sizeof(DWORD) + sizeof(MIB_TCPROW_OWNER_PID));
    assert(ai_process_tcp_counts(&failed_row, 1u, 1u, &total, &error) == ERROR_INVALID_DATA);
    assert(error == ERROR_INVALID_DATA && total == 0u);
    assert(failed_row.established_tcp_count == 0u);
    assert(g_heap_alloc_count == 1u && g_heap_free_count == 1u);

    reset();
    g_tcp_entries = 1u;
    g_tcp_reported_bytes = (DWORD)(sizeof(DWORD) - 1u);
    assert(ai_process_tcp_counts(&failed_row, 1u, 1u, &total, &error) == ERROR_INVALID_DATA);
    assert(error == ERROR_INVALID_DATA && total == 0u);
    assert(g_heap_alloc_count == 1u && g_heap_free_count == 1u);

    reset();
    g_mode = TEST_TCP_QUERY_FAIL;
    assert(ai_process_tcp_counts(&failed_row, 1u, 1u, &total, &error) == ERROR_INVALID_PARAMETER);
    assert(error == ERROR_INVALID_PARAMETER);

    reset();
    g_tcp_entries = 2u;
    g_mode = TEST_TCP_SECOND_QUERY_FAIL;
    assert(ai_process_tcp_counts(&failed_row, 1u, 1u, &total, &error) == ERROR_INVALID_PARAMETER);
    assert(g_heap_alloc_count == 1u && g_heap_free_count == 1u);

    reset();
    assert(ai_process_tcp_counts(NULL, 1u, 0u, &total, &error) == ERROR_INVALID_PARAMETER);
    assert(ai_process_tcp_counts(rows, 3u, 4u, &total, &error) == ERROR_INVALID_PARAMETER);
}

static void test_established_tcp_count(void) {
    reset();
    assert(ai_established_tcp_count() == 0u);
    assert(g_tcp_call_count == 1u);
    assert(g_heap_alloc_count == 0u);

    reset();
    g_tcp_entries = 5u;
    g_tcp_states[0] = 5u;
    g_tcp_states[1] = 2u;
    g_tcp_states[2] = 5u;
    g_tcp_states[3] = 3u;
    g_tcp_states[4] = 5u;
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
    test_process_snapshot();
    test_format_utc_filetime();
    test_process_diff();
    test_process_inspect();
    test_process_tcp_counts();
    test_established_tcp_count();
    puts("windows_probe: all tests passed");
    return 0;
}

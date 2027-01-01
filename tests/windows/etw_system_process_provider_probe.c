#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <evntrace.h>
#include <objbase.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifndef SYSTEM_PROCESS_KW_GENERAL
#error Windows SDK must define SYSTEM_PROCESS_KW_GENERAL for the System Process Provider.
#endif

static const GUID AI_SYSTEM_PROCESS_PROVIDER = {
    0x151f55dc, 0x467d, 0x471f,
    {0x83, 0xb5, 0x5f, 0x88, 0x9d, 0x46, 0xff, 0x66}
};

static int ai_is_administrator(DWORD *error_out) {
    BYTE sid_storage[SECURITY_MAX_SID_SIZE];
    DWORD sid_size = (DWORD)sizeof(sid_storage);
    BOOL is_member = FALSE;
    if (error_out == NULL) return -1;
    *error_out = ERROR_SUCCESS;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, (PSID)sid_storage, &sid_size)) {
        *error_out = GetLastError();
        return -1;
    }
    if (!CheckTokenMembership(NULL, (PSID)sid_storage, &is_member)) {
        *error_out = GetLastError();
        return -1;
    }
    return is_member ? 1 : 0;
}

static void print_result(
    ULONG start_status,
    ULONG enable_status,
    ULONG disable_status,
    ULONG stop_status,
    int session_started,
    int administrator_role_detected
) {
    wprintf(
        L"{\"test\":\"ETW System Process Provider access probe\","
        L"\"administrator_role_detected\":%s,"
        L"\"session_started\":%s,"
        L"\"start_trace_status\":%lu,"
        L"\"enable_provider_status\":%lu,"
        L"\"disable_provider_status\":%lu,"
        L"\"stop_trace_status\":%lu,"
        L"\"provider_guid\":\"{151f55dc-467d-471f-83b5-5f889d46ff66}\","
        L"\"keyword\":\"SYSTEM_PROCESS_KW_GENERAL\","
        L"\"event_delivery_tested\":false,"
        L"\"system_configuration_changed\":false}\n",
        administrator_role_detected ? L"true" : L"false",
        session_started ? L"true" : L"false",
        (unsigned long)start_status,
        (unsigned long)enable_status,
        (unsigned long)disable_status,
        (unsigned long)stop_status
    );
}

int main(void) {
    ULONG start_status = 0xFFFFFFFFu;
    ULONG enable_status = 0xFFFFFFFFu;
    ULONG disable_status = 0xFFFFFFFFu;
    ULONG stop_status = 0xFFFFFFFFu;
    TRACEHANDLE session_handle = 0;
    int session_started = 0;

    DWORD token_error = ERROR_SUCCESS;
    const int administrator_role = ai_is_administrator(&token_error);
    if (administrator_role < 0) {
        fwprintf(stderr, L"Could not inspect current token membership: %lu\n", (unsigned long)token_error);
        return 2;
    }
    if (administrator_role != 0) {
        print_result(start_status, enable_status, disable_status, stop_status, 0, 1);
        fwprintf(stderr, L"Refusing to run: use a non-elevated PowerShell session.\n");
        return 2;
    }

    GUID session_guid;
    HRESULT guid_status = CoCreateGuid(&session_guid);
    if (FAILED(guid_status)) {
        fwprintf(stderr, L"CoCreateGuid failed: 0x%08lx\n", (unsigned long)guid_status);
        return 2;
    }

    WCHAR guid_text[40];
    if (StringFromGUID2(&session_guid, guid_text, (int)(sizeof(guid_text) / sizeof(guid_text[0]))) == 0) {
        fwprintf(stderr, L"StringFromGUID2 failed.\n");
        return 2;
    }

    WCHAR session_name[96];
    if (swprintf_s(session_name, sizeof(session_name) / sizeof(session_name[0]),
        L"AppIsolation-ETW-Probe-%s", guid_text) < 0) {
        fwprintf(stderr, L"Could not construct ETW session name.\n");
        return 2;
    }

    BYTE storage[sizeof(EVENT_TRACE_PROPERTIES) + sizeof(WCHAR) * 96];
    ZeroMemory(storage, sizeof(storage));
    EVENT_TRACE_PROPERTIES *properties = (EVENT_TRACE_PROPERTIES *)storage;
    properties->Wnode.BufferSize = (ULONG)sizeof(storage);
    properties->Wnode.Guid = session_guid;
    properties->Wnode.ClientContext = 1u; /* QPC clock */
    properties->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    properties->BufferSize = 64u;
    properties->MinimumBuffers = 2u;
    properties->MaximumBuffers = 2u;
    properties->LogFileMode = EVENT_TRACE_REAL_TIME_MODE | EVENT_TRACE_SYSTEM_LOGGER_MODE;
    properties->LoggerNameOffset = (ULONG)sizeof(EVENT_TRACE_PROPERTIES);

    const size_t name_bytes = (wcslen(session_name) + 1u) * sizeof(WCHAR);
    if (properties->LoggerNameOffset + name_bytes > sizeof(storage)) {
        fwprintf(stderr, L"ETW session name exceeds property storage.\n");
        return 2;
    }
    memcpy(storage + properties->LoggerNameOffset, session_name, name_bytes);

    start_status = StartTraceW(&session_handle, session_name, properties);
    if (start_status != ERROR_SUCCESS) {
        print_result(start_status, enable_status, disable_status, stop_status, 0, 0);
        return 1;
    }
    session_started = 1;

    enable_status = EnableTraceEx2(
        session_handle,
        &AI_SYSTEM_PROCESS_PROVIDER,
        EVENT_CONTROL_CODE_ENABLE_PROVIDER,
        TRACE_LEVEL_INFORMATION,
        SYSTEM_PROCESS_KW_GENERAL,
        0u,
        1000u,
        NULL
    );

    if (enable_status == ERROR_SUCCESS) {
        disable_status = EnableTraceEx2(
            session_handle,
            &AI_SYSTEM_PROCESS_PROVIDER,
            EVENT_CONTROL_CODE_DISABLE_PROVIDER,
            0u,
            0u,
            0u,
            1000u,
            NULL
        );
    }

    stop_status = ControlTraceW(
        session_handle,
        session_name,
        properties,
        EVENT_TRACE_CONTROL_STOP
    );

    print_result(start_status, enable_status, disable_status, stop_status, session_started, 0);
    return enable_status == ERROR_SUCCESS && stop_status == ERROR_SUCCESS
        && disable_status == ERROR_SUCCESS ? 0 : 1;
}

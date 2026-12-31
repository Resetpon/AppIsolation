#define _WIN32_DCOM
#define COBJMACROS

#include "wmi_process_source.h"

#include "observed_event_pipeline.h"
#include "source_lifecycle.h"
#include "wmi_process_event.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define AI_WMI_SOURCE_MAX_INSTANCES 2u
#define AI_WMI_SOURCE_RESERVED_HANDLE UINT64_MAX
#define AI_WMI_NEXT_TIMEOUT_MS 50L
#define AI_WMI_STOP_WAIT_DEFAULT_MS 5000u

typedef struct ai_wmi_process_source_context {
    uint64_t queue_handle;
    HANDLE stop_event;
    HANDLE thread;
    atomic_uint state;
    atomic_uint win32_error;
    atomic_int hresult;
    atomic_uint_fast64_t events_seen;
    atomic_uint_fast64_t malformed_events;
    atomic_uint_fast64_t queue_dropped;
    atomic_uint last_queue_status;
    uint64_t source_sequence; /* Worker-thread-owned. */
    uint64_t last_event_time_utc_100ns; /* Worker-thread-owned. */
} ai_wmi_process_source_context;

static atomic_uint_fast64_t ai_wmi_source_handles[AI_WMI_SOURCE_MAX_INSTANCES] = {
    ATOMIC_VAR_INIT(0u), ATOMIC_VAR_INIT(0u)
};
static _Atomic(uintptr_t) ai_wmi_source_contexts[AI_WMI_SOURCE_MAX_INSTANCES] = {
    ATOMIC_VAR_INIT((uintptr_t)0u), ATOMIC_VAR_INIT((uintptr_t)0u)
};
static atomic_uint_fast64_t ai_wmi_source_next_handle = ATOMIC_VAR_INIT(1u);
static atomic_uint ai_wmi_source_atexit_registered = ATOMIC_VAR_INIT(0u);

static void ai_wmi_source_cleanup_all(void);

static int ai_wmi_source_register_atexit(void) {
    unsigned expected = 0u;
    if (atomic_compare_exchange_strong_explicit(
        &ai_wmi_source_atexit_registered, &expected, 1u,
        memory_order_acq_rel, memory_order_relaxed
    )) {
        if (atexit(ai_wmi_source_cleanup_all) != 0) {
            atomic_store_explicit(
                &ai_wmi_source_atexit_registered, 0u, memory_order_release
            );
            return 0;
        }
    }
    return 1;
}

static uint64_t ai_wmi_source_allocate_handle(void) {
    uint_fast64_t current = atomic_load_explicit(
        &ai_wmi_source_next_handle, memory_order_relaxed
    );
    while (current < (uint_fast64_t)AI_WMI_SOURCE_RESERVED_HANDLE) {
        if (atomic_compare_exchange_weak_explicit(
            &ai_wmi_source_next_handle, &current, current + 1u,
            memory_order_relaxed, memory_order_relaxed
        )) {
            return (uint64_t)current;
        }
    }
    return 0u;
}

static size_t ai_wmi_source_reserve_slot(void) {
    for (size_t index = 0u; index < AI_WMI_SOURCE_MAX_INSTANCES; ++index) {
        uint_fast64_t expected = 0u;
        if (atomic_compare_exchange_strong_explicit(
            &ai_wmi_source_handles[index],
            &expected,
            (uint_fast64_t)AI_WMI_SOURCE_RESERVED_HANDLE,
            memory_order_acq_rel,
            memory_order_relaxed
        )) {
            return index;
        }
    }
    return AI_WMI_SOURCE_MAX_INSTANCES;
}

static void ai_wmi_source_release_reserved_slot(size_t index) {
    atomic_store_explicit(
        &ai_wmi_source_contexts[index], (uintptr_t)0u, memory_order_relaxed
    );
    atomic_store_explicit(
        &ai_wmi_source_handles[index], 0u, memory_order_release
    );
}

static ai_wmi_process_source_context *ai_wmi_source_resolve(
    uint64_t handle, size_t *slot_out
) {
    if (handle == 0u || handle == AI_WMI_SOURCE_RESERVED_HANDLE) return NULL;
    for (size_t index = 0u; index < AI_WMI_SOURCE_MAX_INSTANCES; ++index) {
        const uint_fast64_t registered = atomic_load_explicit(
            &ai_wmi_source_handles[index], memory_order_acquire
        );
        if (registered == (uint_fast64_t)handle) {
            const uintptr_t address = atomic_load_explicit(
                &ai_wmi_source_contexts[index], memory_order_acquire
            );
            if (address == (uintptr_t)0u) return NULL;
            if (slot_out != NULL) *slot_out = index;
            return (ai_wmi_process_source_context *)address;
        }
    }
    return NULL;
}

static void ai_wmi_source_store_failure(
    ai_wmi_process_source_context *context, HRESULT error, uint32_t state
) {
    DWORD win32_error = 0u;
    if (HRESULT_FACILITY(error) == FACILITY_WIN32) {
        win32_error = HRESULT_CODE(error);
    }
    atomic_store_explicit(&context->win32_error, win32_error, memory_order_relaxed);
    atomic_store_explicit(&context->hresult, (int)error, memory_order_relaxed);
    atomic_store_explicit(&context->state, state, memory_order_release);
}

static void ai_wmi_source_mark_degraded(
    ai_wmi_process_source_context *context, uint32_t win32_error,
    HRESULT hresult, uint32_t queue_status
) {
    const uint32_t state = atomic_load_explicit(&context->state, memory_order_acquire);
    if (state == AI_SOURCE_FAILED || state == AI_SOURCE_STOPPING) return;
    if (win32_error != 0u) {
        atomic_store_explicit(&context->win32_error, win32_error, memory_order_relaxed);
    }
    if (hresult != S_OK) {
        atomic_store_explicit(&context->hresult, (int)hresult, memory_order_relaxed);
    }
    if (queue_status != 0u) {
        atomic_store_explicit(
            &context->last_queue_status, queue_status, memory_order_relaxed
        );
    }
    atomic_store_explicit(&context->state, AI_SOURCE_DEGRADED, memory_order_release);
}

static HRESULT ai_wmi_set_proxy_security(IUnknown *proxy) {
    return CoSetProxyBlanket(
        proxy,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        NULL,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        NULL,
        EOAC_NONE
    );
}

static HRESULT ai_wmi_subscribe(
    IWbemServices *services, const WCHAR *query_text,
    IEnumWbemClassObject **enumerator_out
) {
    if (enumerator_out == NULL) return E_POINTER;
    *enumerator_out = NULL;

    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(query_text);
    if (language == NULL || query == NULL) {
        SysFreeString(language);
        SysFreeString(query);
        return E_OUTOFMEMORY;
    }

    HRESULT result = IWbemServices_ExecNotificationQuery(
        services,
        language,
        query,
        WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY,
        NULL,
        enumerator_out
    );
    SysFreeString(query);
    SysFreeString(language);
    if (FAILED(result)) return result;

    result = ai_wmi_set_proxy_security((IUnknown *)*enumerator_out);
    if (FAILED(result)) {
        IEnumWbemClassObject_Release(*enumerator_out);
        *enumerator_out = NULL;
    }
    return result;
}

static int ai_wmi_variant_to_u32(VARIANT *value, uint32_t *output) {
    if (value == NULL || output == NULL
        || value->vt == VT_EMPTY || value->vt == VT_NULL) {
        return 0;
    }
    VARIANT converted;
    VariantInit(&converted);
    const HRESULT result = VariantChangeType(&converted, value, 0u, VT_UI4);
    if (SUCCEEDED(result)) *output = (uint32_t)converted.ulVal;
    VariantClear(&converted);
    return SUCCEEDED(result) ? 1 : 0;
}

static int ai_wmi_variant_to_u64(VARIANT *value, uint64_t *output) {
    if (value == NULL || output == NULL
        || value->vt == VT_EMPTY || value->vt == VT_NULL) {
        return 0;
    }
    VARIANT converted;
    VariantInit(&converted);
    const HRESULT result = VariantChangeType(&converted, value, 0u, VT_UI8);
    if (SUCCEEDED(result)) *output = (uint64_t)converted.ullVal;
    VariantClear(&converted);
    return SUCCEEDED(result) ? 1 : 0;
}

static int ai_wmi_read_u32(
    IWbemClassObject *object, const WCHAR *property_name,
    uint32_t *value_out
) {
    VARIANT value;
    VariantInit(&value);
    const HRESULT result = IWbemClassObject_Get(
        object, property_name, 0, &value, NULL, NULL
    );
    const int converted = SUCCEEDED(result)
        ? ai_wmi_variant_to_u32(&value, value_out) : 0;
    VariantClear(&value);
    return converted;
}

static int ai_wmi_read_u64(
    IWbemClassObject *object, const WCHAR *property_name,
    uint64_t *value_out
) {
    VARIANT value;
    VariantInit(&value);
    const HRESULT result = IWbemClassObject_Get(
        object, property_name, 0, &value, NULL, NULL
    );
    const int converted = SUCCEEDED(result)
        ? ai_wmi_variant_to_u64(&value, value_out) : 0;
    VariantClear(&value);
    return converted;
}

static int ai_wmi_process_object(
    ai_wmi_process_source_context *context,
    IWbemClassObject *object,
    uint16_t kind
) {
    uint32_t process_id = 0u;
    uint32_t parent_process_id = 0u;
    uint32_t exit_status = 0u;
    uint64_t time_created = 0u;
    const int parent_available = ai_wmi_read_u32(
        object, L"ParentProcessID", &parent_process_id
    );
    const int exit_status_available = kind == AI_EVENT_PROCESS_STOP
        ? ai_wmi_read_u32(object, L"ExitStatus", &exit_status) : 1;
    const int time_available = ai_wmi_read_u64(
        object, L"TIME_CREATED", &time_created
    );

    if (!ai_wmi_read_u32(object, L"ProcessID", &process_id) || process_id == 0u) {
        (void)atomic_fetch_add_explicit(
            &context->malformed_events, 1u, memory_order_relaxed
        );
        ai_wmi_source_mark_degraded(context, 0u, S_OK, 0u);
        return 0;
    }

    FILETIME now_filetime;
    LARGE_INTEGER qpc;
    GetSystemTimeAsFileTime(&now_filetime);
    ZeroMemory(&qpc, sizeof(qpc));
    if (!QueryPerformanceCounter(&qpc) || qpc.QuadPart <= 0) {
        (void)atomic_fetch_add_explicit(
            &context->malformed_events, 1u, memory_order_relaxed
        );
        ai_wmi_source_mark_degraded(context, GetLastError(), S_OK, 0u);
        return 0;
    }
    const uint64_t fallback_utc =
        ((uint64_t)now_filetime.dwHighDateTime << 32u)
        | (uint64_t)now_filetime.dwLowDateTime;

    if (context->source_sequence == UINT64_MAX) {
        ai_wmi_source_store_failure(
            context, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW), AI_SOURCE_FAILED
        );
        return 0;
    }
    const uint64_t sequence = ++context->source_sequence;

    ai_observed_event event;
    const ai_wmi_process_event_status normalize_status = ai_wmi_process_event_normalize(
        kind,
        process_id,
        parent_process_id,
        parent_available,
        time_available ? time_created : 0u,
        fallback_utc,
        (uint64_t)qpc.QuadPart,
        /* The queue's source-session ID is fixed by the caller. The source
         * component receives it from the queue's opaque token through the
         * explicit start argument, not from provider metadata. */
        0u,
        sequence,
        exit_status,
        exit_status_available,
        &event
    );
    (void)normalize_status;
    return 0;
}

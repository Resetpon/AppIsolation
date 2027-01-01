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
    uint64_t queue_session_id;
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
    uint32_t source_loss_pending; /* Worker-thread-owned. */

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

static int ai_wmi_stop_requested(
    const ai_wmi_process_source_context *context
) {
    return WaitForSingleObject(context->stop_event, 0u) == WAIT_OBJECT_0;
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
        if (language != NULL) SysFreeString(language);
        if (query != NULL) SysFreeString(query);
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
    if (FAILED(result)) {
        if (*enumerator_out != NULL) {
            IEnumWbemClassObject_Release(*enumerator_out);
            *enumerator_out = NULL;
        }
        return result;
    }
    if (*enumerator_out == NULL) return E_UNEXPECTED;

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
        context->source_loss_pending = 1u;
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
        context->source_loss_pending = 1u;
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
        context->queue_session_id,
        sequence,
        exit_status,
        exit_status_available,
        &event
    );
    if (normalize_status != AI_WMI_PROCESS_EVENT_OK) {
        (void)atomic_fetch_add_explicit(
            &context->malformed_events, 1u, memory_order_relaxed
        );
        context->source_loss_pending = 1u;
        ai_wmi_source_mark_degraded(context, 0u, S_OK, 0u);
        return 0;
    }

    if (context->source_loss_pending != 0u) {
        event.flags |= AI_EVENT_FLAG_SOURCE_LOSS;
    }
    if (context->last_event_time_utc_100ns != 0u
        && event.observed_utc_100ns < context->last_event_time_utc_100ns) {
        event.flags |= AI_EVENT_FLAG_LATE;
    }
    if (event.observed_utc_100ns > context->last_event_time_utc_100ns) {
        context->last_event_time_utc_100ns = event.observed_utc_100ns;
    }

    (void)atomic_fetch_add_explicit(
        &context->events_seen, 1u, memory_order_relaxed
    );
    const ai_event_queue_status push_status = ai_event_pipeline_push(
        context->queue_handle, &event, NULL, 0u
    );
    if (push_status == AI_EVENT_QUEUE_OK) {
        context->source_loss_pending = 0u;
        return 1;
    }
    context->source_loss_pending = 1u;

    if (push_status == AI_EVENT_QUEUE_FULL) {
        (void)atomic_fetch_add_explicit(
            &context->queue_dropped, 1u, memory_order_relaxed
        );
    } else {
        (void)atomic_fetch_add_explicit(
            &context->malformed_events, 1u, memory_order_relaxed
        );
    }
    ai_wmi_source_mark_degraded(context, 0u, S_OK, (uint32_t)push_status);
    return 0;
}

static HRESULT ai_wmi_poll_one(
    ai_wmi_process_source_context *context,
    IEnumWbemClassObject *enumerator,
    uint16_t kind
) {
    IWbemClassObject *object = NULL;
    ULONG returned = 0u;
    const HRESULT result = IEnumWbemClassObject_Next(
        enumerator,
        AI_WMI_NEXT_TIMEOUT_MS,
        1u,
        &object,
        &returned
    );
    if (FAILED(result)) {
        if (object != NULL) IWbemClassObject_Release(object);
        return result;
    }
    if (returned == 0u) {
        if (object != NULL) IWbemClassObject_Release(object);
        return S_OK;
    }
    if (object == NULL) return E_UNEXPECTED;

    (void)ai_wmi_process_object(context, object, kind);
    IWbemClassObject_Release(object);
    return S_OK;
}

static DWORD WINAPI ai_wmi_process_source_worker(LPVOID parameter) {
    ai_wmi_process_source_context *context =
        (ai_wmi_process_source_context *)parameter;
    IWbemLocator *locator = NULL;
    IWbemServices *services = NULL;
    IEnumWbemClassObject *start_enumerator = NULL;
    IEnumWbemClassObject *stop_enumerator = NULL;

    HRESULT result = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(result)) {
        ai_wmi_source_store_failure(context, result, AI_SOURCE_FAILED);
        return 1u;
    }
    if (ai_wmi_stop_requested(context)) goto cleanup;

    result = CoCreateInstance(
        &CLSID_WbemLocator,
        NULL,
        CLSCTX_INPROC_SERVER,
        &IID_IWbemLocator,
        (void **)&locator
    );
    if (FAILED(result)) goto failed;
    if (ai_wmi_stop_requested(context)) goto cleanup;

    BSTR namespace_name = SysAllocString(L"ROOT\\CIMV2");
    if (namespace_name == NULL) {
        result = E_OUTOFMEMORY;
        goto failed;
    }
    result = IWbemLocator_ConnectServer(
        locator,
        namespace_name,
        NULL, NULL, NULL,
        0L,
        NULL,
        NULL,
        &services
    );
    SysFreeString(namespace_name);
    if (FAILED(result)) goto failed;
    if (ai_wmi_stop_requested(context)) goto cleanup;
    if (services == NULL) {
        result = E_UNEXPECTED;
        goto failed;
    }

    result = ai_wmi_set_proxy_security((IUnknown *)services);
    if (FAILED(result)) goto failed;
    if (ai_wmi_stop_requested(context)) goto cleanup;

    result = ai_wmi_subscribe(
        services,
        L"SELECT * FROM Win32_ProcessStartTrace",
        &start_enumerator
    );
    if (FAILED(result)) goto failed;
    if (ai_wmi_stop_requested(context)) goto cleanup;

    result = ai_wmi_subscribe(
        services,
        L"SELECT * FROM Win32_ProcessStopTrace",
        &stop_enumerator
    );
    if (FAILED(result)) goto failed;
    if (ai_wmi_stop_requested(context)) goto cleanup;

    atomic_store_explicit(&context->state, AI_SOURCE_RUNNING, memory_order_release);

    while (WaitForSingleObject(context->stop_event, 0u) == WAIT_TIMEOUT) {
        result = ai_wmi_poll_one(
            context, start_enumerator, AI_EVENT_PROCESS_START
        );
        if (FAILED(result)) {
            ai_wmi_source_store_failure(context, result, AI_SOURCE_FAILED);
            break;
        }
        if (WaitForSingleObject(context->stop_event, 0u) != WAIT_TIMEOUT) break;

        result = ai_wmi_poll_one(
            context, stop_enumerator, AI_EVENT_PROCESS_STOP
        );
        if (FAILED(result)) {
            ai_wmi_source_store_failure(context, result, AI_SOURCE_FAILED);
            break;
        }
    }

    goto cleanup;

failed:
    ai_wmi_source_store_failure(context, result, AI_SOURCE_FAILED);

cleanup:
    if (stop_enumerator != NULL) IEnumWbemClassObject_Release(stop_enumerator);
    if (start_enumerator != NULL) IEnumWbemClassObject_Release(start_enumerator);
    if (services != NULL) IWbemServices_Release(services);
    if (locator != NULL) IWbemLocator_Release(locator);
    CoUninitialize();
    if (WaitForSingleObject(context->stop_event, 0u) == WAIT_OBJECT_0) {
        atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
    }
    return 0u;
}

static void ai_wmi_source_remove_context(
    size_t slot_index, ai_wmi_process_source_context *context,
    int destroy_queue
) {
    atomic_store_explicit(
        &ai_wmi_source_handles[slot_index], 0u, memory_order_release
    );
    atomic_store_explicit(
        &ai_wmi_source_contexts[slot_index], (uintptr_t)0u, memory_order_release
    );
    if (context->thread != NULL) CloseHandle(context->thread);
    if (context->stop_event != NULL) CloseHandle(context->stop_event);
    if (destroy_queue && context->queue_handle != 0u) {
        (void)ai_event_pipeline_destroy(context->queue_handle);
    }
    free(context);
}

ai_wmi_process_source_status ai_wmi_process_source_start(
    uint64_t queue_handle,
    uint64_t *source_handle_out,
    uint32_t *win32_error_out,
    int32_t *hresult_out
) {
    if (source_handle_out != NULL) *source_handle_out = 0u;
    if (win32_error_out != NULL) *win32_error_out = 0u;
    if (hresult_out != NULL) *hresult_out = 0;
    if (source_handle_out == NULL || win32_error_out == NULL || hresult_out == NULL
        || queue_handle == 0u) {
        return AI_WMI_SOURCE_INVALID_ARGUMENT;
    }
    if (!atomic_is_lock_free(&ai_wmi_source_handles[0])
        || !atomic_is_lock_free(&ai_wmi_source_contexts[0])
        || !ai_wmi_source_register_atexit()) {
        return AI_WMI_SOURCE_ATOMICS_UNSUPPORTED;
    }

    uint32_t queue_source = 0u;
    uint64_t queue_session_id = 0u;
    if (ai_event_pipeline_get_identity(
        queue_handle, &queue_source, &queue_session_id
    ) != AI_EVENT_PIPELINE_OK
        || queue_source != AI_EVENT_SOURCE_PROCESS_WMI
        || queue_session_id == 0u) {
        return AI_WMI_SOURCE_QUEUE_INVALID;
    }

    const size_t slot_index = ai_wmi_source_reserve_slot();
    if (slot_index == AI_WMI_SOURCE_MAX_INSTANCES) {
        return AI_WMI_SOURCE_TOO_MANY_INSTANCES;
    }

    ai_wmi_process_source_context *context =
        (ai_wmi_process_source_context *)calloc(1u, sizeof(*context));
    if (context == NULL) {
        ai_wmi_source_release_reserved_slot(slot_index);
        return AI_WMI_SOURCE_OUT_OF_MEMORY;
    }
    context->queue_handle = queue_handle;
    context->queue_session_id = queue_session_id;
    atomic_init(&context->state, AI_SOURCE_STARTING);
    atomic_init(&context->win32_error, 0u);
    atomic_init(&context->hresult, 0);
    atomic_init(&context->events_seen, 0u);
    atomic_init(&context->malformed_events, 0u);
    atomic_init(&context->queue_dropped, 0u);
    atomic_init(&context->last_queue_status, 0u);

    context->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (context->stop_event == NULL) {
        *win32_error_out = GetLastError();
        free(context);
        ai_wmi_source_release_reserved_slot(slot_index);
        return AI_WMI_SOURCE_CREATE_EVENT_FAILED;
    }

    const uint64_t handle = ai_wmi_source_allocate_handle();
    if (handle == 0u) {
        CloseHandle(context->stop_event);
        free(context);
        ai_wmi_source_release_reserved_slot(slot_index);
        return AI_WMI_SOURCE_OUT_OF_MEMORY;
    }

    atomic_store_explicit(
        &ai_wmi_source_contexts[slot_index], (uintptr_t)context, memory_order_relaxed
    );
    atomic_store_explicit(
        &ai_wmi_source_handles[slot_index], (uint_fast64_t)handle, memory_order_release
    );

    context->thread = CreateThread(
        NULL, 0u, ai_wmi_process_source_worker, context, 0u, NULL
    );
    if (context->thread == NULL) {
        *win32_error_out = GetLastError();
        ai_wmi_source_remove_context(slot_index, context, 0);
        return AI_WMI_SOURCE_CREATE_THREAD_FAILED;
    }

    *source_handle_out = handle;
    return AI_WMI_SOURCE_OK;
}

ai_wmi_process_source_status ai_wmi_process_source_get_status(
    uint64_t source_handle,
    uint32_t *state_out,
    uint32_t *win32_error_out,
    int32_t *hresult_out,
    uint64_t *events_seen_out,
    uint64_t *malformed_events_out,
    uint64_t *queue_dropped_out,
    uint32_t *last_queue_status_out
) {
    if (state_out != NULL) *state_out = AI_SOURCE_DISABLED;
    if (win32_error_out != NULL) *win32_error_out = 0u;
    if (hresult_out != NULL) *hresult_out = 0;
    if (events_seen_out != NULL) *events_seen_out = 0u;
    if (malformed_events_out != NULL) *malformed_events_out = 0u;
    if (queue_dropped_out != NULL) *queue_dropped_out = 0u;
    if (last_queue_status_out != NULL) *last_queue_status_out = 0u;

    if (state_out == NULL || win32_error_out == NULL || hresult_out == NULL
        || events_seen_out == NULL || malformed_events_out == NULL
        || queue_dropped_out == NULL || last_queue_status_out == NULL) {
        return AI_WMI_SOURCE_INVALID_ARGUMENT;
    }
    ai_wmi_process_source_context *context =
        ai_wmi_source_resolve(source_handle, NULL);
    if (context == NULL) return AI_WMI_SOURCE_INVALID_HANDLE;

    *state_out = atomic_load_explicit(&context->state, memory_order_acquire);
    *win32_error_out = atomic_load_explicit(&context->win32_error, memory_order_relaxed);
    *hresult_out = atomic_load_explicit(&context->hresult, memory_order_relaxed);
    *events_seen_out = atomic_load_explicit(&context->events_seen, memory_order_relaxed);
    *malformed_events_out = atomic_load_explicit(
        &context->malformed_events, memory_order_relaxed
    );
    *queue_dropped_out = atomic_load_explicit(
        &context->queue_dropped, memory_order_relaxed
    );
    *last_queue_status_out = atomic_load_explicit(
        &context->last_queue_status, memory_order_relaxed
    );
    return AI_WMI_SOURCE_OK;
}

ai_wmi_process_source_status ai_wmi_process_source_stop(
    uint64_t source_handle,
    uint32_t timeout_ms,
    uint32_t *win32_error_out,
    int32_t *hresult_out
) {
    if (win32_error_out != NULL) *win32_error_out = 0u;
    if (hresult_out != NULL) *hresult_out = 0;
    if (win32_error_out == NULL || hresult_out == NULL) {
        return AI_WMI_SOURCE_INVALID_ARGUMENT;
    }

    size_t slot_index = AI_WMI_SOURCE_MAX_INSTANCES;
    ai_wmi_process_source_context *context =
        ai_wmi_source_resolve(source_handle, &slot_index);
    if (context == NULL) return AI_WMI_SOURCE_INVALID_HANDLE;

    atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
    if (!SetEvent(context->stop_event)) {
        *win32_error_out = GetLastError();
        return AI_WMI_SOURCE_WAIT_FAILED;
    }

    const DWORD effective_timeout = timeout_ms == 0u
        ? AI_WMI_STOP_WAIT_DEFAULT_MS : timeout_ms;
    const DWORD wait_result = WaitForSingleObject(context->thread, effective_timeout);
    if (wait_result == WAIT_TIMEOUT) return AI_WMI_SOURCE_STOP_TIMEOUT;
    if (wait_result != WAIT_OBJECT_0) {
        *win32_error_out = GetLastError();
        return AI_WMI_SOURCE_WAIT_FAILED;
    }

    *win32_error_out = atomic_load_explicit(
        &context->win32_error, memory_order_relaxed
    );
    *hresult_out = atomic_load_explicit(&context->hresult, memory_order_relaxed);
    ai_wmi_source_remove_context(slot_index, context, 0);
    return AI_WMI_SOURCE_OK;
}

static void ai_wmi_source_cleanup_all(void) {
    for (size_t index = 0u; index < AI_WMI_SOURCE_MAX_INSTANCES; ++index) {
        const uint_fast64_t handle = atomic_load_explicit(
            &ai_wmi_source_handles[index], memory_order_acquire
        );
        if (handle == 0u || handle == (uint_fast64_t)AI_WMI_SOURCE_RESERVED_HANDLE) continue;
        ai_wmi_process_source_context *context =
            ai_wmi_source_resolve((uint64_t)handle, NULL);
        if (context == NULL) continue;
        atomic_store_explicit(&context->state, AI_SOURCE_STOPPING, memory_order_release);
        (void)SetEvent(context->stop_event);
        const DWORD wait_result = WaitForSingleObject(
            context->thread, AI_WMI_STOP_WAIT_DEFAULT_MS
        );
        if (wait_result == WAIT_OBJECT_0) {
            ai_wmi_source_remove_context(index, context, 1);
        }
        /* If a COM call does not return promptly, do not free memory still
         * reachable by the worker. Process teardown will reclaim its handles. */
    }
}

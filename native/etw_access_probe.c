#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "etw_access_probe.h"

static uint32_t ai_check_well_known_membership(
    WELL_KNOWN_SID_TYPE sid_type,
    uint32_t *is_member,
    uint32_t *error_out
) {
    BYTE sid_storage[SECURITY_MAX_SID_SIZE];
    DWORD sid_size = (DWORD)sizeof(sid_storage);
    BOOL member = FALSE;

    if (is_member == NULL || error_out == NULL) {
        return AI_ETW_PROBE_INVALID_ARGUMENT;
    }
    *is_member = 0u;
    *error_out = ERROR_SUCCESS;

    if (!CreateWellKnownSid(sid_type, NULL, (PSID)sid_storage, &sid_size)) {
        *error_out = (uint32_t)GetLastError();
        return AI_ETW_PROBE_CHECK_FAILED;
    }
    if (!CheckTokenMembership(NULL, (PSID)sid_storage, &member)) {
        *error_out = GetLastError();
        return AI_ETW_PROBE_CHECK_FAILED;
    }
    *is_member = member ? 1u : 0u;
    return AI_ETW_PROBE_OK;
}

static void ai_etw_access_clear_outputs(
    uint32_t *is_administrator,
    uint32_t *is_performance_log_user,
    uint32_t *is_local_system,
    uint32_t *is_local_service,
    uint32_t *is_network_service,
    uint32_t *can_control_standard_session,
    uint32_t *can_control_nt_kernel_logger,
    uint32_t *win32_error
) {
    if (is_administrator != NULL) *is_administrator = 0u;
    if (is_performance_log_user != NULL) *is_performance_log_user = 0u;
    if (is_local_system != NULL) *is_local_system = 0u;
    if (is_local_service != NULL) *is_local_service = 0u;
    if (is_network_service != NULL) *is_network_service = 0u;
    if (can_control_standard_session != NULL) *can_control_standard_session = 0u;
    if (can_control_nt_kernel_logger != NULL) *can_control_nt_kernel_logger = 0u;
    if (win32_error != NULL) *win32_error = ERROR_SUCCESS;
}

uint32_t ai_etw_access_probe(
    uint32_t *is_administrator,
    uint32_t *is_performance_log_user,
    uint32_t *is_local_system,
    uint32_t *is_local_service,
    uint32_t *is_network_service,
    uint32_t *can_control_standard_session,
    uint32_t *can_control_nt_kernel_logger,
    uint32_t *win32_error
) {
    ai_etw_access_clear_outputs(
        is_administrator, is_performance_log_user, is_local_system,
        is_local_service, is_network_service, can_control_standard_session,
        can_control_nt_kernel_logger, win32_error
    );
    if (is_administrator == NULL || is_performance_log_user == NULL
        || is_local_system == NULL || is_local_service == NULL
        || is_network_service == NULL || can_control_standard_session == NULL
        || can_control_nt_kernel_logger == NULL || win32_error == NULL) {
        return AI_ETW_PROBE_INVALID_ARGUMENT;
    }

    uint32_t status = ai_check_well_known_membership(
        WinBuiltinAdministratorsSid, is_administrator, win32_error
    );
    if (status != AI_ETW_PROBE_OK) return status;

    status = ai_check_well_known_membership(
        WinBuiltinPerfLoggingUsersSid, is_performance_log_user, (DWORD *)win32_error
    );
    if (status != AI_ETW_PROBE_OK) goto fail;

    status = ai_check_well_known_membership(
        WinLocalSystemSid, is_local_system, (DWORD *)win32_error
    );
    if (status != AI_ETW_PROBE_OK) goto fail;

    status = ai_check_well_known_membership(
        WinLocalServiceSid, is_local_service, (DWORD *)win32_error
    );
    if (status != AI_ETW_PROBE_OK) goto fail;

    status = ai_check_well_known_membership(
        WinNetworkServiceSid, is_network_service, (DWORD *)win32_error
    );
    if (status != AI_ETW_PROBE_OK) goto fail;

    *can_control_standard_session =
        (*is_administrator != 0u
         || *is_performance_log_user != 0u
         || *is_local_system != 0u
         || *is_local_service != 0u
         || *is_network_service != 0u) ? 1u : 0u;

    *can_control_nt_kernel_logger =
        (*is_administrator != 0u || *is_local_system != 0u) ? 1u : 0u;

    return AI_ETW_PROBE_OK;

fail:
    ai_etw_access_clear_outputs(
        is_administrator, is_performance_log_user, is_local_system,
        is_local_service, is_network_service, can_control_standard_session,
        can_control_nt_kernel_logger, NULL
    );
    return status;
}

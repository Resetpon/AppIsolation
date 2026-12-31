#include "etw_access_probe.h"
#include <windows.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t g_memberships;
static DWORD g_last_error;

void SetLastError(DWORD error) {
    g_last_error = error;
}

DWORD GetLastError(void) {
    return g_last_error;
}
static WELL_KNOWN_SID_TYPE g_fail_create_type = 0u;
static WELL_KNOWN_SID_TYPE g_fail_check_type = 0u;

static uint32_t membership_bit(WELL_KNOWN_SID_TYPE sid_type) {
    switch (sid_type) {
        case WinBuiltinAdministratorsSid: return 1u << 0u;
        case WinBuiltinPerfLoggingUsersSid: return 1u << 1u;
        case WinLocalSystemSid: return 1u << 2u;
        case WinLocalServiceSid: return 1u << 3u;
        case WinNetworkServiceSid: return 1u << 4u;
        default: return 0u;
    }
}

BOOL CreateWellKnownSid(WELL_KNOWN_SID_TYPE sid_type, PSID domain_sid, PSID sid, DWORD *sid_size) {
    (void)domain_sid;
    if (sid_type == g_fail_create_type) {
        SetLastError(1234u);
        return FALSE;
    }
    if (sid == NULL || sid_size == NULL || *sid_size < 1u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ((BYTE *)sid)[0] = (BYTE)sid_type;
    *sid_size = 1u;
    return TRUE;
}

BOOL CheckTokenMembership(HANDLE token, PSID sid, PBOOL is_member) {
    (void)token;
    if (sid == NULL || is_member == NULL) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const WELL_KNOWN_SID_TYPE sid_type = (WELL_KNOWN_SID_TYPE)((BYTE *)sid)[0];
    if (sid_type == g_fail_check_type) {
        SetLastError(5678u);
        return FALSE;
    }
    *is_member = (g_memberships & membership_bit(sid_type)) != 0u ? TRUE : FALSE;
    return TRUE;
}

static void reset_test_state(void) {
    g_memberships = 0u;
    g_fail_create_type = 0u;
    g_fail_check_type = 0u;
    SetLastError(ERROR_SUCCESS);
}

static uint32_t run_probe(
    uint32_t *admin, uint32_t *perf_log, uint32_t *system,
    uint32_t *local_service, uint32_t *network_service,
    uint32_t *session, uint32_t *kernel, uint32_t *error
) {
    return ai_etw_access_probe(admin, perf_log, system, local_service,
        network_service, session, kernel, error);
}

static void test_unprivileged_user_has_no_session_control_hint(void) {
    reset_test_state();
    uint32_t a=9u,p=9u,s=9u,l=9u,n=9u,c=9u,k=9u,e=9u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_OK);
    assert(a==0u && p==0u && s==0u && l==0u && n==0u);
    assert(c==0u && k==0u && e==ERROR_SUCCESS);
}

static void test_performance_log_user_can_control_standard_session_only(void) {
    reset_test_state();
    g_memberships = 1u << 1u;
    uint32_t a=0u,p=0u,s=0u,l=0u,n=0u,c=0u,k=0u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_OK);
    assert(a==0u && p==1u && c==1u && k==0u);
}

static void test_administrator_can_control_both_session_classes(void) {
    reset_test_state();
    g_memberships = 1u << 0u;
    uint32_t a=0u,p=0u,s=0u,l=0u,n=0u,c=0u,k=0u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_OK);
    assert(a==1u && c==1u && k==1u);
}

static void test_local_system_can_control_both_session_classes(void) {
    reset_test_state();
    g_memberships = 1u << 2u;
    uint32_t a=0u,p=0u,s=0u,l=0u,n=0u,c=0u,k=0u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_OK);
    assert(s==1u && c==1u && k==1u);
}

static void test_local_services_can_control_standard_sessions_only(void) {
    reset_test_state();
    g_memberships = (1u << 3u) | (1u << 4u);
    uint32_t a=0u,p=0u,s=0u,l=0u,n=0u,c=0u,k=0u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_OK);
    assert(l==1u && n==1u && c==1u && k==0u);
}

static void test_sid_creation_failure_clears_partial_results(void) {
    reset_test_state();
    g_memberships = 1u << 0u;
    g_fail_create_type = WinLocalServiceSid;
    uint32_t a=9u,p=9u,s=9u,l=9u,n=9u,c=9u,k=9u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_CHECK_FAILED);
    assert(a==0u && p==0u && s==0u && l==0u && n==0u && c==0u && k==0u);
    assert(e==1234u);
}

static void test_membership_check_failure_clears_partial_results(void) {
    reset_test_state();
    g_memberships = 1u << 0u;
    g_fail_check_type = WinLocalServiceSid;
    uint32_t a=9u,p=9u,s=9u,l=9u,n=9u,c=9u,k=9u,e=0u;
    assert(run_probe(&a,&p,&s,&l,&n,&c,&k,&e) == AI_ETW_PROBE_CHECK_FAILED);
    assert(a==0u && p==0u && s==0u && l==0u && n==0u && c==0u && k==0u);
    assert(e==5678u);
}

static void test_invalid_arguments(void) {
    reset_test_state();
    uint32_t p=9u,s=9u,l=9u,n=9u,c=9u,k=9u,e=9u;
    assert(ai_etw_access_probe(NULL,&p,&s,&l,&n,&c,&k,&e)==AI_ETW_PROBE_INVALID_ARGUMENT);
    assert(p==0u && s==0u && l==0u && n==0u && c==0u && k==0u && e==0u);
}

int main(void) {
    test_unprivileged_user_has_no_session_control_hint();
    test_performance_log_user_can_control_standard_session_only();
    test_administrator_can_control_both_session_classes();
    test_local_system_can_control_both_session_classes();
    test_local_services_can_control_standard_sessions_only();
    test_sid_creation_failure_clears_partial_results();
    test_membership_check_failure_clears_partial_results();
    test_invalid_arguments();
    puts("ETW access probe tests passed.");
    return 0;
}

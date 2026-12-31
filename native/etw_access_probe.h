#ifndef APPI_ETW_ACCESS_PROBE_H
#define APPI_ETW_ACCESS_PROBE_H

#include <stdint.h>

#define AI_ETW_PROBE_OK 0u
#define AI_ETW_PROBE_INVALID_ARGUMENT 1u
#define AI_ETW_PROBE_CHECK_FAILED 2u

/* Read-only capability hints derived from the current effective token.
 * A positive result is not a guarantee that a specific ETW provider/session
 * will start; provider and machine policy can still deny access. */
uint32_t ai_etw_access_probe(
    uint32_t *is_administrator,
    uint32_t *is_performance_log_user,
    uint32_t *is_local_system,
    uint32_t *is_local_service,
    uint32_t *is_network_service,
    uint32_t *can_control_standard_session,
    uint32_t *can_control_nt_kernel_logger,
    uint32_t *win32_error
);

#endif

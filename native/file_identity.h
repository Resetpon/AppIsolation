#ifndef APPI_FILE_IDENTITY_H
#define APPI_FILE_IDENTITY_H

#include <stddef.h>
#include <stdint.h>

#define AI_FILE_PATH_UNITS 2048u
#define AI_FILE_SHA256_HEX_UNITS 65u
#define AI_SIGNER_NAME_UNITS 512u
#define AI_SIGNING_TIME_UTC_UNITS 25u

#define AI_FILE_INSPECT_OK 0u
#define AI_FILE_INSPECT_INVALID_ARGUMENT 1u
#define AI_FILE_INSPECT_OPEN_FAILED 2u
#define AI_FILE_INSPECT_SIZE_FAILED 3u
#define AI_FILE_INSPECT_CRYPTO_INIT_FAILED 4u
#define AI_FILE_INSPECT_CRYPTO_FAILED 5u
#define AI_FILE_INSPECT_READ_FAILED 6u
#define AI_FILE_INSPECT_FILE_CHANGED 7u

#define AI_SIGNATURE_NOT_CHECKED 0u
#define AI_SIGNATURE_TRUSTED 1u
#define AI_SIGNATURE_UNSIGNED 2u
#define AI_SIGNATURE_NOT_TRUSTED 3u

#define AI_SIGNER_METADATA_NOT_AVAILABLE 0u
#define AI_SIGNER_METADATA_AVAILABLE 1u
#define AI_SIGNER_METADATA_PARTIAL 2u

/* Hashes the opened file and evaluates Authenticode trust on that same handle.
 * Signature verification uses the local Windows trust policy and does not
 * perform online revocation retrieval. No file contents are modified. */
uint32_t ai_file_inspect(
    const uint16_t *path, size_t path_length,
    uint16_t *sha256_hex, size_t sha256_capacity,
    uint64_t *file_size, uint32_t *signature_status,
    uint32_t *signature_error, uint32_t *win32_error,
    uint32_t *crypto_error,
    uint16_t *signer_subject, size_t signer_subject_capacity,
    uint16_t *signer_issuer, size_t signer_issuer_capacity,
    uint16_t *certificate_sha256_hex, size_t certificate_sha256_capacity,
    uint16_t *signing_time_utc, size_t signing_time_utc_capacity,
    uint32_t *signer_metadata_status, uint32_t *signer_metadata_error
);
#endif

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <windows.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <stdint.h>
#include "file_identity.h"

#define AI_SHA256_BYTES 32u
#define AI_HASH_READ_CHUNK 65536u
#define AI_MAX_HASH_OBJECT_BYTES (1024u * 1024u)
#define AI_NTSTATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000Du)
#define AI_NTSTATUS_NO_MEMORY ((NTSTATUS)0xC0000017u)

/* Match the Windows SDK WINTRUST_ACTION_GENERIC_VERIFY_V2 identifier. */
static GUID AI_WINTRUST_ACTION_GENERIC_VERIFY_V2 = {
    0x00aac56bu, 0xcd44u, 0x11d0u,
    {0x8cu, 0xc2u, 0x00u, 0xc0u, 0x4fu, 0xc2u, 0x95u, 0xeeu}
};

_Static_assert(sizeof(WCHAR) == sizeof(uint16_t), "Windows WCHAR must be 16 bits");

static void ai_write_sha256_hex(const UCHAR digest[AI_SHA256_BYTES], uint16_t output[AI_FILE_SHA256_HEX_UNITS]) {
    static const WCHAR hex[] = {'0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f'};
    for (size_t i = 0u; i < AI_SHA256_BYTES; ++i) {
        output[i * 2u] = (uint16_t)hex[(digest[i] >> 4u) & 0x0fu];
        output[i * 2u + 1u] = (uint16_t)hex[digest[i] & 0x0fu];
    }
    output[AI_FILE_SHA256_HEX_UNITS - 1u] = 0u;
}

static void ai_close_signature_state(WINTRUST_DATA *trust_data) {
    trust_data->dwStateAction = WTD_STATEACTION_CLOSE;
    (void)WinVerifyTrust((HWND)INVALID_HANDLE_VALUE,
        &AI_WINTRUST_ACTION_GENERIC_VERIFY_V2, trust_data);
}


typedef CRYPT_PROVIDER_DATA *(WINAPI *AI_PFN_GET_PROVIDER_DATA)(HANDLE);
typedef CRYPT_PROVIDER_SGNR *(WINAPI *AI_PFN_GET_PROVIDER_SIGNER)(CRYPT_PROVIDER_DATA *, DWORD, BOOL, DWORD);
typedef CRYPT_PROVIDER_CERT *(WINAPI *AI_PFN_GET_PROVIDER_CERT)(CRYPT_PROVIDER_SGNR *, DWORD);

static DWORD ai_metadata_error_or_invalid_data(void) {
    const DWORD error = GetLastError();
    return error == ERROR_SUCCESS ? ERROR_INVALID_DATA : error;
}

static void ai_write_two_digits(uint16_t *out, size_t offset, WORD value) {
    out[offset] = (uint16_t)('0' + (value / 10u));
    out[offset + 1u] = (uint16_t)('0' + (value % 10u));
}

static BOOL ai_write_signing_time(const FILETIME *file_time, uint16_t *out) {
    SYSTEMTIME time_value;
    ZeroMemory(&time_value, sizeof(time_value));
    if (!FileTimeToSystemTime(file_time, &time_value)) {
        return FALSE;
    }
    const WORD year = time_value.wYear;
    out[0] = (uint16_t)('0' + ((year / 1000u) % 10u));
    out[1] = (uint16_t)('0' + ((year / 100u) % 10u));
    out[2] = (uint16_t)('0' + ((year / 10u) % 10u));
    out[3] = (uint16_t)('0' + (year % 10u));
    out[4] = '-';
    ai_write_two_digits(out, 5u, time_value.wMonth);
    out[7] = '-';
    ai_write_two_digits(out, 8u, time_value.wDay);
    out[10] = ' ';
    ai_write_two_digits(out, 11u, time_value.wHour);
    out[13] = ':';
    ai_write_two_digits(out, 14u, time_value.wMinute);
    out[16] = ':';
    ai_write_two_digits(out, 17u, time_value.wSecond);
    out[19] = ' ';
    out[20] = 'U';
    out[21] = 'T';
    out[22] = 'C';
    out[23] = 0u;
    return TRUE;
}

static void ai_write_certificate_sha256(
    const BYTE digest[32],
    uint16_t output[AI_FILE_SHA256_HEX_UNITS]
) {
    static const WCHAR hex[] = {'0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f'};
    for (size_t i = 0u; i < 32u; ++i) {
        output[i * 2u] = (uint16_t)hex[(digest[i] >> 4u) & 0x0fu];
        output[i * 2u + 1u] = (uint16_t)hex[digest[i] & 0x0fu];
    }
    output[64] = 0u;
}

/* WTHelper APIs have no import library and may change between OS versions.
 * Resolve them dynamically, consume only SDK-defined structures, and treat
 * metadata as optional: signature verification remains authoritative. */
static void ai_extract_signer_metadata(
    WINTRUST_DATA *trust_data,
    uint16_t *subject, size_t subject_capacity,
    uint16_t *issuer, size_t issuer_capacity,
    uint16_t *certificate_sha256_hex, size_t certificate_sha256_capacity,
    uint16_t *signing_time_utc, size_t signing_time_capacity,
    uint32_t *metadata_status, uint32_t *metadata_error
) {
    *metadata_status = AI_SIGNER_METADATA_NOT_AVAILABLE;
    *metadata_error = ERROR_SUCCESS;
    subject[0] = 0u;
    issuer[0] = 0u;
    certificate_sha256_hex[0] = 0u;
    signing_time_utc[0] = 0u;

    if (subject_capacity < 2u || subject_capacity > UINT32_MAX
        || issuer_capacity < 2u || issuer_capacity > UINT32_MAX
        || certificate_sha256_capacity < AI_FILE_SHA256_HEX_UNITS
        || signing_time_capacity < AI_SIGNING_TIME_UTC_UNITS) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ERROR_INSUFFICIENT_BUFFER;
        return;
    }

    static const WCHAR wintrust_dll_name[] = {
        'w','i','n','t','t','r','u','s','t','.','d','l','l',0
    };
    HMODULE wintrust_module = LoadLibraryW(wintrust_dll_name);
    if (wintrust_module == NULL) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ai_metadata_error_or_invalid_data();
        return;
    }

    AI_PFN_GET_PROVIDER_DATA get_provider_data =
        (AI_PFN_GET_PROVIDER_DATA)GetProcAddress(wintrust_module, "WTHelperProvDataFromStateData");
    AI_PFN_GET_PROVIDER_SIGNER get_provider_signer =
        (AI_PFN_GET_PROVIDER_SIGNER)GetProcAddress(wintrust_module, "WTHelperGetProvSignerFromChain");
    AI_PFN_GET_PROVIDER_CERT get_provider_cert =
        (AI_PFN_GET_PROVIDER_CERT)GetProcAddress(wintrust_module, "WTHelperGetProvCertFromChain");

    if (get_provider_data == NULL || get_provider_signer == NULL || get_provider_cert == NULL
        || trust_data->hWVTStateData == NULL) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ERROR_PROC_NOT_FOUND;
        (void)FreeLibrary(wintrust_module);
        return;
    }

    CRYPT_PROVIDER_DATA *provider_data = get_provider_data(trust_data->hWVTStateData);
    if (provider_data == NULL || provider_data->csSigners == 0u || provider_data->pasSigners == NULL) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ERROR_INVALID_DATA;
        (void)FreeLibrary(wintrust_module);
        return;
    }

    CRYPT_PROVIDER_SGNR *signer = get_provider_signer(provider_data, 0u, FALSE, 0u);
    if (signer == NULL) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ERROR_INVALID_DATA;
        (void)FreeLibrary(wintrust_module);
        return;
    }

    CRYPT_PROVIDER_CERT *provider_cert = get_provider_cert(signer, 0u);
    if (provider_cert == NULL || provider_cert->pCert == NULL) {
        *metadata_status = AI_SIGNER_METADATA_PARTIAL;
        *metadata_error = ERROR_INVALID_DATA;
        (void)FreeLibrary(wintrust_module);
        return;
    }

    BOOL subject_ok = FALSE;
    BOOL issuer_ok = FALSE;
    BOOL thumbprint_ok = FALSE;
    DWORD name_chars = CertGetNameStringW(
        provider_cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0u, NULL,
        (LPWSTR)subject, (DWORD)subject_capacity
    );
    if (name_chars > 1u && name_chars <= subject_capacity && subject[name_chars - 1u] == 0u) {
        subject_ok = TRUE;
    } else {
        *metadata_error = ai_metadata_error_or_invalid_data();
        subject[0] = 0u;
    }

    name_chars = CertGetNameStringW(
        provider_cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, NULL,
        (LPWSTR)issuer, (DWORD)issuer_capacity
    );
    if (name_chars > 1u && name_chars <= issuer_capacity && issuer[name_chars - 1u] == 0u) {
        issuer_ok = TRUE;
    } else {
        if (*metadata_error == ERROR_SUCCESS) *metadata_error = ai_metadata_error_or_invalid_data();
        issuer[0] = 0u;
    }

    BYTE certificate_digest[32];
    DWORD digest_bytes = (DWORD)sizeof(certificate_digest);
    if (CertGetCertificateContextProperty(
        provider_cert->pCert, CERT_SHA256_HASH_PROP_ID,
        certificate_digest, &digest_bytes
    ) && digest_bytes == sizeof(certificate_digest)) {
        ai_write_certificate_sha256(certificate_digest, certificate_sha256_hex);
        thumbprint_ok = TRUE;
    } else {
        if (*metadata_error == ERROR_SUCCESS) *metadata_error = ai_metadata_error_or_invalid_data();
        certificate_sha256_hex[0] = 0u;
    }

    /* A timestamp is reported only when WinTrust exposes a timestamp signer.
     * Never substitute the current verification time for a signing timestamp. */
    BOOL timestamp_conversion_failed = FALSE;
    if (signer->pasCounterSigners != NULL) {
        const DWORD limit = signer->csCounterSigners < 16u ? signer->csCounterSigners : 16u;
        for (DWORD i = 0u; i < limit; ++i) {
            if (signer->pasCounterSigners[i].dwSignerType == SGNR_TYPE_TIMESTAMP) {
                if (!ai_write_signing_time(&signer->pasCounterSigners[i].sftVerifyAsOf, signing_time_utc)) {
                    timestamp_conversion_failed = TRUE;
                    if (*metadata_error == ERROR_SUCCESS) *metadata_error = ai_metadata_error_or_invalid_data();
                }
                break;
            }
        }
    }

    *metadata_status = subject_ok && issuer_ok && thumbprint_ok && !timestamp_conversion_failed
        ? AI_SIGNER_METADATA_AVAILABLE : AI_SIGNER_METADATA_PARTIAL;
    (void)FreeLibrary(wintrust_module);
}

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
) {
    if (path == NULL || path_length == 0u || path_length >= AI_FILE_PATH_UNITS
        || sha256_hex == NULL || sha256_capacity < AI_FILE_SHA256_HEX_UNITS
        || file_size == NULL || signature_status == NULL || signature_error == NULL
        || win32_error == NULL || crypto_error == NULL
        || signer_subject == NULL || signer_subject_capacity < AI_SIGNER_NAME_UNITS || signer_subject_capacity > UINT32_MAX
        || signer_issuer == NULL || signer_issuer_capacity < AI_SIGNER_NAME_UNITS || signer_issuer_capacity > UINT32_MAX
        || certificate_sha256_hex == NULL || certificate_sha256_capacity < AI_FILE_SHA256_HEX_UNITS
        || signing_time_utc == NULL || signing_time_utc_capacity < AI_SIGNING_TIME_UTC_UNITS
        || signer_metadata_status == NULL || signer_metadata_error == NULL) {
        return AI_FILE_INSPECT_INVALID_ARGUMENT;
    }

    *file_size = 0u;
    *signature_status = AI_SIGNATURE_NOT_CHECKED;
    *signature_error = 0u;
    *win32_error = ERROR_SUCCESS;
    *crypto_error = 0u;
    *signer_metadata_status = AI_SIGNER_METADATA_NOT_AVAILABLE;
    *signer_metadata_error = ERROR_SUCCESS;
    sha256_hex[0] = 0u;
    signer_subject[0] = 0u;
    signer_issuer[0] = 0u;
    certificate_sha256_hex[0] = 0u;
    signing_time_utc[0] = 0u;

    WCHAR terminated_path[AI_FILE_PATH_UNITS];
    for (size_t i = 0u; i < path_length; ++i) {
        if (path[i] == 0u) return AI_FILE_INSPECT_INVALID_ARGUMENT;
        terminated_path[i] = (WCHAR)path[i];
    }
    terminated_path[path_length] = 0u;

    /* Exclude concurrent write opens while hashing; delete sharing preserves access
     * to the opened file object if its pathname is replaced. */
    HANDLE file = CreateFileW(
        terminated_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL
    );
    if (file == INVALID_HANDLE_VALUE) {
        *win32_error = GetLastError();
        return AI_FILE_INSPECT_OPEN_FAILED;
    }

    uint32_t result = AI_FILE_INSPECT_CRYPTO_INIT_FAILED;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size)) {
        *win32_error = GetLastError();
        result = AI_FILE_INSPECT_SIZE_FAILED;
        goto cleanup_file;
    }
    if (size.QuadPart < 0) {
        *win32_error = ERROR_INVALID_DATA;
        result = AI_FILE_INSPECT_SIZE_FAILED;
        goto cleanup_file;
    }
    *file_size = (uint64_t)size.QuadPart;

    static const WCHAR sha256_algorithm[] = {'S','H','A','2','5','6',0};
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    PUCHAR hash_object = NULL;
    UCHAR digest[AI_SHA256_BYTES];
    UCHAR read_buffer[AI_HASH_READ_CHUNK];
    ULONG object_length = 0u;
    ULONG hash_length = 0u;
    ULONG property_bytes = 0u;
    uint64_t total_read = 0u;
    NTSTATUS crypto_status = BCryptOpenAlgorithmProvider(&algorithm, sha256_algorithm, NULL, 0u);
    if (crypto_status < 0) {
        *crypto_error = (uint32_t)crypto_status;
        goto cleanup_crypto;
    }

    crypto_status = BCryptGetProperty(
        algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_length,
        (ULONG)sizeof(object_length), &property_bytes, 0u
    );
    if (crypto_status < 0 || property_bytes != sizeof(object_length)
        || object_length == 0u || object_length > AI_MAX_HASH_OBJECT_BYTES) {
        *crypto_error = crypto_status < 0 ? (uint32_t)crypto_status : (uint32_t)AI_NTSTATUS_INVALID_PARAMETER;
        goto cleanup_crypto;
    }

    property_bytes = 0u;
    crypto_status = BCryptGetProperty(
        algorithm, BCRYPT_HASH_LENGTH, (PUCHAR)&hash_length,
        (ULONG)sizeof(hash_length), &property_bytes, 0u
    );
    if (crypto_status < 0 || property_bytes != sizeof(hash_length) || hash_length != AI_SHA256_BYTES) {
        *crypto_error = crypto_status < 0 ? (uint32_t)crypto_status : (uint32_t)AI_NTSTATUS_INVALID_PARAMETER;
        goto cleanup_crypto;
    }

    hash_object = (PUCHAR)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, object_length);
    if (hash_object == NULL) {
        *crypto_error = (uint32_t)AI_NTSTATUS_NO_MEMORY;
        goto cleanup_crypto;
    }
    crypto_status = BCryptCreateHash(algorithm, &hash, hash_object, object_length, NULL, 0u, 0u);
    if (crypto_status < 0) {
        *crypto_error = (uint32_t)crypto_status;
        goto cleanup_crypto;
    }

    for (;;) {
        DWORD bytes_read = 0u;
        if (!ReadFile(file, read_buffer, (DWORD)sizeof(read_buffer), &bytes_read, NULL)) {
            *win32_error = GetLastError();
            result = AI_FILE_INSPECT_READ_FAILED;
            goto cleanup_crypto;
        }
        if (bytes_read == 0u) break;
        if (total_read > UINT64_MAX - (uint64_t)bytes_read) {
            *win32_error = ERROR_ARITHMETIC_OVERFLOW;
            result = AI_FILE_INSPECT_READ_FAILED;
            goto cleanup_crypto;
        }
        total_read += (uint64_t)bytes_read;
        crypto_status = BCryptHashData(hash, read_buffer, bytes_read, 0u);
        if (crypto_status < 0) {
            *crypto_error = (uint32_t)crypto_status;
            result = AI_FILE_INSPECT_CRYPTO_FAILED;
            goto cleanup_crypto;
        }
    }

    if (total_read != *file_size) {
        *win32_error = ERROR_FILE_INVALID;
        result = AI_FILE_INSPECT_FILE_CHANGED;
        goto cleanup_crypto;
    }

    crypto_status = BCryptFinishHash(hash, digest, AI_SHA256_BYTES, 0u);
    if (crypto_status < 0) {
        *crypto_error = (uint32_t)crypto_status;
        result = AI_FILE_INSPECT_CRYPTO_FAILED;
        goto cleanup_crypto;
    }
    ai_write_sha256_hex(digest, sha256_hex);
    result = AI_FILE_INSPECT_OK;

    /* Verify the same file handle used for hashing to avoid validating a
     * different pathname target after a file replacement. */
    /* BCryptHashData leaves the file pointer at EOF. Rewind explicitly so
     * WinTrust receives the same handle positioned at the start of the file. */
    LARGE_INTEGER file_start;
    file_start.QuadPart = 0;
    if (!SetFilePointerEx(file, file_start, NULL, FILE_BEGIN)) {
        const DWORD seek_error = GetLastError();
        *signature_status = AI_SIGNATURE_NOT_TRUSTED;
        *signature_error = (uint32_t)HRESULT_FROM_WIN32(seek_error);
        goto cleanup_crypto;
    }

    WINTRUST_FILE_INFO file_info;
    ZeroMemory(&file_info, sizeof(file_info));
    file_info.cbStruct = sizeof(file_info);
    file_info.pcwszFilePath = terminated_path;
    file_info.hFile = file;

    WINTRUST_DATA trust_data;
    ZeroMemory(&trust_data, sizeof(trust_data));
    trust_data.cbStruct = sizeof(trust_data);
    trust_data.dwUIChoice = WTD_UI_NONE;
    trust_data.fdwRevocationChecks = WTD_REVOKE_NONE;
    trust_data.dwUnionChoice = WTD_CHOICE_FILE;
    trust_data.pFile = &file_info;
    trust_data.dwStateAction = WTD_STATEACTION_VERIFY;
    /* Cache only: no online revocation check or certificate retrieval. */
    trust_data.dwProvFlags = WTD_REVOCATION_CHECK_NONE | WTD_CACHE_ONLY_URL_RETRIEVAL;
    trust_data.dwUIContext = 0u;

    const LONG trust_result = WinVerifyTrust(
        (HWND)INVALID_HANDLE_VALUE,
        &AI_WINTRUST_ACTION_GENERIC_VERIFY_V2,
        &trust_data
    );
    *signature_error = (uint32_t)trust_result;
    if (trust_result == ERROR_SUCCESS) {
        *signature_status = AI_SIGNATURE_TRUSTED;
        ai_extract_signer_metadata(
            &trust_data,
            signer_subject, signer_subject_capacity,
            signer_issuer, signer_issuer_capacity,
            certificate_sha256_hex, certificate_sha256_capacity,
            signing_time_utc, signing_time_utc_capacity,
            signer_metadata_status, signer_metadata_error
        );
    } else if ((uint32_t)trust_result == (uint32_t)TRUST_E_NOSIGNATURE) {
        *signature_status = AI_SIGNATURE_UNSIGNED;
    } else {
        *signature_status = AI_SIGNATURE_NOT_TRUSTED;
    }
    ai_close_signature_state(&trust_data);

cleanup_crypto:
    if (hash != NULL) (void)BCryptDestroyHash(hash);
    if (hash_object != NULL) (void)HeapFree(GetProcessHeap(), 0u, hash_object);
    if (algorithm != NULL) (void)BCryptCloseAlgorithmProvider(algorithm, 0u);
    if (result != AI_FILE_INSPECT_OK) {
        sha256_hex[0] = 0u;
        *signature_status = AI_SIGNATURE_NOT_CHECKED;
    }
cleanup_file:
    (void)CloseHandle(file);
    return result;
}

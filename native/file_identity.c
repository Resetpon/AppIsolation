#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#include <windows.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <stdint.h>
#include "file_identity.h"

#define AI_SHA256_BYTES 32u
#define AI_HASH_READ_CHUNK 65536u
#define AI_MAX_HASH_OBJECT_BYTES (1024u * 1024u)
#define AI_NTSTATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000Du)
#define AI_NTSTATUS_NO_MEMORY ((NTSTATUS)0xC0000017u)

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
        (GUID *)&WINTRUST_ACTION_GENERIC_VERIFY_V2, trust_data);
}

uint32_t ai_file_inspect(
    const uint16_t *path, size_t path_length,
    uint16_t *sha256_hex, size_t sha256_capacity,
    uint64_t *file_size, uint32_t *signature_status,
    uint32_t *signature_error, uint32_t *win32_error,
    uint32_t *crypto_error
) {
    if (path == NULL || path_length == 0u || path_length >= AI_FILE_PATH_UNITS
        || sha256_hex == NULL || sha256_capacity < AI_FILE_SHA256_HEX_UNITS
        || file_size == NULL || signature_status == NULL || signature_error == NULL
        || win32_error == NULL || crypto_error == NULL) {
        return AI_FILE_INSPECT_INVALID_ARGUMENT;
    }

    *file_size = 0u;
    *signature_status = AI_SIGNATURE_NOT_CHECKED;
    *signature_error = 0u;
    *win32_error = ERROR_SUCCESS;
    *crypto_error = 0u;
    sha256_hex[0] = 0u;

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
        (GUID *)&WINTRUST_ACTION_GENERIC_VERIFY_V2,
        &trust_data
    );
    *signature_error = (uint32_t)trust_result;
    if (trust_result == ERROR_SUCCESS) *signature_status = AI_SIGNATURE_TRUSTED;
    else if ((uint32_t)trust_result == (uint32_t)TRUST_E_NOSIGNATURE) *signature_status = AI_SIGNATURE_UNSIGNED;
    else *signature_status = AI_SIGNATURE_NOT_TRUSTED;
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

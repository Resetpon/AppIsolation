#ifndef APPI_TEST_WINTRUST_H
#define APPI_TEST_WINTRUST_H
#include "windows.h"
typedef struct _GUID { uint32_t Data1; uint16_t Data2; uint16_t Data3; uint8_t Data4[8]; } GUID;
typedef struct _WINTRUST_FILE_INFO { DWORD cbStruct; LPCWSTR pcwszFilePath; HANDLE hFile; GUID *pgKnownSubject; } WINTRUST_FILE_INFO;
typedef struct _WINTRUST_DATA {
    DWORD cbStruct; void *pPolicyCallbackData; void *pSIPClientData;
    DWORD dwUIChoice; DWORD fdwRevocationChecks; DWORD dwUnionChoice;
    WINTRUST_FILE_INFO *pFile; DWORD dwStateAction; HANDLE hWVTStateData;
    WCHAR *pwszURLReference; DWORD dwProvFlags; DWORD dwUIContext;
} WINTRUST_DATA;
#define WTD_UI_NONE 2u
#define WTD_REVOKE_NONE 0u
#define WTD_CHOICE_FILE 1u
#define WTD_STATEACTION_VERIFY 1u
#define WTD_STATEACTION_CLOSE 2u
#define WTD_REVOCATION_CHECK_NONE 0x00000010u
#define WTD_CACHE_ONLY_URL_RETRIEVAL 0x00001000u
#define TRUST_E_NOSIGNATURE ((LONG)0x800B0100u)

typedef struct _CERT_CONTEXT CERT_CONTEXT;
typedef const CERT_CONTEXT *PCCERT_CONTEXT;
typedef struct _CRYPT_PROVIDER_CERT {
    DWORD cbStruct;
    PCCERT_CONTEXT pCert;
} CRYPT_PROVIDER_CERT;
typedef struct _CRYPT_PROVIDER_SGNR {
    DWORD cbStruct;
    FILETIME sftVerifyAsOf;
    DWORD csCertChain;
    CRYPT_PROVIDER_CERT *pasCertChain;
    DWORD dwSignerType;
    void *psSigner;
    DWORD dwError;
    DWORD csCounterSigners;
    struct _CRYPT_PROVIDER_SGNR *pasCounterSigners;
    void *pChainContext;
} CRYPT_PROVIDER_SGNR;
typedef struct _CRYPT_PROVIDER_DATA {
    DWORD cbStruct;
    WINTRUST_DATA *pWintrustData;
    DWORD csSigners;
    CRYPT_PROVIDER_SGNR *pasSigners;
} CRYPT_PROVIDER_DATA;
#define SGNR_TYPE_TIMESTAMP 0x00000010u

/* Mirrors the GUID initializer macro from the Windows SDK softpub.h. */
#define WINTRUST_ACTION_GENERIC_VERIFY_V2 \
    { 0x00aac56bu, 0xcd44u, 0x11d0u, { 0x8cu, 0xc2u, 0x00u, 0xc0u, 0x4fu, 0xc2u, 0x95u, 0xeeu } }
LONG WinVerifyTrust(HWND,GUID*,void*);
#endif
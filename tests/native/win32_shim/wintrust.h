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
extern const GUID WINTRUST_ACTION_GENERIC_VERIFY_V2;
LONG WinVerifyTrust(HWND,GUID*,void*);
#endif
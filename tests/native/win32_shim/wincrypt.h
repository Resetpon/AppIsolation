#ifndef APPI_TEST_WINCRYPT_H
#define APPI_TEST_WINCRYPT_H
#include "wintrust.h"
struct _CERT_CONTEXT { DWORD cbSize; };
#define CERT_NAME_SIMPLE_DISPLAY_TYPE 4u
#define CERT_NAME_ISSUER_FLAG 0x1u
#define CERT_SHA256_HASH_PROP_ID 107u
DWORD CertGetNameStringW(PCCERT_CONTEXT cert, DWORD type, DWORD flags, void *type_parameter, LPWSTR output, DWORD output_chars);
BOOL CertGetCertificateContextProperty(PCCERT_CONTEXT cert, DWORD property_id, void *data, DWORD *data_bytes);
#endif
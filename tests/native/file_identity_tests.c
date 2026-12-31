#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "windows.h"
#include "bcrypt.h"
#include "wintrust.h"
#include "wincrypt.h"
#include "file_identity.h"

static const GUID g_action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
static unsigned char g_data[140000];
static size_t g_size, g_content_size, g_offset, g_hashed;
static unsigned g_reads, g_closes, g_allocs, g_frees, g_crypto_closes, g_hash_destroys, g_seek_calls;
static unsigned g_trust_verifies, g_trust_closes;
static int g_open_fail, g_size_fail, g_read_fail, g_seek_fail, g_crypto_open_fail, g_crypto_property_fail, g_crypto_create_fail, g_crypto_data_fail, g_crypto_finish_fail;
static LONG g_trust_result;
static DWORD g_error;
static CERT_CONTEXT g_cert;
static CRYPT_PROVIDER_CERT g_provider_cert;
static CRYPT_PROVIDER_SGNR g_timestamp_signer;
static CRYPT_PROVIDER_SGNR g_main_signer;
static CRYPT_PROVIDER_DATA g_provider_data;
static int g_library_fail, g_helper_missing, g_name_fail, g_property_fail, g_system_time_fail;
static unsigned g_library_loads, g_library_frees, g_provider_queries;

static HANDLE file_handle(void) { return (HANDLE)(uintptr_t)0x7777u; }
static HANDLE alg_handle(void) { return (HANDLE)(uintptr_t)0x8888u; }
static HANDLE hash_handle(void) { return (HANDLE)(uintptr_t)0x9999u; }
void SetLastError(DWORD e) { g_error=e; }
DWORD GetLastError(void) { return g_error; }
HANDLE GetProcessHeap(void) { return (HANDLE)(uintptr_t)0x1111u; }
void *HeapAlloc(HANDLE h,DWORD f,size_t n) { assert(h==GetProcessHeap()&&f==HEAP_ZERO_MEMORY);++g_allocs;return calloc(1,n); }
BOOL HeapFree(HANDLE h,DWORD f,void *p) { assert(h==GetProcessHeap()&&f==0u);++g_frees;free(p);return TRUE; }
HANDLE CreateFileW(LPCWSTR p,DWORD a,DWORD s,void *sec,DWORD d,DWORD fl,HANDLE t) {
    assert(p&&p[0]=='C'&&a==GENERIC_READ&&s==(FILE_SHARE_READ|FILE_SHARE_DELETE));
    assert(!sec&&d==OPEN_EXISTING&&fl==FILE_FLAG_SEQUENTIAL_SCAN&&!t);
    if(g_open_fail){SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}
    g_offset=0u;g_reads=0u;return file_handle();
}
BOOL GetFileSizeEx(HANDLE h,LARGE_INTEGER *s) {
    assert(h==file_handle()&&s);
    if(g_size_fail){SetLastError(ERROR_INVALID_DATA);return FALSE;}
    s->QuadPart=(int64_t)g_size;return TRUE;
}
BOOL ReadFile(HANDLE h,void *b,DWORD n,DWORD *got,void *ov) {
    assert(h==file_handle()&&b&&got&&!ov);++g_reads;
    if(g_read_fail&&g_offset>=5u){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    size_t take=g_content_size-g_offset;if(take>n)take=n;if(g_read_fail&&take>5u-g_offset)take=5u-g_offset;
    if(take>0u)memcpy(b,g_data+g_offset,take);
    g_offset+=take;*got=(DWORD)take;return TRUE;
}
BOOL SetFilePointerEx(HANDLE h,LARGE_INTEGER distance,LARGE_INTEGER *position,DWORD method) {
    assert(h==file_handle()&&distance.QuadPart==0&&method==FILE_BEGIN);
    ++g_seek_calls;
    if(g_seek_fail){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    g_offset=0u;if(position)position->QuadPart=0;return TRUE;
}
BOOL CloseHandle(HANDLE h) { assert(h==file_handle());++g_closes;return TRUE; }

static HMODULE wintrust_module(void) { return (HMODULE)(uintptr_t)0x4444u; }
static HANDLE wintrust_state(void) { return (HANDLE)(uintptr_t)0x5555u; }

static CRYPT_PROVIDER_DATA *WINAPI mock_get_provider_data(HANDLE state) {
    assert(state == wintrust_state());
    ++g_provider_queries;
    return &g_provider_data;
}
static CRYPT_PROVIDER_SGNR *WINAPI mock_get_provider_signer(
    CRYPT_PROVIDER_DATA *data, DWORD signer_index, BOOL countersigner, DWORD countersigner_index
) {
    assert(data == &g_provider_data && signer_index == 0u && countersigner == FALSE && countersigner_index == 0u);
    return &g_main_signer;
}
static CRYPT_PROVIDER_CERT *WINAPI mock_get_provider_cert(CRYPT_PROVIDER_SGNR *signer, DWORD cert_index) {
    assert(signer == &g_main_signer && cert_index == 0u);
    return &g_provider_cert;
}
HMODULE LoadLibraryW(const WCHAR *name) {
    assert(name && name[0] == 'w');
    ++g_library_loads;
    return g_library_fail ? NULL : wintrust_module();
}
FARPROC GetProcAddress(HMODULE module, LPCSTR name) {
    assert(module == wintrust_module() && name);
    if (g_helper_missing) return NULL;
    if (strcmp(name, "WTHelperProvDataFromStateData") == 0) return (FARPROC)mock_get_provider_data;
    if (strcmp(name, "WTHelperGetProvSignerFromChain") == 0) return (FARPROC)mock_get_provider_signer;
    if (strcmp(name, "WTHelperGetProvCertFromChain") == 0) return (FARPROC)mock_get_provider_cert;
    return NULL;
}
BOOL FreeLibrary(HMODULE module) {
    assert(module == wintrust_module());
    ++g_library_frees;
    return TRUE;
}
static DWORD copy_wide(const WCHAR *source, LPWSTR output, DWORD capacity) {
    size_t i = 0u;
    while (source[i] != 0u && i + 1u < capacity) {
        output[i] = source[i];
        ++i;
    }
    output[i] = 0u;
    return (DWORD)(i + 1u);
}
DWORD CertGetNameStringW(
    PCCERT_CONTEXT cert, DWORD type, DWORD flags, void *parameter, LPWSTR output, DWORD capacity
) {
    static const WCHAR subject[] = {'T','e','s','t',' ','P','u','b','l','i','s','h','e','r',0};
    static const WCHAR issuer[] = {'T','e','s','t',' ','I','s','s','u','e','r',0};
    assert(cert == &g_cert && type == CERT_NAME_SIMPLE_DISPLAY_TYPE && parameter == NULL);
    if (g_name_fail) return 0u;
    return copy_wide(flags == CERT_NAME_ISSUER_FLAG ? issuer : subject, output, capacity);
}
BOOL CertGetCertificateContextProperty(
    PCCERT_CONTEXT cert, DWORD property, void *data, DWORD *bytes
) {
    assert(cert == &g_cert && property == CERT_SHA256_HASH_PROP_ID && data && bytes);
    if (g_property_fail || *bytes < 32u) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    for (DWORD i = 0u; i < 32u; ++i) ((BYTE *)data)[i] = (BYTE)i;
    *bytes = 32u;
    return TRUE;
}
BOOL FileTimeToSystemTime(const FILETIME *file_time, SYSTEMTIME *system_time) {
    assert(file_time && system_time);
    assert(file_time->dwLowDateTime == 0x12345678u && file_time->dwHighDateTime == 0x23456789u);
    if (g_system_time_fail) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    memset(system_time, 0, sizeof(*system_time));
    system_time->wYear = 2026u;
    system_time->wMonth = 12u;
    system_time->wDay = 31u;
    system_time->wHour = 21u;
    system_time->wMinute = 5u;
    system_time->wSecond = 7u;
    return TRUE;
}

NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *a,LPCWSTR id,LPCWSTR impl,ULONG f) {
    assert(a&&id&&!impl&&!f);if(g_crypto_open_fail)return (NTSTATUS)0xC00000BBu;*a=alg_handle();return 0;
}
NTSTATUS BCryptGetProperty(BCRYPT_ALG_HANDLE a,LPCWSTR prop,PUCHAR out,ULONG cap,ULONG *got,ULONG flags) {
    assert(a==alg_handle()&&out&&got&&!flags);if(g_crypto_property_fail)return (NTSTATUS)0xC000000Du;
    ULONG n=prop==BCRYPT_OBJECT_LENGTH?64u:prop==BCRYPT_HASH_LENGTH?32u:0u;
    assert(n&&cap>=sizeof(n));memcpy(out,&n,sizeof(n));*got=sizeof(n);return 0;
}
NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE a,BCRYPT_HASH_HANDLE *h,PUCHAR obj,ULONG len,PUCHAR secret,ULONG slen,ULONG f) {
    assert(a==alg_handle()&&h&&obj&&len==64u&&!secret&&!slen&&!f);
    if (g_crypto_create_fail) {
        return (NTSTATUS)0xC000000Du;
    }
    *h = hash_handle();
    return 0;
}
NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h,PUCHAR b,ULONG n,ULONG f) {
    assert(h==hash_handle()&&b&&!f);if(g_crypto_data_fail)return (NTSTATUS)0xC000000Du;g_hashed+=n;return 0;
}
NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h,PUCHAR out,ULONG n,ULONG f) {
    assert(h==hash_handle()&&out&&n==32u&&!f);if(g_crypto_finish_fail)return (NTSTATUS)0xC000000Du;
    for (unsigned i = 0u; i < 32u; ++i) {
        out[i] = (UCHAR)i;
    }
    return 0;
}
NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h) { assert(h==hash_handle());++g_hash_destroys;return 0; }
NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE a,ULONG f) { assert(a==alg_handle()&&!f);++g_crypto_closes;return 0; }
LONG WinVerifyTrust(HWND w,GUID *action,void *opaque) {
    assert(w==(HWND)INVALID_HANDLE_VALUE&&action&&memcmp(action,&g_action,sizeof(GUID))==0);
    WINTRUST_DATA *d=opaque;assert(d);
    if(d->dwStateAction==WTD_STATEACTION_VERIFY){
        ++g_trust_verifies;assert(d->dwUIChoice==WTD_UI_NONE&&d->fdwRevocationChecks==WTD_REVOKE_NONE&&d->dwUnionChoice==WTD_CHOICE_FILE);
        assert(d->pFile&&d->pFile->hFile==file_handle());assert(d->dwProvFlags==(WTD_REVOCATION_CHECK_NONE|WTD_CACHE_ONLY_URL_RETRIEVAL));
        d->hWVTStateData = wintrust_state();
        return g_trust_result;
    }
    assert(d->dwStateAction==WTD_STATEACTION_CLOSE);++g_trust_closes;return 0;
}
static void reset(void) {
    memset(g_data,0x5a,sizeof(g_data));g_size=100u;g_content_size=100u;g_offset=g_hashed=0u;g_reads=g_closes=g_allocs=g_frees=g_crypto_closes=g_hash_destroys=g_seek_calls=0u;
    g_trust_verifies=g_trust_closes=0u;g_open_fail=g_size_fail=g_read_fail=g_seek_fail=g_crypto_open_fail=g_crypto_property_fail=g_crypto_create_fail=g_crypto_data_fail=g_crypto_finish_fail=0;
    g_trust_result=0;g_error=0u;
    g_library_fail=g_helper_missing=g_name_fail=g_property_fail=g_system_time_fail=0;
    g_library_loads=g_library_frees=g_provider_queries=0u;
    memset(&g_cert,0,sizeof(g_cert));
    memset(&g_provider_cert,0,sizeof(g_provider_cert));
    memset(&g_timestamp_signer,0,sizeof(g_timestamp_signer));
    memset(&g_main_signer,0,sizeof(g_main_signer));
    memset(&g_provider_data,0,sizeof(g_provider_data));
    g_provider_cert.pCert = &g_cert;
    g_timestamp_signer.dwSignerType = SGNR_TYPE_TIMESTAMP;
    g_timestamp_signer.sftVerifyAsOf.dwLowDateTime = 0x12345678u;
    g_timestamp_signer.sftVerifyAsOf.dwHighDateTime = 0x23456789u;
    g_main_signer.csCertChain = 1u;
    g_main_signer.pasCertChain = &g_provider_cert;
    g_main_signer.csCounterSigners = 1u;
    g_main_signer.pasCounterSigners = &g_timestamp_signer;
    g_provider_data.csSigners = 1u;
    g_provider_data.pasSigners = &g_main_signer;
}
static const uint16_t g_path[]={'C',':','\\','a','p','p','\\','x','.','e','x','e'};
static uint32_t inspect_full(
    uint16_t *hex,size_t cap,uint64_t *size,uint32_t *sig,uint32_t *sigerr,uint32_t *winerr,uint32_t *cryptoerr,
    uint16_t *subject,uint16_t *issuer,uint16_t *cert_sha,uint16_t *timestamp,
    uint32_t *metadata_status,uint32_t *metadata_error
) {
    return ai_file_inspect(g_path,sizeof(g_path)/sizeof(g_path[0]),hex,cap,size,sig,sigerr,winerr,cryptoerr,
        subject,AI_SIGNER_NAME_UNITS,issuer,AI_SIGNER_NAME_UNITS,cert_sha,AI_FILE_SHA256_HEX_UNITS,
        timestamp,AI_SIGNING_TIME_UTC_UNITS,metadata_status,metadata_error);
}
static uint32_t inspect(uint16_t *hex,size_t cap,uint64_t *size,uint32_t *sig,uint32_t *sigerr,uint32_t *winerr,uint32_t *cryptoerr) {
    uint16_t subject[AI_SIGNER_NAME_UNITS], issuer[AI_SIGNER_NAME_UNITS];
    uint16_t cert_sha[AI_FILE_SHA256_HEX_UNITS], timestamp[AI_SIGNING_TIME_UTC_UNITS];
    uint32_t metadata_status=0u, metadata_error=0u;
    return inspect_full(hex,cap,size,sig,sigerr,winerr,cryptoerr,subject,issuer,cert_sha,timestamp,&metadata_status,&metadata_error);
}
static void test_success_and_signature_states(void) {
    reset();uint16_t hex[65];uint64_t size;uint32_t sig,se,we,ce;
    assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK);
    assert(size==100u&&g_hashed==100u&&sig==AI_SIGNATURE_TRUSTED&&se==0u&&we==0u&&ce==0u);
    assert(hex[0]=='0'&&hex[1]=='0'&&hex[2]=='0'&&hex[3]=='1'&&hex[62]=='1'&&hex[63]=='f'&&hex[64]==0u);
    assert(g_trust_verifies==1u&&g_trust_closes==1u&&g_hash_destroys==1u&&g_crypto_closes==1u&&g_allocs==1u&&g_frees==1u&&g_closes==1u&&g_seek_calls==1u);
    reset();g_trust_result=TRUST_E_NOSIGNATURE;
    assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK&&sig==AI_SIGNATURE_UNSIGNED&&se==(uint32_t)TRUST_E_NOSIGNATURE);
    reset();g_trust_result=(LONG)0x800B0109u;
    assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK&&sig==AI_SIGNATURE_NOT_TRUSTED&&se==(uint32_t)g_trust_result);
}
static void test_failures_and_cleanup(void) {
    uint16_t hex[65];uint64_t size;uint32_t sig,se,we,ce;
    reset();g_open_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OPEN_FAILED&&we==ERROR_ACCESS_DENIED&&g_closes==0u);
    reset();g_size_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_SIZE_FAILED&&we==ERROR_INVALID_DATA&&g_closes==1u);
    reset();g_crypto_open_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_CRYPTO_INIT_FAILED&&ce!=0u&&g_closes==1u);
    reset();g_crypto_property_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_CRYPTO_INIT_FAILED&&g_crypto_closes==1u&&g_closes==1u);
    reset();g_crypto_create_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_CRYPTO_INIT_FAILED&&g_allocs==1u&&g_frees==1u&&g_closes==1u);
    reset();g_crypto_data_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_CRYPTO_FAILED&&g_hash_destroys==1u&&g_trust_verifies==0u&&g_closes==1u);
    reset();g_crypto_finish_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_CRYPTO_FAILED&&g_hash_destroys==1u&&g_trust_verifies==0u&&g_closes==1u);
    reset();g_read_fail=1;g_size=10000u;g_content_size=10000u;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_READ_FAILED&&we==ERROR_ACCESS_DENIED&&g_trust_verifies==0u&&g_closes==1u);
    reset();g_size=100u;g_content_size=99u;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_FILE_CHANGED&&we==ERROR_FILE_INVALID&&g_trust_verifies==0u&&hex[0]==0u);
    reset();g_size=100u;g_content_size=101u;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_FILE_CHANGED&&we==ERROR_FILE_INVALID&&g_trust_verifies==0u);
    reset();g_seek_fail=1;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK&&sig==AI_SIGNATURE_NOT_TRUSTED&&se==(uint32_t)HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED)&&g_trust_verifies==0u&&g_seek_calls==1u);
}
static int wide_equals(const uint16_t *value, const char *ascii) {
    size_t i=0u;
    while (ascii[i] != '\0') {
        if (value[i] != (uint16_t)(unsigned char)ascii[i]) return 0;
        ++i;
    }
    return value[i] == 0u;
}
static void test_signer_metadata(void) {
    reset();
    uint16_t hash[AI_FILE_SHA256_HEX_UNITS],subject[AI_SIGNER_NAME_UNITS],issuer[AI_SIGNER_NAME_UNITS];
    uint16_t cert_sha[AI_FILE_SHA256_HEX_UNITS],timestamp[AI_SIGNING_TIME_UTC_UNITS];
    uint64_t size=0u;uint32_t sig=0u,sigerr=0u,winerr=0u,cryptoerr=0u,metadata=0u,metadata_error=0u;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(sig==AI_SIGNATURE_TRUSTED&&metadata==AI_SIGNER_METADATA_AVAILABLE&&metadata_error==ERROR_SUCCESS);
    assert(wide_equals(subject,"Test Publisher"));
    assert(wide_equals(issuer,"Test Issuer"));
    assert(wide_equals(cert_sha,"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    assert(wide_equals(timestamp,"2026-12-31 21:05:07 UTC"));
    assert(g_library_loads==1u&&g_library_frees==1u&&g_provider_queries==1u);

    reset();g_main_signer.csCounterSigners=0u;g_main_signer.pasCounterSigners=NULL;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(metadata==AI_SIGNER_METADATA_AVAILABLE&&timestamp[0]==0u);

    reset();g_property_fail=1;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(sig==AI_SIGNATURE_TRUSTED&&metadata==AI_SIGNER_METADATA_PARTIAL&&cert_sha[0]==0u&&metadata_error==ERROR_INVALID_DATA);

    reset();g_system_time_fail=1;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(sig==AI_SIGNATURE_TRUSTED&&metadata==AI_SIGNER_METADATA_PARTIAL&&timestamp[0]==0u&&metadata_error==ERROR_INVALID_DATA);

    reset();g_helper_missing=1;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(sig==AI_SIGNATURE_TRUSTED&&metadata==AI_SIGNER_METADATA_PARTIAL&&metadata_error==ERROR_PROC_NOT_FOUND);

    reset();g_trust_result=TRUST_E_NOSIGNATURE;
    assert(inspect_full(hash,65,&size,&sig,&sigerr,&winerr,&cryptoerr,subject,issuer,cert_sha,timestamp,&metadata,&metadata_error)==AI_FILE_INSPECT_OK);
    assert(sig==AI_SIGNATURE_UNSIGNED&&metadata==AI_SIGNER_METADATA_NOT_AVAILABLE&&g_library_loads==0u);
}

static void test_large_empty_and_invalid(void) {
    reset();g_size=70000u;g_content_size=70000u;uint16_t hex[65];uint64_t size;uint32_t sig,se,we,ce;
    assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK&&size==70000u&&g_hashed==70000u&&g_reads==3u);
    reset();g_size=0u;g_content_size=0u;assert(inspect(hex,65,&size,&sig,&se,&we,&ce)==AI_FILE_INSPECT_OK&&size==0u&&g_hashed==0u&&sig==AI_SIGNATURE_TRUSTED);
    reset();
    uint16_t subject[AI_SIGNER_NAME_UNITS],issuer[AI_SIGNER_NAME_UNITS],cert_sha[AI_FILE_SHA256_HEX_UNITS],timestamp[AI_SIGNING_TIME_UTC_UNITS];
    uint32_t metadata_status=0u,metadata_error=0u;
    assert(inspect_full(hex,64,&size,&sig,&se,&we,&ce,subject,issuer,cert_sha,timestamp,&metadata_status,&metadata_error)==AI_FILE_INSPECT_INVALID_ARGUMENT);
    const uint16_t bad[]={'C',':',0,'x'};
    assert(ai_file_inspect(bad,4,hex,65,&size,&sig,&se,&we,&ce,
        subject,AI_SIGNER_NAME_UNITS,issuer,AI_SIGNER_NAME_UNITS,cert_sha,AI_FILE_SHA256_HEX_UNITS,
        timestamp,AI_SIGNING_TIME_UTC_UNITS,&metadata_status,&metadata_error)==AI_FILE_INSPECT_INVALID_ARGUMENT);
}
int main(void) {
    test_success_and_signature_states();test_failures_and_cleanup();test_signer_metadata();test_large_empty_and_invalid();
    puts("file_identity: all tests passed");return 0;
}

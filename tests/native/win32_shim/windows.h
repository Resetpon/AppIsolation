#ifndef APPI_TEST_WINDOWS_H
#define APPI_TEST_WINDOWS_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef uintptr_t ULONG_PTR;
typedef uint16_t WCHAR;
typedef WCHAR *LPWSTR;
typedef const WCHAR *LPCWCH;
typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME;
#define NO_ERROR 0u
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260u
#define HEAP_ZERO_MEMORY 0x00000008u
#define ERROR_INVALID_DATA 13u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_INSUFFICIENT_BUFFER 122u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_NO_MORE_FILES 18u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_SUCCESS 0u
#define PROCESS_QUERY_LIMITED_INFORMATION 0x00001000u
#define CSTR_LESS_THAN 1
#define CSTR_EQUAL 2
#define CSTR_GREATER_THAN 3
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define ZeroMemory(Destination,Length) memset((Destination),0,(Length))
#define AF_INET 2u
void SetLastError(DWORD error);
DWORD GetLastError(void);
HANDLE GetProcessHeap(void);
void *HeapAlloc(HANDLE heap,DWORD flags,size_t bytes);
BOOL HeapFree(HANDLE heap,DWORD flags,void *memory);
HANDLE OpenProcess(DWORD desired_access,BOOL inherit_handle,DWORD process_id);
BOOL QueryFullProcessImageNameW(HANDLE process,DWORD flags,LPWSTR image_name,DWORD *size);
BOOL GetProcessTimes(HANDLE process,FILETIME *creation,FILETIME *exit_time,FILETIME *kernel,FILETIME *user);
int CompareStringOrdinal(LPCWCH first,int first_len,LPCWCH second,int second_len,BOOL ignore_case);
#endif

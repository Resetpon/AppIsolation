#ifndef APPI_TEST_WINDOWS_H
#define APPI_TEST_WINDOWS_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define WINAPI
/* Avoid collision with MinGW's imported kernel32 Get/SetLastError symbols. */
#define GetLastError ai_test_GetLastError
#define SetLastError ai_test_SetLastError
typedef unsigned char BYTE;
typedef uint16_t WORD;
typedef void *HANDLE;
typedef void *HMODULE;
typedef const char *LPCSTR;
typedef void (*FARPROC)(void);
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef uintptr_t ULONG_PTR;
typedef uint16_t WCHAR;
typedef WCHAR *LPWSTR;
typedef const WCHAR *LPCWCH;
typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME;
typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME;
#define NO_ERROR 0u
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260u
#define HEAP_ZERO_MEMORY 0x00000008u
#define ERROR_INVALID_DATA 13u
#define ERROR_NOT_ENOUGH_MEMORY 8u
#define ERROR_ARITHMETIC_OVERFLOW 534u
#define ERROR_FILE_INVALID 1006u
#define ERROR_ARITHMETIC_OVERFLOW 534u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_PROC_NOT_FOUND 127u
#define ERROR_INSUFFICIENT_BUFFER 122u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_NO_MORE_FILES 18u
#define ERROR_SUCCESS 0u
#define PROCESS_QUERY_LIMITED_INFORMATION 0x00001000u
#define CSTR_LESS_THAN 1
#define CSTR_EQUAL 2
#define CSTR_GREATER_THAN 3
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define ZeroMemory(Destination,Length) memset((Destination),0,(Length))
#define AF_INET 2u
#define SECURITY_MAX_SID_SIZE 68u
typedef void *PSID;
typedef BOOL *PBOOL;
typedef uint32_t WELL_KNOWN_SID_TYPE;
#define WinLocalSystemSid 22u
#define WinLocalServiceSid 23u
#define WinNetworkServiceSid 24u
#define WinBuiltinAdministratorsSid 26u
#define WinBuiltinPerfLoggingUsersSid 58u
BOOL CreateWellKnownSid(WELL_KNOWN_SID_TYPE sid_type, PSID domain_sid, PSID sid, DWORD *sid_size);
BOOL CheckTokenMembership(HANDLE token, PSID sid, PBOOL is_member);
void SetLastError(DWORD error);
DWORD GetLastError(void);
HMODULE LoadLibraryW(const WCHAR *name);
FARPROC GetProcAddress(HMODULE module, LPCSTR name);
BOOL FreeLibrary(HMODULE module);
BOOL FileTimeToSystemTime(const FILETIME *file_time, SYSTEMTIME *system_time);
void GetSystemTimeAsFileTime(FILETIME *file_time);
BOOL QueryPerformanceCounter(LARGE_INTEGER *counter);
HANDLE GetProcessHeap(void);
void *HeapAlloc(HANDLE heap,DWORD flags,size_t bytes);
BOOL HeapFree(HANDLE heap,DWORD flags,void *memory);
HANDLE OpenProcess(DWORD desired_access,BOOL inherit_handle,DWORD process_id);
BOOL QueryFullProcessImageNameW(HANDLE process,DWORD flags,LPWSTR image_name,DWORD *size);
BOOL GetProcessTimes(HANDLE process,FILETIME *creation,FILETIME *exit_time,FILETIME *kernel,FILETIME *user);
int CompareStringOrdinal(LPCWCH first,int first_len,LPCWCH second,int second_len,BOOL ignore_case);
typedef const WCHAR *LPCWSTR;
typedef void *HWND;
typedef struct _LARGE_INTEGER { int64_t QuadPart; } LARGE_INTEGER;
#define GENERIC_READ 0x80000000u
#define FILE_SHARE_READ 0x00000001u
#define FILE_SHARE_DELETE 0x00000004u
#define OPEN_EXISTING 3u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_BEGIN 0u
#define HRESULT_FROM_WIN32(x) ((int32_t)(0x80070000u | ((uint32_t)(x) & 0xFFFFu)))
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, void *security, DWORD creation, DWORD flags, HANDLE template_file);
BOOL GetFileSizeEx(HANDLE file, LARGE_INTEGER *size);
BOOL SetFilePointerEx(HANDLE file, LARGE_INTEGER distance, LARGE_INTEGER *new_position, DWORD move_method);
BOOL ReadFile(HANDLE file, void *buffer, DWORD bytes_to_read, DWORD *bytes_read, void *overlapped);
BOOL CloseHandle(HANDLE handle);
#endif

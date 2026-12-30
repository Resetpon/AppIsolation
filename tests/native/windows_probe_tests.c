#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "windows.h"
#include "tlhelp32.h"
#include "iphlpapi.h"
#include "process_inventory.h"

uint32_t ai_process_count(void);
uint32_t ai_established_tcp_count(void);

enum {
    TEST_OK=0, TEST_SNAPSHOT_FAIL=1, TEST_PROCESS_FIRST_FAIL=2,
    TEST_TCP_QUERY_FAIL=3, TEST_TCP_SECOND_QUERY_FAIL=4, TEST_PROCESS_NEXT_FAIL=5
};
typedef struct test_process {
    DWORD pid,parent_pid,threads;
    LONG priority;
    WCHAR name[MAX_PATH];
} test_process;

static int g_mode;
static unsigned g_processes,g_process_cursor,g_close_count,g_heap_alloc_count,g_heap_free_count;
static int g_heap_alloc_fail;
static test_process g_test_processes[16];
static unsigned g_tcp_states[16],g_tcp_entries,g_tcp_call_count;
static DWORD g_last_error;

static int g_inspect_open_fail,g_inspect_path_fail,g_inspect_times_fail;
static DWORD g_inspect_pid,g_inspect_creation_low,g_inspect_creation_high;
static WCHAR g_inspect_path[256];
static DWORD g_inspect_path_len;

static HANDLE test_handle(void){return(HANDLE)(uintptr_t)0x1234u;}

static void fill_entry(PROCESSENTRY32W *e,unsigned i){
    assert(i<g_processes&&e->dwSize==sizeof(*e));
    e->th32ProcessID=g_test_processes[i].pid;
    e->th32ParentProcessID=g_test_processes[i].parent_pid;
    e->cntThreads=g_test_processes[i].threads;
    e->pcPriClassBase=g_test_processes[i].priority;
    memcpy(e->szExeFile,g_test_processes[i].name,sizeof(e->szExeFile));
}
static void set_process(unsigned i,DWORD pid,DWORD parent,DWORD threads,LONG priority,const char *name){
    assert(i<16u&&name);
    test_process *p=&g_test_processes[i];
    memset(p,0,sizeof(*p));
    p->pid=pid;p->parent_pid=parent;p->threads=threads;p->priority=priority;
    size_t j=0;
    while(name[j]&&j+1u<MAX_PATH){p->name[j]=(WCHAR)(unsigned char)name[j];++j;}
}
static void set_inspect_path(const char *text){
    memset(g_inspect_path,0,sizeof(g_inspect_path));
    size_t i=0;
    while(text[i]&&i+1u<256u){g_inspect_path[i]=(WCHAR)(unsigned char)text[i];++i;}
    g_inspect_path_len=(DWORD)i;
}

HANDLE GetProcessHeap(void){return(HANDLE)(uintptr_t)0x4321u;}
void SetLastError(DWORD e){g_last_error=e;}
DWORD GetLastError(void){return g_last_error;}
void *HeapAlloc(HANDLE h,DWORD f,size_t n){
    (void)h;++g_heap_alloc_count;
    if(g_heap_alloc_fail)return NULL;
    return(f&HEAP_ZERO_MEMORY)?calloc(1u,n):malloc(n);
}
BOOL HeapFree(HANDLE h,DWORD f,void *p){(void)h;(void)f;++g_heap_free_count;free(p);return TRUE;}

HANDLE CreateToolhelp32Snapshot(DWORD f,DWORD p){
    (void)p;assert(f==TH32CS_SNAPPROCESS);
    if(g_mode==TEST_SNAPSHOT_FAIL){SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}
    g_process_cursor=0;return test_handle();
}
BOOL Process32FirstW(HANDLE h,PROCESSENTRY32W *e){
    assert(h==test_handle()&&e);
    if(g_mode==TEST_PROCESS_FIRST_FAIL){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    if(!g_processes){SetLastError(ERROR_NO_MORE_FILES);return FALSE;}
    fill_entry(e,0);g_process_cursor=1;return TRUE;
}
BOOL Process32NextW(HANDLE h,PROCESSENTRY32W *e){
    assert(h==test_handle()&&e);
    if(g_mode==TEST_PROCESS_NEXT_FAIL){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    if(g_process_cursor>=g_processes){SetLastError(ERROR_NO_MORE_FILES);return FALSE;}
    fill_entry(e,g_process_cursor++);return TRUE;
}
BOOL CloseHandle(HANDLE h){assert(h==test_handle());++g_close_count;return TRUE;}

HANDLE OpenProcess(DWORD access,BOOL inherit,DWORD pid){
    assert(access==PROCESS_QUERY_LIMITED_INFORMATION&&inherit==FALSE);
    if(g_inspect_open_fail||pid!=g_inspect_pid){
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    return test_handle();
}
BOOL QueryFullProcessImageNameW(HANDLE h,DWORD flags,LPWSTR out,DWORD *size){
    assert(h==test_handle()&&flags==0u&&out&&size);
    if(g_inspect_path_fail){SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}
    if(*size<=g_inspect_path_len){*size=g_inspect_path_len+1u;SetLastError(ERROR_INSUFFICIENT_BUFFER);return FALSE;}
    for(DWORD i=0;i<g_inspect_path_len;++i)out[i]=g_inspect_path[i];
    out[g_inspect_path_len]=0u;*size=g_inspect_path_len;return TRUE;
}
BOOL GetProcessTimes(HANDLE h,FILETIME *creation,FILETIME *exit_t,FILETIME *kernel,FILETIME *user){
    assert(h==test_handle()&&creation&&exit_t&&kernel&&user);
    if(g_inspect_times_fail){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
    creation->dwLowDateTime=g_inspect_creation_low;
    creation->dwHighDateTime=g_inspect_creation_high;
    memset(exit_t,0,sizeof(*exit_t));memset(kernel,0,sizeof(*kernel));memset(user,0,sizeof(*user));
    return TRUE;
}
static WCHAR fold_ascii(WCHAR c){return(c>='A'&&c<='Z')?(WCHAR)(c+('a'-'A')):c;}
int CompareStringOrdinal(LPCWCH a,int an,LPCWCH b,int bn,BOOL ignore){
    if(!a||!b||an<0||bn<0){SetLastError(ERROR_INVALID_PARAMETER);return 0;}
    int n=an<bn?an:bn;
    for(int i=0;i<n;++i){
        WCHAR x=ignore?fold_ascii(a[i]):a[i],y=ignore?fold_ascii(b[i]):b[i];
        if(x<y)return CSTR_LESS_THAN;
        if(x>y)return CSTR_GREATER_THAN;
    }
    return an==bn?CSTR_EQUAL:(an<bn?CSTR_LESS_THAN:CSTR_GREATER_THAN);
}
DWORD GetExtendedTcpTable(void *t,DWORD *s,BOOL o,DWORD a,DWORD c,DWORD r){
    (void)o;(void)r;++g_tcp_call_count;assert(s&&a==AF_INET&&c==TCP_TABLE_OWNER_PID_ALL);
    if(g_mode==TEST_TCP_QUERY_FAIL)return 87u;
    if(!g_tcp_entries&&!t){*s=0;return NO_ERROR;}
    if(!t||*s<sizeof(DWORD)+(size_t)g_tcp_entries*sizeof(MIB_TCPROW_OWNER_PID)){
        *s=(DWORD)(sizeof(DWORD)+(size_t)g_tcp_entries*sizeof(MIB_TCPROW_OWNER_PID));
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if(g_mode==TEST_TCP_SECOND_QUERY_FAIL)return 87u;
    MIB_TCPTABLE_OWNER_PID *out=t;out->dwNumEntries=g_tcp_entries;
    for(unsigned i=0;i<g_tcp_entries;++i){memset(&out->table[i],0,sizeof(out->table[i]));out->table[i].dwState=g_tcp_states[i];}
    return 0u;
}
static void reset(void){
    g_mode=TEST_OK;
    g_processes=g_process_cursor=g_close_count=g_heap_alloc_count=g_heap_free_count=0;
    g_heap_alloc_fail=0;
    memset(g_test_processes,0,sizeof(g_test_processes));
    memset(g_tcp_states,0,sizeof(g_tcp_states));
    g_tcp_entries=g_tcp_call_count=0;g_last_error=ERROR_SUCCESS;
    g_inspect_open_fail=g_inspect_path_fail=g_inspect_times_fail=0;
    g_inspect_pid=4242u;g_inspect_creation_low=0x55667788u;g_inspect_creation_high=0x11223344u;
    memset(g_inspect_path,0,sizeof(g_inspect_path));g_inspect_path_len=0;
}
static void test_process_snapshot(void){
    reset();g_processes=3;
    set_process(0,4,0,100,8,"System");set_process(1,4242,4,6,10,"example.exe");set_process(2,9000,4242,2,8,"worker.exe");
    g_test_processes[1].name[0]=0x0416u;
    ai_process_record rows[2];memset(rows,0xA5,sizeof(rows));
    assert(ai_process_snapshot(rows,2)==3&&g_close_count==1);
    assert(rows[0].pid==4&&rows[0].parent_pid==0&&rows[0].thread_count==100&&rows[0].base_priority==8);
    assert(rows[0].image_name[0]=='S'&&rows[0].image_name[6]==0);
    assert(rows[1].pid==4242&&rows[1].parent_pid==4&&rows[1].thread_count==6&&rows[1].base_priority==10);
    assert(rows[1].image_name[0]==0x0416u&&rows[1].image_name[1]=='x'&&rows[1].image_name[259]==0);
    reset();g_processes=3;for(unsigned i=0;i<3;++i)set_process(i,200+i,4,1,8,"x.exe");
    assert(ai_process_snapshot(NULL,0)==3&&g_close_count==1);
    reset();assert(ai_process_snapshot(NULL,1)==UINT32_MAX&&g_close_count==0);
    reset();assert(ai_process_count()==0&&g_close_count==1);
    reset();g_mode=TEST_SNAPSHOT_FAIL;assert(ai_process_snapshot(NULL,0)==UINT32_MAX);
    reset();g_mode=TEST_PROCESS_FIRST_FAIL;assert(ai_process_snapshot(NULL,0)==UINT32_MAX&&g_close_count==1);
    reset();g_processes=2;set_process(0,1,0,1,8,"x");set_process(1,2,1,1,8,"y");
    g_mode=TEST_PROCESS_NEXT_FAIL;ai_process_record row;
    assert(ai_process_snapshot(&row,1)==UINT32_MAX&&g_close_count==1);
}
static void test_process_inspect(void){
    reset();set_inspect_path("C:\\Program Files\\Example\\example.EXE");
    const uint16_t expected[]={'e','x','a','m','p','l','e','.','e','x','e'};
    uint16_t path[128];memset(path,0xA5,sizeof(path));
    uint64_t created=0u;DWORD error=999u;
    uint32_t status=ai_process_inspect(4242u,expected,sizeof(expected)/sizeof(expected[0]),path,128u,&created,&error);
    assert(status==AI_INSPECT_OK&&error==ERROR_SUCCESS&&g_close_count==1);
    assert(created==(((uint64_t)0x11223344u<<32u)|0x55667788u));
    assert(path[g_inspect_path_len]==0u&&path[0]=='C'&&path[1]==':');

    reset();set_inspect_path("C:\\app\\example.exe");g_inspect_open_fail=1;
    status=ai_process_inspect(4242u,expected,11u,path,128u,&created,&error);
    assert(status==AI_INSPECT_OPEN_FAILED&&error==ERROR_ACCESS_DENIED&&g_close_count==0);

    reset();set_inspect_path("C:\\app\\example.exe");g_inspect_path_fail=1;
    status=ai_process_inspect(4242u,expected,11u,path,128u,&created,&error);
    assert(status==AI_INSPECT_PATH_FAILED&&error==ERROR_INVALID_PARAMETER&&g_close_count==1&&path[0]==0u);

    reset();set_inspect_path("C:\\app\\example.exe");
    status=ai_process_inspect(4242u,expected,11u,path,8u,&created,&error);
    assert(status==AI_INSPECT_PATH_TOO_LONG&&error==ERROR_INSUFFICIENT_BUFFER&&g_close_count==1&&path[0]==0u);

    reset();set_inspect_path("C:\\app\\example.exe");g_inspect_times_fail=1;
    status=ai_process_inspect(4242u,expected,11u,path,128u,&created,&error);
    assert(status==AI_INSPECT_TIMES_FAILED&&error==ERROR_ACCESS_DENIED&&g_close_count==1&&path[0]==0u);

    reset();set_inspect_path("C:\\app\\other.exe");
    status=ai_process_inspect(4242u,expected,11u,path,128u,&created,&error);
    assert(status==AI_INSPECT_IMAGE_MISMATCH&&g_close_count==1&&path[0]==0u&&created==0u);

    reset();assert(ai_process_inspect(0u,expected,11u,path,128u,&created,&error)==AI_INSPECT_INVALID_ARGUMENT);
    assert(ai_process_inspect(4242u,NULL,11u,path,128u,&created,&error)==AI_INSPECT_INVALID_ARGUMENT);
    assert(ai_process_inspect(4242u,expected,11u,NULL,128u,&created,&error)==AI_INSPECT_INVALID_ARGUMENT);
}
static void test_tcp(void){
    reset();assert(ai_established_tcp_count()==0&&g_tcp_call_count==1&&g_heap_alloc_count==0);
    reset();g_tcp_entries=5;g_tcp_states[0]=5;g_tcp_states[1]=2;g_tcp_states[2]=5;g_tcp_states[3]=3;g_tcp_states[4]=5;
    assert(ai_established_tcp_count()==3&&g_heap_alloc_count==1&&g_heap_free_count==1);
    reset();g_mode=TEST_TCP_QUERY_FAIL;assert(ai_established_tcp_count()==UINT32_MAX&&g_heap_alloc_count==0);
    reset();g_tcp_entries=2;g_mode=TEST_TCP_SECOND_QUERY_FAIL;
    assert(ai_established_tcp_count()==UINT32_MAX&&g_heap_alloc_count==1&&g_heap_free_count==1);
    reset();g_tcp_entries=2;g_heap_alloc_fail=1;
    assert(ai_established_tcp_count()==UINT32_MAX&&g_heap_alloc_count==1&&g_heap_free_count==0);
}
int main(void){
    test_process_snapshot();
    test_process_inspect();
    test_tcp();
    puts("windows_probe: all tests passed");
    return 0;
}

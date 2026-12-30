#ifndef APPI_TEST_IPHLPAPI_H
#define APPI_TEST_IPHLPAPI_H

#include "windows.h"

#define TCP_TABLE_OWNER_PID_ALL 5u
#define MIB_TCP_STATE_ESTAB 5u

typedef struct _MIB_TCPROW_OWNER_PID {
    DWORD dwState;
    DWORD dwLocalAddr;
    DWORD dwLocalPort;
    DWORD dwRemoteAddr;
    DWORD dwRemotePort;
    DWORD dwOwningPid;
} MIB_TCPROW_OWNER_PID;

typedef struct _MIB_TCPTABLE_OWNER_PID {
    DWORD dwNumEntries;
    MIB_TCPROW_OWNER_PID table[1];
} MIB_TCPTABLE_OWNER_PID;
typedef MIB_TCPTABLE_OWNER_PID *PMIB_TCPTABLE_OWNER_PID;

DWORD GetExtendedTcpTable(
    void *table,
    DWORD *size,
    BOOL order,
    DWORD address_family,
    DWORD table_class,
    DWORD reserved
);

#endif

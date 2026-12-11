#ifndef __socklib_h__
#define __socklib_h__

#include "srtypes.h"
#include "rip_manager.h"

#ifndef INADDR_NONE
#define INADDR_NONE (-1)
#endif

error_code socklib_open(HSOCKET *socket_handle, char *host, int port);
void socklib_close(HSOCKET *socket_handle);
error_code socklib_read_header(RIP_MANAGER_INFO *rmi, HSOCKET *socket_handle, char *buffer,
                               int size);
error_code socklib_recvall(RIP_MANAGER_INFO *rmi, HSOCKET *socket_handle, char *buffer, int size,
                           int timeout, size_t *received);
error_code socklib_sendall(HSOCKET *socket_handle, char *buffer, int size, size_t *sent);

#endif //__socklib_h__

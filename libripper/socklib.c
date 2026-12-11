/* socklib.c
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <arpa/inet.h>

#include "srtypes.h"
#include "socklib.h"
#include "debug.h"

/****************************************************************************
 * Function definitions
 ****************************************************************************/
/*
 * open's a tcp connection to host at port, host can be a dns name or IP,
 * socket_handle gets assigned to the handle for the connection
 */
error_code socklib_open(HSOCKET *socket_handle, char *host, int port) {
    int rc;
    struct sockaddr_in address;
    struct hostent *hp;
    int len;

    if (!socket_handle || !host)
        return SR_ERROR_INVALID_PARAM;

    socket_handle->s = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_handle->s == -1) {
        debug_printf("socket() failed\n");
        return SR_ERROR_CANT_CREATE_SOCKET;
    }

    if ((address.sin_addr.s_addr = inet_addr(host)) == INADDR_NONE) {
        debug_printf("Calling gethostbyname\n");
        hp = gethostbyname(host);
        if (hp) {
            memcpy(&address.sin_addr, hp->h_addr_list[0], hp->h_length);
        } else {
            debug_printf("resolving hostname: %s failed\n", host);
            close(socket_handle->s);
            return SR_ERROR_CANT_RESOLVE_HOSTNAME;
        }
    }
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    len = sizeof(address);

    debug_printf("Calling connect\n");
    rc = connect(socket_handle->s, (struct sockaddr *)&address, len);
    debug_printf("Connect complete\n");
    if (rc == -1) {
        debug_printf("connect failed\n");
        close(socket_handle->s);
        return SR_ERROR_CONNECT_FAILED;
    }

    socket_handle->closed = false;
    return SR_SUCCESS;
}

void socklib_close(HSOCKET *socket_handle) {
    close(socket_handle->s);
    socket_handle->closed = true;
}

error_code socklib_read_header(int abort_fd, HSOCKET *socket_handle, char *buffer, int size) {
    int i;
    int ret;
    char *t;

    if (socket_handle->closed)
        return SR_ERROR_SOCKET_CLOSED;

    memset(buffer, 0, size);
    for (i = 0; i < size; i++) {
        size_t received;

        ret = socklib_recvall(abort_fd, socket_handle, &buffer[i], 1, 0, &received);
        if (ret != SR_SUCCESS) {
            return ret;
        }

        if (received == 0) {
            debug_printf("http header:\n%s\n", buffer);
            return SR_ERROR_NO_HTTP_HEADER;
        }

        if (socket_handle->closed)
            return SR_ERROR_SOCKET_CLOSED;

        t = buffer + (i > 3 ? i - 3 : i);

        if (strncmp(t, "\r\n\r\n", 4) == 0)
            break;
        /* Allegedly live365 used to do this */
        if (strncmp(t, "\n\0\r\n", 4) == 0)
            break;
    }

    if (i == size) {
        debug_printf("http header:\n%s\n", buffer);
        return SR_ERROR_NO_HTTP_HEADER;
    }

    buffer[i] = '\0';

    return SR_SUCCESS;
}

error_code socklib_recvall(int abort_fd, HSOCKET *socket_handle, char *buffer, int size,
                           uint32_t timeout_seconds, size_t *received) {
    int ret = 0, read = 0;
    int sock;
    int max_fd;
    fd_set fds;
    struct timeval tv;

    if (received)
        *received = 0;
    sock = socket_handle->s;
    max_fd = sock;
    if (abort_fd > max_fd)
        max_fd = abort_fd;
    while (size) {
        if (socket_handle->closed)
            return SR_ERROR_SOCKET_CLOSED;

        if (timeout_seconds > 0 || abort_fd >= 0) {
            FD_ZERO(&fds);
            FD_SET(sock, &fds);
            if (abort_fd >= 0)
                FD_SET(abort_fd, &fds);
            tv.tv_sec = timeout_seconds;
            tv.tv_usec = 0;
            ret = select(max_fd + 1, &fds, NULL, NULL, timeout_seconds > 0 ? &tv : NULL);
            if (ret == -1) {
                /* select() failed, e.g. the player was killed while ripping */
                return SR_ERROR_SELECT_FAILED;
            }
            if (ret == 0) {
                return SR_ERROR_TIMEOUT;
            }
        }

        if (abort_fd >= 0 && ret > 0 && FD_ISSET(abort_fd, &fds)) {
            debug_printf("socklib_recvall detected write to abort pipe.\n");
            return SR_ERROR_ABORT_PIPE_SIGNALLED;
        }

        ret = recv(socket_handle->s, &buffer[read], size, 0);
        debug_printf("RECV req %5d bytes, got %5d bytes\n", size, ret);

        if (ret == -1) {
            debug_printf("RECV failed, errno = %d\n", errno);
            debug_printf("Err = %s\n", strerror(errno));
            return SR_ERROR_RECV_FAILED;
        }

        /* Got zero bytes on blocking read.  For unix this is an
           orderly shutdown. */
        if (ret == 0) {
            debug_printf("recv received zero bytes!\n");
            break;
        }

        read += ret;
        size -= ret;
    }

    if (received)
        *received = (size_t)read;
    return SR_SUCCESS;
}

error_code socklib_sendall(HSOCKET *socket_handle, char *buffer, int size, size_t *sent_out) {
    int ret = 0, sent = 0;

    if (sent_out)
        *sent_out = 0;
    while (size) {
        if (socket_handle->closed)
            return SR_ERROR_SOCKET_CLOSED;

        ret = send(socket_handle->s, &buffer[sent], size, 0);
        if (ret == -1)
            return SR_ERROR_SEND_FAILED;

        if (ret == 0)
            break;

        sent += ret;
        size -= ret;
    }

    if (sent_out)
        *sent_out = (size_t)sent;
    return SR_SUCCESS;
}

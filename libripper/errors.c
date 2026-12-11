/* errors.c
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
#include "errors.h"

static const char *const m_error_str[SR_ERROR_COUNT] = {
    [SR_SUCCESS] = "SR_SUCCESS",
    [SR_ERROR_DECODE_FAILURE] = "SR_ERROR_DECODE_FAILURE",
    [SR_ERROR_INVALID_URL] = "SR_ERROR_INVALID_URL",
    [SR_ERROR_CONNECT_FAILED] = ("Could not connect to the stream. Try checking that the stream "
                                 "is up\nand that the URL is correct."),
    [SR_ERROR_CANT_RESOLVE_HOSTNAME] = "SR_ERROR_CANT_RESOLVE_HOSTNAME",
    [SR_ERROR_RECV_FAILED] = "SR_ERROR_RECV_FAILED",
    [SR_ERROR_SEND_FAILED] = "SR_ERROR_SEND_FAILED",
    [SR_ERROR_PARSE_FAILURE] = "SR_ERROR_PARSE_FAILURE",
    [SR_ERROR_NO_RESPONSE_HEADER] = "SR_ERROR_NO_RESPONSE_HEADER: Server is not a shoutcast stream",
    [SR_ERROR_NO_ICY_CODE] = "Server returned an unknown error code",
    [SR_ERROR_INVALID_PARAM] = "SR_ERROR_INVALID_PARAM",
    [SR_ERROR_NO_HTTP_HEADER] = "SR_ERROR_NO_HTTP_HEADER",
    [SR_ERROR_CANT_ALLOC_MEMORY] = "SR_ERROR_CANT_ALLOC_MEMORY",
    [SR_ERROR_BUFFER_EMPTY] = "SR_ERROR_BUFFER_EMPTY",
    [SR_ERROR_BUFFER_FULL] = "SR_ERROR_BUFFER_FULL",
    [SR_ERROR_INVALID_METADATA] = "SR_ERROR_INVALID_METADATA",
    [SR_ERROR_NO_TRACK_INFO] = "SR_ERROR_NO_TRACK_INFO",
    [SR_ERROR_HTTP_404_ERROR] = "HTTP:404 Not Found",
    [SR_ERROR_HTTP_401_ERROR] = "HTTP:401 Unauthorized",
    [SR_ERROR_HTTP_502_ERROR] = "HTTP:502 Bad Gateway",
    [SR_ERROR_CANT_CREATE_FILE] = "SR_ERROR_CANT_CREATE_FILE",
    [SR_ERROR_CANT_WRITE_TO_FILE] = "SR_ERROR_CANT_WRITE_TO_FILE",
    [SR_ERROR_CANT_CREATE_DIR] = "SR_ERROR_CANT_CREATE_DIR",
    [SR_ERROR_HTTP_400_ERROR] = "HTTP:400 Bad Request ",
    [SR_ERROR_INVALID_DIRECTORY] = "SR_ERROR_INVALID_DIRECTORY",
    [SR_ERROR_FAILED_TO_MOVE_FILE] = "SR_ERROR_FAILED_TO_MOVE_FILE",
    [SR_ERROR_CANT_DECODE_MP3] = "SR_ERROR_CANT_DECODE_MP3",
    [SR_ERROR_SOCKET_CLOSED] = "SR_ERROR_SOCKET_CLOSED",
    [SR_ERROR_HTTP_407_ERROR] = "HTTP:407 - Proxy Authentication Required",
    [SR_ERROR_HTTP_403_ERROR] = "HTTP:403 - Access Forbidden (try changing the UserAgent)",
    [SR_ERROR_DIR_PATH_TOO_LONG] = "The output directory length is too long",
    [SR_ERROR_PROGRAM_ERROR] = "SR_ERROR_PROGRAM_ERROR",
    [SR_ERROR_TIMEOUT] = "SR_ERROR_TIMEOUT",
    [SR_ERROR_SELECT_FAILED] = "SR_ERROR_SELECT_FAILED",
    [SR_ERROR_REQUIRED_WINDOW_EMPTY] = "SR_ERROR_RESERVED_WINDOW_EMPTY",
    [SR_ERROR_CANT_PARSE_PLS] = "SR_ERROR_CANT_PARSE_PLS",
    [SR_ERROR_CANT_PARSE_M3U] = "SR_ERROR_CANT_PARSE_M3U",
    [SR_ERROR_CANT_CREATE_SOCKET] = "SR_ERROR_CANT_CREATE_SOCKET",
    [SR_ERROR_CREATE_PIPE_FAILED] = "SR_ERROR_CREATE_PIPE_FAILED",
    [SR_ERROR_ABORT_PIPE_SIGNALLED] = "SR_ERROR_ABORT_PIPE_SIGNALLED"};

const char *errors_get_string(error_code code) {
    const char *message = NULL;

    if (code >= 0 && code < SR_ERROR_COUNT)
        message = m_error_str[code];
    return message ? message : "Unknown error";
}

#ifndef __ERRORS_H__
#define __ERRORS_H__

#include <glib.h>

#define MAX_ERROR_STR (4096)

/* SR_SUCCESS is 0; every other value is an error. The values are only used
   internally and as an index into the message table in errors.c. */
typedef enum {
    SR_SUCCESS = 0,
    SR_ERROR_DECODE_FAILURE,
    SR_ERROR_INVALID_URL,
    SR_ERROR_CONNECT_FAILED,
    SR_ERROR_CANT_RESOLVE_HOSTNAME,
    SR_ERROR_RECV_FAILED,
    SR_ERROR_SEND_FAILED,
    SR_ERROR_PARSE_FAILURE,
    SR_ERROR_NO_RESPONSE_HEADER,
    SR_ERROR_NO_ICY_CODE,
    SR_ERROR_INVALID_PARAM,
    SR_ERROR_NO_HTTP_HEADER,
    SR_ERROR_CANT_ALLOC_MEMORY,
    SR_ERROR_BUFFER_EMPTY,
    SR_ERROR_BUFFER_FULL,
    SR_ERROR_INVALID_METADATA,
    SR_ERROR_NO_TRACK_INFO,
    SR_ERROR_HTTP_404_ERROR,
    SR_ERROR_HTTP_401_ERROR,
    SR_ERROR_HTTP_502_ERROR, // Connection Refused
    SR_ERROR_CANT_CREATE_FILE,
    SR_ERROR_CANT_WRITE_TO_FILE,
    SR_ERROR_CANT_CREATE_DIR,
    SR_ERROR_HTTP_400_ERROR, // Server Full
    SR_ERROR_INVALID_DIRECTORY,
    SR_ERROR_FAILED_TO_MOVE_FILE,
    SR_ERROR_CANT_DECODE_MP3,
    SR_ERROR_SOCKET_CLOSED,
    SR_ERROR_HTTP_407_ERROR,
    SR_ERROR_HTTP_403_ERROR,
    SR_ERROR_DIR_PATH_TOO_LONG,
    SR_ERROR_PROGRAM_ERROR,
    SR_ERROR_TIMEOUT,
    SR_ERROR_SELECT_FAILED,
    SR_ERROR_REQUIRED_WINDOW_EMPTY, // Not an error
    SR_ERROR_CANT_PARSE_PLS,
    SR_ERROR_CANT_PARSE_M3U,
    SR_ERROR_CANT_CREATE_SOCKET,
    SR_ERROR_CREATE_PIPE_FAILED,
    SR_ERROR_ABORT_PIPE_SIGNALLED, // Not an error
    SR_ERROR_COUNT
} error_code;

typedef struct ERROR_INFOst {
    char error_str[MAX_ERROR_STR];
    error_code error_code;
} ERROR_INFO;

/* Never returns NULL; codes without a message and out-of-range values get a
   generic message */
const char *errors_get_string(error_code code);

#endif

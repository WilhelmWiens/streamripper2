#ifndef __HTTP_H__
#define __HTTP_H__

#include "errors.h"
#include "srtypes.h"

error_code http_parse_sc_header(const char *url, char *header, SR_HTTP_HEADER *info);
error_code http_construct_sc_request(const char *url, char *buffer, const char *useragent);
error_code http_construct_page_request(const char *url, char *buffer);
error_code http_sc_connect(int abort_fd, uint32_t timeout_seconds, HSOCKET *sock, const char *url,
                           SR_HTTP_HEADER *info, const char *useragent);

#endif //__HTTP_H__

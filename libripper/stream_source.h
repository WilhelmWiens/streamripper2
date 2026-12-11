#ifndef STREAM_SOURCE_H
#define STREAM_SOURCE_H

#include "errors.h"
#include "srtypes.h"

typedef struct StreamSource StreamSource;

typedef struct StreamSourceConfig {
    const char *url;
    const char *user_agent;
    uint32_t timeout_seconds;
    int abort_fd;
    gint *running;
} StreamSourceConfig;

error_code stream_source_open(StreamSource **source, const StreamSourceConfig *config,
                              SR_HTTP_HEADER *http_info, char *resolved_url,
                              size_t resolved_url_size);
/* resolved_url may contain a prior playlist target and is updated after FFmpeg resolves it. */
/* Takes ownership of socket_fd when successful. */
error_code stream_source_from_socket(StreamSource **source, int socket_fd, int abort_fd,
                                     uint32_t timeout_seconds);
void stream_source_close(StreamSource **source);
error_code stream_source_read_data(StreamSource *source, char *buffer, int size, size_t *received);
int stream_source_get_metadata(StreamSource *source, char *metadata, int metadata_size);
bool stream_source_uses_ffmpeg(const StreamSource *source);

#endif

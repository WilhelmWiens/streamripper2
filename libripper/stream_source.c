#include <stdlib.h>
#include <string.h>

#include "ffmpeg_stream.h"
#include "http.h"
#include "socklib.h"
#include "stream_source.h"
#include "debug.h"

struct StreamSource {
    FFmpegStream *ffmpeg_stream;
    HSOCKET socket;
    int abort_fd;
    uint32_t timeout_seconds;
};

static void copy_ffmpeg_info(SR_HTTP_HEADER *http_info, const FFmpegStreamInfo *stream_info) {
    memset(http_info, 0, sizeof(*http_info));
    http_info->content_type = stream_info->content_type;
    http_info->meta_interval = NO_META_INTERVAL;
    http_info->have_icy_name = stream_info->station_name[0] != '\0';
    g_strlcpy(http_info->icy_name, stream_info->station_name, sizeof(http_info->icy_name));
    g_strlcpy(http_info->icy_genre, stream_info->station_genre, sizeof(http_info->icy_genre));
    g_strlcpy(http_info->icy_url, stream_info->station_url, sizeof(http_info->icy_url));
    g_strlcpy(http_info->server, stream_info->server, sizeof(http_info->server));
    http_info->icy_bitrate = stream_info->bitrate;
    http_info->icy_code = 200;
}

error_code stream_source_open(StreamSource **result, const StreamSourceConfig *config,
                              SR_HTTP_HEADER *http_info, char *resolved_url,
                              size_t resolved_url_size) {
    StreamSource *source;
    FFmpegStreamConfig ffmpeg_config;
    FFmpegStreamInfo ffmpeg_info = {0};
    const char *input_url;
    error_code ret;

    if (!result || !config || !config->url || !http_info || !resolved_url ||
        resolved_url_size == 0) {
        return SR_ERROR_INVALID_PARAM;
    }

    *result = NULL;
    input_url = resolved_url[0] ? resolved_url : config->url;
    source = calloc(1, sizeof(*source));
    if (!source) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    source->socket.s = -1;
    source->socket.closed = true;
    source->abort_fd = config->abort_fd;
    source->timeout_seconds = config->timeout_seconds;

    memset(&ffmpeg_config, 0, sizeof(ffmpeg_config));
    ffmpeg_config.url = input_url;
    ffmpeg_config.user_agent = config->user_agent;
    ffmpeg_config.timeout_ms = (int)(config->timeout_seconds * 1000U);
    ffmpeg_config.abort_fd = config->abort_fd;
    ffmpeg_config.running = config->running;

    ret = ffmpeg_stream_open(&source->ffmpeg_stream, &ffmpeg_config, &ffmpeg_info);
    debug_printf("FFmpeg source=%s open=%d icy=%d resolved=%s\n", input_url, ret,
                 ffmpeg_info.have_icy_metadata, ffmpeg_info.source_url);
    if (ret == SR_SUCCESS && !ffmpeg_info.have_icy_metadata) {
        g_strlcpy(resolved_url, ffmpeg_info.source_url[0] ? ffmpeg_info.source_url : input_url,
                  resolved_url_size);
        copy_ffmpeg_info(http_info, &ffmpeg_info);
        *result = source;
        return SR_SUCCESS;
    }

    if (ffmpeg_info.source_url[0]) {
        g_strlcpy(resolved_url, ffmpeg_info.source_url, resolved_url_size);
    }
    ffmpeg_stream_close(&source->ffmpeg_stream);
    ret =
        http_sc_connect(source->abort_fd, source->timeout_seconds, &source->socket,
                        resolved_url[0] ? resolved_url : input_url, http_info, config->user_agent);
    if (ret != SR_SUCCESS) {
        stream_source_close(&source);
        return ret;
    }

    *result = source;
    return SR_SUCCESS;
}

error_code stream_source_from_socket(StreamSource **result, int socket_fd, int abort_fd,
                                     uint32_t timeout_seconds) {
    StreamSource *source;

    if (!result || socket_fd < 0) {
        return SR_ERROR_INVALID_PARAM;
    }
    *result = NULL;
    source = calloc(1, sizeof(*source));
    if (!source) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    source->socket.s = socket_fd;
    source->socket.closed = false;
    source->abort_fd = abort_fd;
    source->timeout_seconds = timeout_seconds;
    *result = source;
    return SR_SUCCESS;
}

void stream_source_close(StreamSource **source_ptr) {
    StreamSource *source;

    if (!source_ptr || !*source_ptr) {
        return;
    }
    source = *source_ptr;
    ffmpeg_stream_close(&source->ffmpeg_stream);
    if (!source->socket.closed) {
        socklib_close(&source->socket);
    }
    free(source);
    *source_ptr = NULL;
}

error_code stream_source_read_data(StreamSource *source, char *buffer, int size, size_t *received) {
    if (!source || size < 0 || (size > 0 && !buffer)) {
        return SR_ERROR_INVALID_PARAM;
    }
    if (received) {
        *received = 0;
    }
    if (source->ffmpeg_stream) {
        return ffmpeg_stream_read_data(source->ffmpeg_stream, buffer, size, received);
    }
    return socklib_recvall(source->abort_fd, &source->socket, buffer, size, source->timeout_seconds,
                           received);
}

int stream_source_get_metadata(StreamSource *source, char *metadata, int metadata_size) {
    return source && source->ffmpeg_stream
               ? ffmpeg_stream_get_metadata(source->ffmpeg_stream, metadata, metadata_size)
               : 0;
}

bool stream_source_uses_ffmpeg(const StreamSource *source) {
    return source && source->ffmpeg_stream;
}

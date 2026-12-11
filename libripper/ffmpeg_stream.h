#ifndef FFMPEG_STREAM_H
#define FFMPEG_STREAM_H

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>

#include "errors.h"
#include "srtypes.h"

typedef struct FFmpegStream FFmpegStream;

typedef struct FFmpegStreamConfig {
    const char *url;
    const char *user_agent;
    int timeout_ms;
    int abort_fd;
    volatile int *running;
} FFmpegStreamConfig;

typedef struct FFmpegStreamInfo {
    enum ContentType content_type;
    int bitrate;
    int sample_rate;
    int channels;
    int have_icy_metadata;
    char station_name[MAX_ICY_STRING];
    char station_genre[MAX_ICY_STRING];
    char station_url[MAX_ICY_STRING];
    char server[MAX_SERVER_LEN];
    char source_url[MAX_URL_LEN];
} FFmpegStreamInfo;

error_code ffmpeg_stream_open(FFmpegStream **stream, const FFmpegStreamConfig *config,
                              FFmpegStreamInfo *info);
void ffmpeg_stream_close(FFmpegStream **stream);
error_code ffmpeg_stream_read_packet(FFmpegStream *stream, AVPacket *packet);
error_code ffmpeg_stream_read_data(FFmpegStream *stream, char *buffer, int size, size_t *received);
int ffmpeg_stream_get_metadata(FFmpegStream *stream, char *metadata, int metadata_size);
const char *ffmpeg_stream_get_format(FFmpegStream *stream);
const AVCodecParameters *ffmpeg_stream_get_codec_parameters(FFmpegStream *stream);
int ffmpeg_stream_get_audio_stream_index(FFmpegStream *stream);
error_code ffmpeg_find_silence(const char *input, int input_size, int search_start_ms,
                               int search_window_ms, int silence_ms, int padding_before_ms,
                               int padding_after_ms, int minimum_volume, size_t *position_before,
                               size_t *position_after);

#endif

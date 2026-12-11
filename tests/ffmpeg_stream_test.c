#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <libavcodec/packet.h>

#include "ffmpeg_stream.h"

enum Fault {
    FAULT_NONE,
    FAULT_ALLOC_STREAM,
    FAULT_ALLOC_PACKET,
    FAULT_ALLOC_FORMAT,
    FAULT_OPEN,
    FAULT_STREAM_INFO,
    FAULT_FIND_STREAM,
    FAULT_ALLOC_IO_BUFFER,
    FAULT_ALLOC_IO,
    FAULT_ALLOC_FRAME,
    FAULT_ALLOC_DECODER,
    FAULT_DECODER_PARAMS,
    FAULT_DECODER_OPEN,
    FAULT_OGG_OUTPUT,
    FAULT_OGG_CLONE,
    FAULT_OGG_WRITE,
    FAULT_SEND_PACKET,
    FAULT_RECEIVE_FRAME,
    FAULT_ENERGY_ALLOC,
    FAULT_FRAMES_ALLOC,
    FAULT_OGG_STREAM,
    FAULT_OGG_PARAMS,
    FAULT_OGG_HEADER,
    FAULT_AVIO_OPEN,
    FAULT_AVIO_READ,
    FAULT_FIXED_DECODER,
    FAULT_READ_FRAME
};
static enum Fault fault;
static int open_error;
static int frames_before_failure;

void *__real_av_mallocz(size_t size);
void *__real_av_malloc(size_t size);
AVPacket *__real_av_packet_alloc(void);
AVFormatContext *__real_avformat_alloc_context(void);
AVFrame *__real_av_frame_alloc(void);
AVCodecContext *__real_avcodec_alloc_context3(const AVCodec *);
int __real_avcodec_parameters_to_context(AVCodecContext *, const AVCodecParameters *);
int __real_avcodec_open2(AVCodecContext *, const AVCodec *, AVDictionary **);
int __real_avcodec_send_packet(AVCodecContext *, const AVPacket *);
int __real_avcodec_receive_frame(AVCodecContext *, AVFrame *);
int __real_av_read_frame(AVFormatContext *, AVPacket *);
void *__real_realloc(void *, size_t);
int __real_avio_open2(AVIOContext **, const char *, int, const AVIOInterruptCB *, AVDictionary **);
int __real_avio_read(AVIOContext *, unsigned char *, int);
int __real_avformat_alloc_output_context2(AVFormatContext **, const AVOutputFormat *, const char *,
                                          const char *);
AVStream *__real_avformat_new_stream(AVFormatContext *, const AVCodec *);
int __real_avcodec_parameters_copy(AVCodecParameters *, const AVCodecParameters *);
int __real_avformat_write_header(AVFormatContext *, AVDictionary **);
AVPacket *__real_av_packet_clone(const AVPacket *);
int __real_av_interleaved_write_frame(AVFormatContext *, AVPacket *);
AVIOContext *__real_avio_alloc_context(unsigned char *, int, int, void *,
                                       int (*)(void *, uint8_t *, int),
                                       int (*)(void *, const uint8_t *, int),
                                       int64_t (*)(void *, int64_t, int));
int __real_avformat_open_input(AVFormatContext **, const char *, const AVInputFormat *,
                               AVDictionary **);
int __real_avformat_find_stream_info(AVFormatContext *, AVDictionary **);
int __real_av_find_best_stream(AVFormatContext *, enum AVMediaType, int, int, const AVCodec **,
                               int);

int __wrap_avio_open2(AVIOContext **input, const char *url, int flags,
                      const AVIOInterruptCB *interrupt, AVDictionary **options) {
    if (fault == FAULT_AVIO_OPEN) {
        fault = FAULT_NONE;
        return AVERROR(EIO);
    }
    return __real_avio_open2(input, url, flags, interrupt, options);
}

int __wrap_avio_read(AVIOContext *input, unsigned char *buffer, int size) {
    if (fault == FAULT_AVIO_READ) {
        fault = FAULT_NONE;
        return AVERROR(EIO);
    }
    return __real_avio_read(input, buffer, size);
}

int __wrap_avformat_alloc_output_context2(AVFormatContext **context, const AVOutputFormat *format,
                                          const char *name, const char *filename) {
    if (fault == FAULT_OGG_OUTPUT) {
        fault = FAULT_NONE;
        return AVERROR(ENOMEM);
    }
    return __real_avformat_alloc_output_context2(context, format, name, filename);
}

AVStream *__wrap_avformat_new_stream(AVFormatContext *context, const AVCodec *codec) {
    if (fault == FAULT_OGG_STREAM) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_avformat_new_stream(context, codec);
}

int __wrap_avcodec_parameters_copy(AVCodecParameters *destination,
                                   const AVCodecParameters *source) {
    if (fault == FAULT_OGG_PARAMS) {
        fault = FAULT_NONE;
        return AVERROR(ENOMEM);
    }
    return __real_avcodec_parameters_copy(destination, source);
}

int __wrap_avformat_write_header(AVFormatContext *context, AVDictionary **options) {
    if (fault == FAULT_OGG_HEADER) {
        fault = FAULT_NONE;
        return AVERROR(EIO);
    }
    return __real_avformat_write_header(context, options);
}

AVPacket *__wrap_av_packet_clone(const AVPacket *packet) {
    if (fault == FAULT_OGG_CLONE) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_av_packet_clone(packet);
}

int __wrap_av_interleaved_write_frame(AVFormatContext *context, AVPacket *packet) {
    if (fault == FAULT_OGG_WRITE) {
        fault = FAULT_NONE;
        return AVERROR(EIO);
    }
    return __real_av_interleaved_write_frame(context, packet);
}

void *__wrap_av_mallocz(size_t size) {
    if (fault == FAULT_ALLOC_STREAM) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_av_mallocz(size);
}

void *__wrap_av_malloc(size_t size) {
    if (fault == FAULT_ALLOC_IO_BUFFER) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_av_malloc(size);
}

AVIOContext *__wrap_avio_alloc_context(unsigned char *buffer, int size, int write_flag,
                                       void *opaque, int (*read_packet)(void *, uint8_t *, int),
                                       int (*write_packet)(void *, const uint8_t *, int),
                                       int64_t (*seek)(void *, int64_t, int)) {
    if (fault == FAULT_ALLOC_IO) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_avio_alloc_context(buffer, size, write_flag, opaque, read_packet, write_packet,
                                     seek);
}

AVFrame *__wrap_av_frame_alloc(void) {
    if (fault == FAULT_ALLOC_FRAME) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_av_frame_alloc();
}

AVCodecContext *__wrap_avcodec_alloc_context3(const AVCodec *codec) {
    if (fault == FAULT_ALLOC_DECODER) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_avcodec_alloc_context3(codec);
}

int __wrap_avcodec_parameters_to_context(AVCodecContext *context,
                                         const AVCodecParameters *parameters) {
    if (fault == FAULT_DECODER_PARAMS) {
        fault = FAULT_NONE;
        return AVERROR(EINVAL);
    }
    return __real_avcodec_parameters_to_context(context, parameters);
}

int __wrap_avcodec_open2(AVCodecContext *context, const AVCodec *codec, AVDictionary **options) {
    if (fault == FAULT_DECODER_OPEN) {
        fault = FAULT_NONE;
        return AVERROR(EINVAL);
    }
    return __real_avcodec_open2(context, codec, options);
}

int __wrap_avcodec_send_packet(AVCodecContext *context, const AVPacket *packet) {
    if (fault == FAULT_SEND_PACKET && packet) {
        fault = FAULT_NONE;
        return AVERROR(EINVAL);
    }
    return __real_avcodec_send_packet(context, packet);
}

int __wrap_av_read_frame(AVFormatContext *context, AVPacket *packet) {
    if (fault == FAULT_READ_FRAME && frames_before_failure-- == 0) {
        fault = FAULT_NONE;
        return AVERROR(EIO);
    }
    return __real_av_read_frame(context, packet);
}

int __wrap_avcodec_receive_frame(AVCodecContext *context, AVFrame *frame) {
    if (fault == FAULT_RECEIVE_FRAME) {
        fault = FAULT_NONE;
        return AVERROR(EINVAL);
    }
    return __real_avcodec_receive_frame(context, frame);
}

void *__wrap_realloc(void *ptr, size_t size) {
    if (fault == FAULT_ENERGY_ALLOC) {
        fault = FAULT_NONE;
        return NULL;
    }
    if (fault == FAULT_FRAMES_ALLOC) {
        fault = FAULT_ENERGY_ALLOC;
        return __real_realloc(ptr, size);
    }
    return __real_realloc(ptr, size);
}

AVPacket *__wrap_av_packet_alloc(void) {
    if (fault == FAULT_ALLOC_PACKET) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_av_packet_alloc();
}

AVFormatContext *__wrap_avformat_alloc_context(void) {
    if (fault == FAULT_ALLOC_FORMAT) {
        fault = FAULT_NONE;
        return NULL;
    }
    return __real_avformat_alloc_context();
}

int __wrap_avformat_open_input(AVFormatContext **context, const char *url,
                               const AVInputFormat *format, AVDictionary **options) {
    if (fault == FAULT_OPEN) {
        fault = FAULT_NONE;
        return open_error;
    }
    return __real_avformat_open_input(context, url, format, options);
}

int __wrap_avformat_find_stream_info(AVFormatContext *context, AVDictionary **options) {
    if (fault == FAULT_STREAM_INFO) {
        fault = FAULT_NONE;
        return AVERROR_INVALIDDATA;
    }
    return __real_avformat_find_stream_info(context, options);
}

int __wrap_av_find_best_stream(AVFormatContext *context, enum AVMediaType type, int wanted,
                               int related, const AVCodec **codec, int flags) {
    int result;
    if (fault == FAULT_FIND_STREAM) {
        fault = FAULT_NONE;
        return AVERROR_STREAM_NOT_FOUND;
    }
    result = __real_av_find_best_stream(context, type, wanted, related, codec, flags);
    if (fault == FAULT_FIXED_DECODER && result >= 0 && codec) {
        *codec = avcodec_find_decoder_by_name("mp3");
        assert(*codec);
        fault = FAULT_NONE;
    }
    return result;
}

static void check_open_failures(const char *path) {
    FFmpegStreamConfig config = {0};
    FFmpegStreamInfo info;
    FFmpegStream *stream = NULL;
    static const struct {
        enum Fault fault;
        error_code expected;
    } cases[] = {{FAULT_ALLOC_STREAM, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_PACKET, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_FORMAT, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_STREAM_INFO, SR_ERROR_RECV_FAILED},
                 {FAULT_FIND_STREAM, SR_ERROR_PROGRAM_ERROR}};
    static const struct {
        int error;
        error_code expected;
    } errors[] = {{AVERROR(ETIMEDOUT), SR_ERROR_TIMEOUT},
                  {AVERROR(EAGAIN), SR_ERROR_TIMEOUT},
                  {AVERROR(ECONNREFUSED), SR_ERROR_CONNECT_FAILED},
                  {AVERROR(ENETUNREACH), SR_ERROR_CONNECT_FAILED},
                  {AVERROR(EHOSTUNREACH), SR_ERROR_CONNECT_FAILED},
                  {AVERROR(EACCES), SR_ERROR_HTTP_401_ERROR},
                  {AVERROR(EPERM), SR_ERROR_HTTP_401_ERROR},
#ifdef AVERROR_HTTP_NOT_FOUND
                  {AVERROR_HTTP_NOT_FOUND, SR_ERROR_HTTP_404_ERROR},
                  {AVERROR_HTTP_UNAUTHORIZED, SR_ERROR_HTTP_401_ERROR},
#endif
                  {AVERROR_EOF, SR_ERROR_RECV_FAILED}};
    size_t i;

    config.url = path;
    config.abort_fd = -1;
    for (i = 0; i < G_N_ELEMENTS(cases); i++) {
        fault = cases[i].fault;
        assert(ffmpeg_stream_open(&stream, &config, &info) == cases[i].expected);
        assert(!stream && fault == FAULT_NONE);
    }
    for (i = 0; i < G_N_ELEMENTS(errors); i++) {
        fault = FAULT_OPEN;
        open_error = errors[i].error;
        assert(ffmpeg_stream_open(&stream, &config, &info) == errors[i].expected);
        assert(!stream && fault == FAULT_NONE);
    }
    {
        int abort_pipe[2];
        assert(pipe(abort_pipe) == 0);
        assert(write(abort_pipe[1], "x", 1) == 1);
        config.abort_fd = abort_pipe[0];
        fault = FAULT_OPEN;
        open_error = AVERROR_EOF;
        assert(ffmpeg_stream_open(&stream, &config, &info) == SR_ERROR_ABORT_PIPE_SIGNALLED);
        assert(!stream && fault == FAULT_NONE);
        assert(close(abort_pipe[0]) == 0);
        assert(close(abort_pipe[1]) == 0);
    }
}

static void check_decode_failures(const unsigned char *data, int size) {
    static const struct {
        enum Fault fault;
        error_code expected;
    } cases[] = {{FAULT_ALLOC_IO_BUFFER, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_IO, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_FORMAT, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_PACKET, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_FRAME, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_ALLOC_DECODER, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_DECODER_PARAMS, SR_ERROR_CANT_DECODE_MP3},
                 {FAULT_DECODER_OPEN, SR_ERROR_CANT_DECODE_MP3},
                 {FAULT_SEND_PACKET, SR_ERROR_DECODE_FAILURE},
                 {FAULT_RECEIVE_FRAME, SR_ERROR_DECODE_FAILURE},
                 {FAULT_ENERGY_ALLOC, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_FRAMES_ALLOC, SR_ERROR_CANT_ALLOC_MEMORY}};
    size_t before, after;
    size_t i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++) {
        fault = cases[i].fault;
        assert(ffmpeg_find_silence((const char *)data, size, 500, 2000, 300, 0, 0, 1, &before,
                                   &after) == cases[i].expected);
        assert(fault == FAULT_NONE);
    }
    fault = FAULT_READ_FRAME;
    frames_before_failure = 2;
    assert(ffmpeg_find_silence((const char *)data, size, 500, 2000, 300, 0, 0, 1, &before,
                               &after) == SR_ERROR_DECODE_FAILURE);
    assert(fault == FAULT_NONE);
}

static void check_stream(const char *path, enum ContentType expected_content_type,
                         const char *magic) {
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config;
    FFmpegStreamInfo info;
    gint running = 1;
    char buffer[1024];
    size_t received = 0;
    error_code result;

    memset(&config, 0, sizeof(config));
    config.url = path;
    config.timeout_ms = 1000;
    config.abort_fd = -1;
    config.running = &running;
    result = ffmpeg_stream_open(&stream, &config, &info);
    assert(result == SR_SUCCESS);
    assert(info.content_type == expected_content_type);
    assert(ffmpeg_stream_read_data(stream, buffer, sizeof(buffer), &received) == SR_SUCCESS);
    assert(received == sizeof(buffer));
    assert(!memcmp(buffer, magic, strlen(magic)));
    ffmpeg_stream_close(&stream);
}

static void check_playlist_and_errors(const char *audio_path, const char *unsupported_path) {
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config = {0};
    FFmpegStreamInfo info;
    gint running = 1;
    gchar *dir = g_dir_make_tmp("streamripper-playlist-XXXXXX", NULL);
    gchar *audio = g_build_filename(dir, "audio.mp3", NULL);
    gchar *playlist = g_build_filename(dir, "station.m3u", NULL);
    gchar *index = g_build_filename(dir, "index.html", NULL);
    gchar *index_audio = g_build_filename(dir, "index.mp3", NULL);
    gchar *missing = g_build_filename(dir, "missing.mp3", NULL);
    gchar *uri, *contents;
    gsize length;
    char buffer[1024], metadata[64];
    size_t received = 0;

    assert(dir);
    assert(g_file_get_contents(audio_path, &contents, &length, NULL));
    assert(g_file_set_contents(audio, contents, length, NULL));
    {
        GString *mixed = g_string_new("<a href=\"station.m3u\">station</a>\n");
        g_string_append_len(mixed, contents, length);
        assert(g_file_set_contents(index_audio, mixed->str, mixed->len, NULL));
        g_string_free(mixed, true);
    }
    g_free(contents);
    assert(g_file_set_contents(playlist, "#EXTM3U\naudio.mp3\n", -1, NULL));
    assert(g_file_set_contents(index, "<a href=\"station.m3u\">station</a>\n", -1, NULL));
    config.abort_fd = -1;
    config.running = &running;
    config.url = playlist;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(info.content_type == CONTENT_TYPE_MP3);
    assert(!strcmp(info.source_url, audio));
    assert(ffmpeg_stream_get_codec_parameters(stream)->codec_id == AV_CODEC_ID_MP3);
    assert(ffmpeg_stream_get_audio_stream_index(stream) >= 0);
    assert(ffmpeg_stream_read_data(stream, buffer, 0, &received) == SR_SUCCESS && received == 0);
    assert(ffmpeg_stream_read_data(stream, NULL, 1, NULL) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_stream_read_data(stream, buffer, -1, NULL) == SR_ERROR_INVALID_PARAM);
    ffmpeg_stream_close(&stream);

    fault = FAULT_AVIO_OPEN;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream && fault == FAULT_NONE);
    fault = FAULT_AVIO_READ;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream && fault == FAULT_NONE);

    assert(g_file_set_contents(playlist, audio, -1, NULL));
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(!strcmp(info.source_url, audio));
    ffmpeg_stream_close(&stream);

    uri = g_filename_to_uri(audio, NULL, NULL);
    assert(uri && g_file_set_contents(playlist, uri, -1, NULL));
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(!strcmp(info.source_url, uri));
    ffmpeg_stream_close(&stream);
    g_free(uri);
    assert(g_file_set_contents(playlist, "#EXTM3U\naudio.mp3\n", -1, NULL));

    uri = g_filename_to_uri(playlist, NULL, NULL);
    assert(uri);
    config.url = uri;
    config.user_agent = "streamripper-test";
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(info.content_type == CONTENT_TYPE_MP3);
    ffmpeg_stream_close(&stream);
    g_free(uri);

    uri = g_filename_to_uri(index, NULL, NULL);
    assert(uri);
    config.url = uri;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(info.content_type == CONTENT_TYPE_MP3);
    assert(ffmpeg_stream_read_data(stream, buffer, sizeof(buffer), &received) == SR_SUCCESS);
    assert(received == sizeof(buffer));
    ffmpeg_stream_close(&stream);
    g_free(uri);

    uri = g_filename_to_uri(index_audio, NULL, NULL);
    assert(uri);
    config.url = uri;
    fault = FAULT_STREAM_INFO;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(fault == FAULT_NONE && info.content_type == CONTENT_TYPE_MP3);
    assert(g_str_has_suffix(info.source_url, "/audio.mp3"));
    ffmpeg_stream_close(&stream);
    fault = FAULT_FIND_STREAM;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(fault == FAULT_NONE && info.content_type == CONTENT_TYPE_MP3);
    assert(g_str_has_suffix(info.source_url, "/audio.mp3"));
    ffmpeg_stream_close(&stream);
    g_free(uri);

    /* A failed open of an index is retried using its linked playlist. */
    uri = g_filename_to_uri(index, NULL, NULL);
    assert(uri);
    config.url = uri;
    fault = FAULT_OPEN;
    open_error = AVERROR_INVALIDDATA;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(fault == FAULT_NONE && info.content_type == CONTENT_TYPE_MP3);
    assert(ffmpeg_stream_read_data(stream, buffer, sizeof(buffer), &received) == SR_SUCCESS);
    assert(received == sizeof(buffer));
    ffmpeg_stream_close(&stream);
    fault = FAULT_AVIO_OPEN;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream && fault == FAULT_NONE);
    fault = FAULT_AVIO_READ;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream && fault == FAULT_NONE);
    assert(g_file_set_contents(index, "<a href=\"missing.m3u\">station</a>\n", -1, NULL));
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream);
    assert(g_file_set_contents(index, "<a href=\"unterminated", -1, NULL));
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream);
    assert(g_file_set_contents(
        index, "<a href=\"other.html\">other</a><a href=\"station.m3u\">station</a>", -1, NULL));
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(g_str_has_suffix(info.source_url, "/audio.mp3"));
    ffmpeg_stream_close(&stream);
    g_free(uri);

    config.url = missing;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream);
    g_atomic_int_set(&running, 0);
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_ERROR_ABORT_PIPE_SIGNALLED);
    g_atomic_int_set(&running, 1);
    assert(g_file_set_contents(playlist, "#EXTM3U\n# no tracks\n", -1, NULL));
    config.url = playlist;
    assert(ffmpeg_stream_open(&stream, &config, &info) != SR_SUCCESS);
    assert(!stream);
    config.url = unsupported_path;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_ERROR_PROGRAM_ERROR);
    assert(!stream);
    assert(ffmpeg_stream_open(NULL, &config, &info) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_stream_read_packet(NULL, NULL) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_stream_read_data(NULL, buffer, sizeof(buffer), NULL) == SR_ERROR_INVALID_PARAM);
    assert(!ffmpeg_stream_get_metadata(NULL, metadata, sizeof(metadata)));
    assert(!strcmp(ffmpeg_stream_get_format(NULL), ""));
    assert(!ffmpeg_stream_get_codec_parameters(NULL));
    assert(ffmpeg_stream_get_audio_stream_index(NULL) == -1);
    ffmpeg_stream_close(NULL);

    assert(g_remove(index) == 0);
    assert(g_remove(index_audio) == 0);
    assert(g_remove(playlist) == 0);
    assert(g_remove(audio) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(missing);
    g_free(index);
    g_free(index_audio);
    g_free(playlist);
    g_free(audio);
    g_free(dir);
}

static void check_ogg_end_of_stream(const char *path) {
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config = {0};
    FFmpegStreamInfo info;
    GByteArray *output = g_byte_array_new();
    gchar *name = NULL;
    char buffer[1024];
    size_t received = 0;
    error_code result;
    int fd;

    config.url = path;
    config.abort_fd = -1;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    while ((result = ffmpeg_stream_read_data(stream, buffer, sizeof(buffer), &received)) ==
           SR_SUCCESS)
        g_byte_array_append(output, (const guint8 *)buffer, received);
    assert(result == SR_ERROR_RECV_FAILED && output->len > sizeof(buffer));
    ffmpeg_stream_close(&stream);
    fd = g_file_open_tmp("streamripper-ogg-XXXXXX", &name, NULL);
    assert(fd >= 0);
    assert(close(fd) == 0);
    assert(g_file_set_contents(name, (const gchar *)output->data, output->len, NULL));
    config.url = name;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(info.content_type == CONTENT_TYPE_OGG);
    ffmpeg_stream_close(&stream);
    assert(g_remove(name) == 0);
    g_free(name);
    g_byte_array_unref(output);
}

static void check_ogg_failures(const char *path) {
    static const enum Fault open_faults[] = {FAULT_OGG_OUTPUT, FAULT_ALLOC_IO_BUFFER,
                                             FAULT_ALLOC_IO,   FAULT_OGG_STREAM,
                                             FAULT_OGG_PARAMS, FAULT_OGG_HEADER};
    static const struct {
        enum Fault fault;
        error_code expected;
    } cases[] = {{FAULT_OGG_CLONE, SR_ERROR_CANT_ALLOC_MEMORY},
                 {FAULT_OGG_WRITE, SR_ERROR_CANT_WRITE_TO_FILE}};
    FFmpegStreamConfig config = {0};
    FFmpegStreamInfo info;
    FFmpegStream *stream = NULL;
    char buffer[8192];
    size_t i;

    config.url = path;
    config.abort_fd = -1;
    for (i = 0; i < G_N_ELEMENTS(open_faults); i++) {
        fault = open_faults[i];
        assert(ffmpeg_stream_open(&stream, &config, &info) == SR_ERROR_PROGRAM_ERROR);
        assert(!stream && fault == FAULT_NONE);
    }

    for (i = 0; i < G_N_ELEMENTS(cases); i++) {
        assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
        fault = cases[i].fault;
        assert(ffmpeg_stream_read_data(stream, buffer, sizeof(buffer), NULL) == cases[i].expected);
        assert(fault == FAULT_NONE);
        ffmpeg_stream_close(&stream);
    }
}

static void check_metadata(const char *path) {
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config = {0};
    FFmpegStreamInfo info;
    char metadata[64];

    config.url = path;
    config.abort_fd = -1;
    assert(ffmpeg_stream_open(&stream, &config, &info) == SR_SUCCESS);
    assert(ffmpeg_stream_get_metadata(stream, metadata, sizeof(metadata)) == 1);
    assert(!strcmp(metadata, "A test title"));
    assert(!ffmpeg_stream_get_metadata(stream, metadata, sizeof(metadata)));
    ffmpeg_stream_close(&stream);
}

int main(int argc, char **argv) {
    AVPacket *packet;
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config;
    FFmpegStreamInfo info;
    gint running = 1;
    int packets = 0;
    unsigned char *split_data;
    long split_size;
    FILE *split_file;
    size_t before;
    size_t after;
    error_code result;

    assert(argc == 7);
    memset(&config, 0, sizeof(config));
    config.url = argv[1];
    config.timeout_ms = 1000;
    config.abort_fd = -1;
    config.running = &running;

    result = ffmpeg_stream_open(&stream, &config, &info);
    assert(result == SR_SUCCESS);
    assert(info.content_type == CONTENT_TYPE_MP3);
    assert(info.sample_rate == 44100);
    assert(info.channels == 2);
    assert(strstr(ffmpeg_stream_get_format(stream), "mp3"));

    packet = av_packet_alloc();
    assert(packet);
    while (ffmpeg_stream_read_packet(stream, packet) == SR_SUCCESS) {
        assert(packet->size > 0);
        packets++;
        av_packet_unref(packet);
    }
    assert(packets > 10);

    av_packet_free(&packet);
    ffmpeg_stream_close(&stream);
    assert(!stream);

    split_file = fopen(argv[2], "rb");
    assert(split_file);
    assert(fseek(split_file, 0, SEEK_END) == 0);
    split_size = ftell(split_file);
    assert(split_size > 0);
    rewind(split_file);
    split_data = malloc(split_size);
    assert(split_data);
    assert(fread(split_data, 1, split_size, split_file) == (size_t)split_size);
    fclose(split_file);

    result = ffmpeg_find_silence((char *)split_data, split_size, 500, 2000, 300, 0, 0, 1, &before,
                                 &after);
    if (result != SR_SUCCESS) {
        fprintf(stderr, "split detection failed: %d\n", result);
    }
    assert(result == SR_SUCCESS);
    assert(before < after);
    assert(after + 1 < (size_t)split_size);
    assert(split_data[after] == 0xff);
    assert((split_data[after + 1] & 0xe0) == 0xe0);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 1500, 0, 0, 0, 0, 1, &before,
                               &after) == SR_SUCCESS);
    assert(before + 1 == after);
    assert(after > (size_t)split_size / 4 && after < (size_t)split_size * 3 / 4);
    assert(split_data[after] == 0xff && (split_data[after + 1] & 0xe0) == 0xe0);
    fault = FAULT_FIXED_DECODER;
    assert(ffmpeg_find_silence((char *)split_data, split_size, 500, 2000, 300, 0, 0, 1, &before,
                               &after) == SR_SUCCESS);
    assert(fault == FAULT_NONE && before < after && after + 1 < (size_t)split_size);
    assert(split_data[after] == 0xff && (split_data[after + 1] & 0xe0) == 0xe0);
    assert(ffmpeg_find_silence(NULL, split_size, 0, 1000, 300, 0, 0, 1, &before, &after) ==
           SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_find_silence((char *)split_data, 0, 0, 1000, 300, 0, 0, 1, &before, &after) ==
           SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 0, 1000, 300, 0, 0, 1, NULL,
                               &after) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 0, 1000, 300, 0, 0, 1, &before,
                               NULL) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 10000, 0, 0, 0, 0, 1, &before,
                               &after) == SR_SUCCESS);
    assert(before + 1 == after && after + 1 < (size_t)split_size);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 1500, 0, 100, 0, 0, 1, &before,
                               &after) == SR_SUCCESS);
    assert(before + 1 == after && after + 1 < (size_t)split_size);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 0, 1000, 10000, 0, 0, 1, &before,
                               &after) == SR_ERROR_REQUIRED_WINDOW_EMPTY);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 1500, 100, 300, 0, 0, 1, &before,
                               &after) == SR_ERROR_REQUIRED_WINDOW_EMPTY);
    assert(ffmpeg_find_silence((char *)split_data, split_size, -500, 10000, 0, 200, 200, 1, &before,
                               &after) == SR_SUCCESS);
    assert(before < (size_t)split_size && after < (size_t)split_size);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 500, 2000, 300, 0, 0, -1, &before,
                               &after) == SR_ERROR_INVALID_PARAM);
    assert(ffmpeg_find_silence((char *)split_data, split_size, 500, 2000, 300, 0, 0, 101, &before,
                               &after) == SR_ERROR_INVALID_PARAM);
    {
        char invalid[16] = {0};
        assert(ffmpeg_find_silence(invalid, sizeof(invalid), 0, 1000, 300, 0, 0, 1, &before,
                                   &after) == SR_ERROR_CANT_DECODE_MP3);
    }
    check_decode_failures(split_data, split_size);
    free(split_data);
    check_stream(argv[3], CONTENT_TYPE_AAC, "\xff\xf1");
    check_stream(argv[4], CONTENT_TYPE_OGG, "OggS");
    check_playlist_and_errors(argv[2], argv[6]);
    check_ogg_end_of_stream(argv[4]);
    check_ogg_failures(argv[4]);
    check_metadata(argv[5]);
    check_open_failures(argv[1]);
    return EXIT_SUCCESS;
}

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/poll.h>

#include <glib.h>

#include <libavutil/dict.h>
#include <libavutil/error.h>

#include "ffmpeg_stream.h"

#define MAX_PLAYLIST_LEN 8192

static int discover_stream_from_index(FFmpegStream *stream, const FFmpegStreamConfig *config,
                                      const char *url, char *target);

static error_code ffmpeg_error_to_streamripper(FFmpegStream *stream, int ffmpeg_error);
static void set_input_options(AVDictionary **options, const FFmpegStreamConfig *config);

struct FFmpegStream {
    AVFormatContext *format;
    AVIOInterruptCB interrupt_cb;
    int audio_stream;
    int abort_fd;
    gint *running;
    AVPacket *packet;
    int packet_offset;
    char last_metadata[MAX_METADATA_LEN + 1];
    int remux_ogg;
    AVFormatContext *output_format;
    AVIOContext *output_io;
    unsigned char *output_io_buffer;
    unsigned char *output_data;
    int output_size;
    int output_capacity;
    int output_offset;
    int output_finalized;
};

static int ffmpeg_should_interrupt(void *opaque) {
    FFmpegStream *stream = (FFmpegStream *)opaque;
    struct pollfd fd;

    if (stream->running && !g_atomic_int_get(stream->running)) {
        return 1;
    }

    if (stream->abort_fd < 0) {
        return 0;
    }

    fd.fd = stream->abort_fd;
    fd.events = POLLIN;
    return poll(&fd, 1, 0) > 0;
}

static int append_output_data(void *opaque, const uint8_t *buffer, int size) {
    FFmpegStream *stream = opaque;
    int required = stream->output_size + size;
    unsigned char *new_data;

    if (required > stream->output_capacity) {
        int capacity = stream->output_capacity ? stream->output_capacity * 2 : 32768;
        while (capacity < required) {
            capacity *= 2;
        }
        new_data = realloc(stream->output_data, capacity);
        if (!new_data) {
            return AVERROR(ENOMEM);
        }
        stream->output_data = new_data;
        stream->output_capacity = capacity;
    }
    memcpy(stream->output_data + stream->output_size, buffer, size);
    stream->output_size += size;
    return size;
}

static error_code prepare_ogg_output(FFmpegStream *stream) {
    AVStream *input_stream = stream->format->streams[stream->audio_stream];
    AVStream *output_stream;

    if (avformat_alloc_output_context2(&stream->output_format, NULL, "ogg", NULL) < 0) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    stream->output_io_buffer = av_malloc(32768);
    if (!stream->output_io_buffer) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    stream->output_io = avio_alloc_context(stream->output_io_buffer, 32768, 1, stream, NULL,
                                           append_output_data, NULL);
    if (!stream->output_io) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    stream->output_format->pb = stream->output_io;
    stream->output_format->flags |= AVFMT_FLAG_CUSTOM_IO;
    output_stream = avformat_new_stream(stream->output_format, NULL);
    if (!output_stream ||
        avcodec_parameters_copy(output_stream->codecpar, input_stream->codecpar) < 0) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    output_stream->time_base = input_stream->time_base;
    if (avformat_write_header(stream->output_format, NULL) < 0) {
        return SR_ERROR_PROGRAM_ERROR;
    }
    avio_flush(stream->output_io);
    stream->remux_ogg = 1;
    return SR_SUCCESS;
}

static void finalize_ogg_output(FFmpegStream *stream) {
    if (!stream->output_finalized && stream->output_format) {
        av_write_trailer(stream->output_format);
        avio_flush(stream->output_io);
        stream->output_finalized = 1;
    }
}

static error_code ffmpeg_error_to_streamripper(FFmpegStream *stream, int ffmpeg_error) {
    if (stream && ffmpeg_should_interrupt(stream)) {
        return SR_ERROR_ABORT_PIPE_SIGNALLED;
    }
    if (ffmpeg_error == AVERROR_EOF) {
        return SR_ERROR_RECV_FAILED;
    }
    if (ffmpeg_error == AVERROR(ETIMEDOUT) || ffmpeg_error == AVERROR(EAGAIN)) {
        return SR_ERROR_TIMEOUT;
    }
    if (ffmpeg_error == AVERROR(ENETUNREACH) || ffmpeg_error == AVERROR(EHOSTUNREACH) ||
        ffmpeg_error == AVERROR(ECONNREFUSED)) {
        return SR_ERROR_CONNECT_FAILED;
    }
    if (ffmpeg_error == AVERROR(EACCES) || ffmpeg_error == AVERROR(EPERM)) {
        return SR_ERROR_HTTP_401_ERROR;
    }
#ifdef AVERROR_HTTP_NOT_FOUND
    if (ffmpeg_error == AVERROR_HTTP_NOT_FOUND) {
        return SR_ERROR_HTTP_404_ERROR;
    }
    if (ffmpeg_error == AVERROR_HTTP_UNAUTHORIZED) {
        return SR_ERROR_HTTP_401_ERROR;
    }
#endif
    return SR_ERROR_RECV_FAILED;
}

static void set_input_options(AVDictionary **options, const FFmpegStreamConfig *config) {
    char timeout[32];

    av_dict_set(options, "icy", "1", 0);
    if (config->user_agent && config->user_agent[0]) {
        av_dict_set(options, "user_agent", config->user_agent, 0);
    }
    if (config->timeout_ms > 0) {
        snprintf(timeout, sizeof(timeout), "%d", config->timeout_ms * 1000);
        av_dict_set(options, "timeout", timeout, 0);
        av_dict_set(options, "rw_timeout", timeout, 0);
    }
}

static int resolve_playlist_target(FFmpegStream *stream, const FFmpegStreamConfig *config,
                                   char *target) {
    AVDictionary *options = NULL;
    AVIOContext *input = NULL;
    char contents[MAX_PLAYLIST_LEN + 1];
    char *entry = NULL;
    char *line;
    int bytes = 0;
    int ret;

    set_input_options(&options, config);
    ret = avio_open2(&input, config->url, AVIO_FLAG_READ, &stream->interrupt_cb, &options);
    av_dict_free(&options);
    if (ret < 0) {
        return 0;
    }
    while (bytes < MAX_PLAYLIST_LEN) {
        ret = avio_read(input, (unsigned char *)contents + bytes, MAX_PLAYLIST_LEN - bytes);
        if (ret == AVERROR_EOF) {
            break;
        }
        if (ret < 0) {
            avio_closep(&input);
            return 0;
        }
        bytes += ret;
    }
    avio_closep(&input);
    contents[bytes] = '\0';

    line = contents;
    while (line && line < contents + bytes) {
        char *end = strpbrk(line, "\r\n");
        char *next = end ? end + strspn(end, "\r\n") : NULL;
        char *value;
        if (end) {
            *end = '\0';
        }
        value = strchr(line, '=');
        if (value && !g_ascii_strncasecmp(line, "File", 4)) {
            entry = g_strstrip(value + 1);
        } else if (!value && line[0] && line[0] != '#' && line[0] != '[' && line[0] != ';') {
            entry = g_strstrip(line);
        }
        line = next;
        if (entry && entry[0]) {
            break;
        }
    }
    if (!entry || !entry[0]) {
        return 0;
    }

    if (strstr(entry, "://")) {
        snprintf(target, MAX_URL_LEN, "%s", entry);
    } else if (strstr(config->url, "://")) {
        gchar *resolved = g_uri_resolve_relative(config->url, entry, G_URI_FLAGS_NONE, NULL);
        if (!resolved) {
            return 0;
        }
        snprintf(target, MAX_URL_LEN, "%s", resolved);
        g_free(resolved);
    } else if (g_path_is_absolute(entry)) {
        snprintf(target, MAX_URL_LEN, "%s", entry);
    } else {
        gchar *directory = g_path_get_dirname(config->url);
        gchar *resolved = g_build_filename(directory, entry, NULL);
        snprintf(target, MAX_URL_LEN, "%s", resolved);
        g_free(resolved);
        g_free(directory);
    }
    return 1;
}

static int discover_stream_from_index(FFmpegStream *stream, const FFmpegStreamConfig *config,
                                      const char *url, char *target) {
    AVDictionary *options = NULL;
    AVIOContext *input = NULL;
    char contents[MAX_PLAYLIST_LEN + 1];
    int bytes = 0;
    int ret;
    char *href;

    set_input_options(&options, config);
    ret = avio_open2(&input, url, AVIO_FLAG_READ, &stream->interrupt_cb, &options);
    av_dict_free(&options);
    if (ret < 0) {
        return 0;
    }
    while (bytes < MAX_PLAYLIST_LEN) {
        ret = avio_read(input, (unsigned char *)contents + bytes, MAX_PLAYLIST_LEN - bytes);
        if (ret == AVERROR_EOF) {
            break;
        }
        if (ret < 0) {
            avio_closep(&input);
            return 0;
        }
        bytes += ret;
    }
    avio_closep(&input);
    contents[bytes] = '\0';
    href = contents;
    while ((href = strstr(href, "href=\"")) != NULL) {
        char *end;
        href += strlen("href=\"");
        end = strchr(href, '"');
        if (!end) {
            break;
        }
        *end = '\0';
        if (g_str_has_suffix(href, ".m3u")) {
            gchar *resolved = g_uri_resolve_relative(url, href, G_URI_FLAGS_NONE, NULL);
            if (resolved) {
                FFmpegStreamConfig playlist = *config;
                playlist.url = resolved;
                if (!resolve_playlist_target(stream, &playlist, target)) {
                    snprintf(target, MAX_URL_LEN, "%s", resolved);
                }
                g_free(resolved);
                return 1;
            }
        }
        href = end + 1;
    }
    return 0;
}

static enum ContentType ffmpeg_codec_to_content_type(enum AVCodecID codec_id) {
    switch (codec_id) {
    case AV_CODEC_ID_MP3:
        return CONTENT_TYPE_MP3;
    case AV_CODEC_ID_VORBIS:
        return CONTENT_TYPE_OGG;
    case AV_CODEC_ID_AAC:
        return CONTENT_TYPE_AAC;
    default:
        return CONTENT_TYPE_UNKNOWN;
    }
}

typedef struct DecodedFrame {
    int sample_offset;
    int byte_offset;
} DecodedFrame;

static double sample_magnitude(const AVFrame *frame, int plane, int sample) {
    switch (frame->format) {
    case AV_SAMPLE_FMT_FLTP:
        return fabs(((float *)frame->extended_data[plane])[sample]);
    case AV_SAMPLE_FMT_DBLP:
        return fabs(((double *)frame->extended_data[plane])[sample]);
    case AV_SAMPLE_FMT_S16P: {
        double value = ((int16_t *)frame->extended_data[plane])[sample];
        return fabs(value / 32768.0);
    }
    case AV_SAMPLE_FMT_S32P: {
        double value = ((int32_t *)frame->extended_data[plane])[sample];
        return fabs(value / 2147483648.0);
    }
    default:
        return 0;
    }
}

static error_code receive_silence_frames(AVCodecContext *decoder, AVFrame *frame,
                                         DecodedFrame **decoded_frames, int *decoded_count,
                                         int *decoded_capacity, int byte_offset, double **energy,
                                         int *sample_count) {
    int ret;

    while ((ret = avcodec_receive_frame(decoder, frame)) >= 0) {
        int sample_start = *sample_count;
        int channels = decoder->ch_layout.nb_channels;
        int i;
        double *new_energy;
        DecodedFrame *new_frames;

        new_energy = realloc(*energy, (sample_start + frame->nb_samples) * sizeof(**energy));
        if (!new_energy) {
            av_frame_unref(frame);
            return SR_ERROR_CANT_ALLOC_MEMORY;
        }
        *energy = new_energy;
        if (*decoded_count == *decoded_capacity) {
            *decoded_capacity = *decoded_capacity ? *decoded_capacity * 2 : 16;
            new_frames = realloc(*decoded_frames, *decoded_capacity * sizeof(**decoded_frames));
            if (!new_frames) {
                av_frame_unref(frame);
                return SR_ERROR_CANT_ALLOC_MEMORY;
            }
            *decoded_frames = new_frames;
        }

        for (i = 0; i < frame->nb_samples; i++) {
            double peak = 0;
            int channel;
            for (channel = 0; channel < channels; channel++) {
                double magnitude = sample_magnitude(frame, channel, i);
                if (magnitude > peak) {
                    peak = magnitude;
                }
            }
            (*energy)[sample_start + i] = peak * peak;
        }
        (*decoded_frames)[*decoded_count].sample_offset = sample_start;
        (*decoded_frames)[*decoded_count].byte_offset = byte_offset;
        (*decoded_count)++;
        *sample_count += frame->nb_samples;
        av_frame_unref(frame);
    }

    if (ret != AVERROR(EAGAIN) && ret != AVERROR_EOF) {
        return SR_ERROR_DECODE_FAILURE;
    }
    return SR_SUCCESS;
}

static int sample_to_byte(const DecodedFrame *frames, int frame_count, int sample) {
    int i;

    for (i = 0; i < frame_count; i++) {
        if (frames[i].sample_offset >= sample) {
            return frames[i].byte_offset;
        }
    }
    return frames[frame_count - 1].byte_offset;
}

typedef struct MemoryBuffer {
    const unsigned char *data;
    int size;
    int position;
} MemoryBuffer;

static int read_memory_buffer(void *opaque, uint8_t *buffer, int buffer_size) {
    MemoryBuffer *memory = opaque;
    int available = memory->size - memory->position;

    if (available <= 0) {
        return AVERROR_EOF;
    }
    if (buffer_size > available) {
        buffer_size = available;
    }
    memcpy(buffer, memory->data + memory->position, buffer_size);
    memory->position += buffer_size;
    return buffer_size;
}

static int64_t seek_memory_buffer(void *opaque, int64_t offset, int whence) {
    MemoryBuffer *memory = opaque;
    int64_t position;

    if (whence == AVSEEK_SIZE) {
        return memory->size;
    }
    if (whence == SEEK_SET) {
        position = offset;
    } else if (whence == SEEK_CUR) {
        position = memory->position + offset;
    } else {
        position = memory->size + offset;
    }
    if (position < 0 || position > memory->size) {
        return AVERROR(EINVAL);
    }
    memory->position = (int)position;
    return position;
}

error_code ffmpeg_find_silence(const char *input, int input_size, int search_start_ms,
                               int search_window_ms, int silence_ms, int padding_before_ms,
                               int padding_after_ms, int minimum_volume, size_t *position_before,
                               size_t *position_after) {
    const AVCodec *codec;
    AVCodecContext *decoder = NULL;
    AVFormatContext *format = NULL;
    AVIOContext *io = NULL;
    AVPacket *packet = NULL;
    AVFrame *frame = NULL;
    MemoryBuffer memory;
    unsigned char *io_buffer = NULL;
    DecodedFrame *decoded_frames = NULL;
    int decoded_capacity = 0;
    int decoded_count = 0;
    double *energy = NULL;
    int sample_count = 0;
    error_code result = SR_SUCCESS;
    int window_start;
    int window_size;
    int search_end;
    int best_start;
    int best_sample_rate;
    int split_sample;
    int best_silent_start = -1;
    int loud_samples;
    double best_score = INFINITY;
    double best_silent_score = INFINITY;
    double running_energy = 0;
    double silence_threshold;
    int current;

    if (!input || input_size <= 0 || minimum_volume < 0 || minimum_volume > 100 ||
        !position_before || !position_after) {
        return SR_ERROR_INVALID_PARAM;
    }

    memset(&memory, 0, sizeof(memory));
    memory.data = (const unsigned char *)input;
    memory.size = input_size;
    io_buffer = av_malloc(32768);
    io = io_buffer ? avio_alloc_context(io_buffer, 32768, 0, &memory, read_memory_buffer, NULL,
                                        seek_memory_buffer)
                   : NULL;
    format = avformat_alloc_context();
    packet = av_packet_alloc();
    frame = av_frame_alloc();
    if (!io || !format || !packet || !frame) {
        result = SR_ERROR_CANT_ALLOC_MEMORY;
        goto done;
    }
    format->pb = io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&format, NULL, av_find_input_format("mp3"), NULL) < 0 ||
        avformat_find_stream_info(format, NULL) < 0) {
        result = SR_ERROR_CANT_DECODE_MP3;
        goto done;
    }
    current = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (current < 0 || !codec) {
        result = SR_ERROR_CANT_DECODE_MP3;
        goto done;
    }
    decoder = avcodec_alloc_context3(codec);
    if (!decoder) {
        result = SR_ERROR_CANT_ALLOC_MEMORY;
        goto done;
    }
    if (avcodec_parameters_to_context(decoder, format->streams[current]->codecpar) < 0) {
        result = SR_ERROR_CANT_DECODE_MP3;
        goto done;
    }
    if (avcodec_open2(decoder, codec, NULL) < 0) {
        result = SR_ERROR_CANT_DECODE_MP3;
        goto done;
    }

    for (;;) {
        int read_result = av_read_frame(format, packet);
        int byte_offset = packet->pos >= 0 ? (int)packet->pos : 0;
        if (read_result < 0) {
            if (read_result != AVERROR_EOF) {
                result = SR_ERROR_DECODE_FAILURE;
                goto done;
            }
            break;
        }
        if (packet->stream_index != current) {
            av_packet_unref(packet);
            continue;
        }
        if (avcodec_send_packet(decoder, packet) < 0) {
            result = SR_ERROR_DECODE_FAILURE;
            av_packet_unref(packet);
            goto done;
        }
        av_packet_unref(packet);
        result = receive_silence_frames(decoder, frame, &decoded_frames, &decoded_count,
                                        &decoded_capacity, byte_offset, &energy, &sample_count);
        if (result != SR_SUCCESS) {
            goto done;
        }
    }

    if (avcodec_send_packet(decoder, NULL) >= 0) {
        result = receive_silence_frames(decoder, frame, &decoded_frames, &decoded_count,
                                        &decoded_capacity, input_size, &energy, &sample_count);
        if (result != SR_SUCCESS) {
            goto done;
        }
    }
    if (!sample_count || !decoded_count || decoder->sample_rate <= 0) {
        result = SR_ERROR_CANT_DECODE_MP3;
        goto done;
    }

    best_sample_rate = decoder->sample_rate;
    window_start = (search_start_ms * best_sample_rate) / 1000;
    window_size = (silence_ms * best_sample_rate) / 1000;
    search_end = ((search_start_ms + search_window_ms) * best_sample_rate) / 1000;
    if (window_size < 1) {
        window_size = 1;
    }
    if (window_start < 0) {
        window_start = 0;
    }
    if (search_window_ms == 0 && silence_ms > 0) {
        search_end = window_start + window_size;
    }
    if (search_end > sample_count) {
        search_end = sample_count;
    }
    if (search_end < 0) {
        search_end = 0;
    }
    if (search_window_ms == 0 && silence_ms == 0) {
        split_sample = FFMIN(window_start, sample_count - 1);
        goto position_split;
    }
    if (window_start + window_size > search_end) {
        result = SR_ERROR_REQUIRED_WINDOW_EMPTY;
        goto done;
    }

    silence_threshold = minimum_volume / 100.0;
    silence_threshold *= silence_threshold;
    loud_samples = 0;
    for (current = window_start; current < window_start + window_size; current++) {
        if (energy[current] > silence_threshold) {
            loud_samples++;
        }
    }
    best_start = window_start;
    for (current = window_start; current <= search_end - window_size; current++) {
        double score;
        int silent = loud_samples == 0;
        int target = window_start + (search_end - window_start) / 2;
        int distance;

        if (current == window_start) {
            int i;
            for (i = 0; i < window_size; i++) {
                running_energy += energy[i + window_start];
            }
        } else {
            running_energy -= energy[current - 1];
            running_energy += energy[current + window_size - 1];
        }
        score = running_energy / window_size;
        if (score < 0 && score > -1e-12) {
            score = 0;
        }
        distance = abs((current + window_size / 2) - target);
        score += distance * 1e-12 / best_sample_rate;
        if (score < best_score) {
            best_score = score;
            best_start = current;
        }
        if (silent && score < best_silent_score) {
            best_silent_score = score;
            best_silent_start = current;
        }
        if (current < search_end - window_size) {
            if (energy[current] > silence_threshold) {
                loud_samples--;
            }
            if (energy[current + window_size] > silence_threshold) {
                loud_samples++;
            }
        }
    }
    if (!isfinite(best_score) || best_score < 0) {
        result = SR_ERROR_DECODE_FAILURE;
        goto done;
    }

    if (best_silent_start >= 0) {
        best_start = best_silent_start;
    }
    split_sample = best_start + window_size / 2;
position_split:
    *position_before = sample_to_byte(decoded_frames, decoded_count,
                                      split_sample + padding_before_ms * best_sample_rate / 1000) -
                       1;
    *position_after = sample_to_byte(decoded_frames, decoded_count,
                                     split_sample - padding_after_ms * best_sample_rate / 1000);
    if (*position_before >= (size_t)input_size) {
        *position_before = input_size - 1;
    }
    if (*position_after >= (size_t)input_size) {
        *position_after = input_size - 1;
    }

done:
    free(decoded_frames);
    free(energy);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&decoder);
    if (format) {
        format->pb = NULL;
        avformat_close_input(&format);
    }
    if (io) {
        av_freep(&io->buffer);
        avio_context_free(&io);
    } else if (io_buffer) {
        av_free(io_buffer);
    }
    return result;
}

static void copy_dictionary_value(const AVDictionary *dictionary, const char *key,
                                  char *destination, size_t destination_size) {
    AVDictionaryEntry *entry = av_dict_get(dictionary, key, NULL, 0);

    if (!entry || !entry->value) {
        return;
    }

    snprintf(destination, destination_size, "%s", entry->value);
}

static void fill_stream_info(FFmpegStream *stream, FFmpegStreamInfo *info) {
    const AVCodecParameters *parameters;
    const AVDictionary *metadata = stream->format->metadata;

    memset(info, 0, sizeof(*info));
    parameters = stream->format->streams[stream->audio_stream]->codecpar;
    info->content_type = ffmpeg_codec_to_content_type(parameters->codec_id);
    info->bitrate = parameters->bit_rate > 0 ? (int)(parameters->bit_rate / 1000)
                                             : (int)(stream->format->bit_rate / 1000);
    info->sample_rate = parameters->sample_rate;
    info->channels = parameters->ch_layout.nb_channels;
    copy_dictionary_value(metadata, "icy-name", info->station_name, sizeof(info->station_name));
    copy_dictionary_value(metadata, "icy-genre", info->station_genre, sizeof(info->station_genre));
    copy_dictionary_value(metadata, "icy-url", info->station_url, sizeof(info->station_url));
    copy_dictionary_value(metadata, "server", info->server, sizeof(info->server));
    info->have_icy_metadata = av_dict_get(metadata, "icy-name", NULL, 0) ||
                              av_dict_get(metadata, "icy-genre", NULL, 0) ||
                              av_dict_get(metadata, "icy-url", NULL, 0) ||
                              av_dict_get(metadata, "StreamTitle", NULL, 0) ||
                              av_dict_get(metadata, "icy-title", NULL, 0);
    if (!info->station_name[0]) {
        copy_dictionary_value(metadata, "title", info->station_name, sizeof(info->station_name));
    }
}

error_code ffmpeg_stream_open(FFmpegStream **result, const FFmpegStreamConfig *config,
                              FFmpegStreamInfo *info) {
    FFmpegStream *stream;
    AVDictionary *options = NULL;
    char playlist_target[MAX_URL_LEN];
    const char *input_url;
    int ret;

    if (!result || !config || !config->url || !info) {
        return SR_ERROR_INVALID_PARAM;
    }

    *result = NULL;
    stream = av_mallocz(sizeof(*stream));
    if (!stream) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }

    stream->abort_fd = config->abort_fd;
    stream->running = config->running;
    stream->interrupt_cb.callback = ffmpeg_should_interrupt;
    stream->interrupt_cb.opaque = stream;
    stream->audio_stream = -1;
    stream->packet = av_packet_alloc();
    if (!stream->packet) {
        av_free(stream);
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }

    input_url = config->url;
    {
        gchar *path = g_strdup(config->url);
        gchar *lower;
        char *suffix = strpbrk(path, "?#");
        if (suffix) {
            *suffix = '\0';
        }
        lower = g_ascii_strdown(path, -1);
        if (g_str_has_suffix(lower, ".pls") || g_str_has_suffix(lower, ".m3u")) {
            if (resolve_playlist_target(stream, config, playlist_target)) {
                input_url = playlist_target;
            }
        } else if (g_path_is_absolute(path) || g_str_has_suffix(path, "/") ||
                   g_str_has_suffix(path, "://")) {
            char discovered[MAX_URL_LEN];
            if (discover_stream_from_index(stream, config, config->url, discovered)) {
                FFmpegStreamConfig resolved = *config;
                g_free(lower);
                g_free(path);
                ffmpeg_stream_close(&stream);
                snprintf(info->source_url, sizeof(info->source_url), "%s", discovered);
                resolved.url = discovered;
                return ffmpeg_stream_open(result, &resolved, info);
            }
        }
        g_free(lower);
        g_free(path);
    }
    set_input_options(&options, config);
    stream->format = avformat_alloc_context();
    if (!stream->format) {
        av_dict_free(&options);
        ffmpeg_stream_close(&stream);
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    stream->format->interrupt_callback = stream->interrupt_cb;
    ret = avformat_open_input(&stream->format, input_url, NULL, &options);
    av_dict_free(&options);
    if (ret < 0) {
        char discovered[MAX_URL_LEN];
        avformat_close_input(&stream->format);
        if (discover_stream_from_index(stream, config, input_url, discovered)) {
            FFmpegStreamConfig resolved = *config;
            snprintf(info->source_url, sizeof(info->source_url), "%s", discovered);
            ffmpeg_stream_close(&stream);
            resolved.url = discovered;
            return ffmpeg_stream_open(result, &resolved, info);
        }
        error_code error = ffmpeg_error_to_streamripper(stream, ret);
        ffmpeg_stream_close(&stream);
        return error;
    }

    ret = avformat_find_stream_info(stream->format, NULL);
    if (ret < 0) {
        char discovered[MAX_URL_LEN];
        if (discover_stream_from_index(stream, config, input_url, discovered)) {
            FFmpegStreamConfig resolved = *config;
            snprintf(info->source_url, sizeof(info->source_url), "%s", discovered);
            ffmpeg_stream_close(&stream);
            resolved.url = discovered;
            return ffmpeg_stream_open(result, &resolved, info);
        }
        error_code error = ffmpeg_error_to_streamripper(stream, ret);
        ffmpeg_stream_close(&stream);
        return error;
    }

    ret = av_find_best_stream(stream->format, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (ret < 0) {
        char discovered[MAX_URL_LEN];
        if (discover_stream_from_index(stream, config, input_url, discovered)) {
            FFmpegStreamConfig resolved = *config;
            snprintf(info->source_url, sizeof(info->source_url), "%s", discovered);
            ffmpeg_stream_close(&stream);
            resolved.url = discovered;
            return ffmpeg_stream_open(result, &resolved, info);
        }
        ffmpeg_stream_close(&stream);
        return SR_ERROR_PROGRAM_ERROR;
    }
    stream->audio_stream = ret;
    fill_stream_info(stream, info);
    snprintf(info->source_url, sizeof(info->source_url), "%s", input_url);
    if (info->content_type == CONTENT_TYPE_UNKNOWN) {
        ffmpeg_stream_close(&stream);
        return SR_ERROR_PROGRAM_ERROR;
    }
    if (info->content_type == CONTENT_TYPE_OGG && prepare_ogg_output(stream) != SR_SUCCESS) {
        ffmpeg_stream_close(&stream);
        return SR_ERROR_PROGRAM_ERROR;
    }

    *result = stream;
    return SR_SUCCESS;
}

void ffmpeg_stream_close(FFmpegStream **stream_ptr) {
    FFmpegStream *stream;

    if (!stream_ptr || !*stream_ptr) {
        return;
    }

    stream = *stream_ptr;
    if (stream->output_format) {
        if (stream->remux_ogg) {
            finalize_ogg_output(stream);
        }
        stream->output_format->pb = NULL;
        avformat_free_context(stream->output_format);
    }
    if (stream->output_io) {
        av_freep(&stream->output_io->buffer);
        avio_context_free(&stream->output_io);
    } else {
        av_free(stream->output_io_buffer);
    }
    av_free(stream->output_data);
    av_packet_free(&stream->packet);
    avformat_close_input(&stream->format);
    av_free(stream);
    *stream_ptr = NULL;
}

error_code ffmpeg_stream_read_packet(FFmpegStream *stream, AVPacket *packet) {
    int ret;

    if (!stream || !packet) {
        return SR_ERROR_INVALID_PARAM;
    }

    for (;;) {
        ret = av_read_frame(stream->format, packet);
        if (ret < 0) {
            return ffmpeg_error_to_streamripper(stream, ret);
        }
        if (packet->stream_index == stream->audio_stream) {
            return SR_SUCCESS;
        }
        av_packet_unref(packet);
    }
}

error_code ffmpeg_stream_read_data(FFmpegStream *stream, char *buffer, int size, size_t *received) {
    int copied = 0;
    error_code ret;

    if (received) {
        *received = 0;
    }
    if (!stream || !buffer || size < 0) {
        return SR_ERROR_INVALID_PARAM;
    }

    while (copied < size) {
        int available;
        int amount;

        if (stream->output_offset < stream->output_size) {
            available = stream->output_size - stream->output_offset;
            amount = size - copied;
            if (amount > available) {
                amount = available;
            }
            memcpy(buffer + copied, stream->output_data + stream->output_offset, amount);
            copied += amount;
            stream->output_offset += amount;
            continue;
        }
        stream->output_offset = 0;
        stream->output_size = 0;

        if (stream->packet_offset == 0 && stream->packet->data == NULL) {
            ret = ffmpeg_stream_read_packet(stream, stream->packet);
            if (ret != SR_SUCCESS) {
                av_packet_unref(stream->packet);
                stream->packet_offset = 0;
                if (stream->remux_ogg && ret == SR_ERROR_RECV_FAILED) {
                    finalize_ogg_output(stream);
                    if (stream->output_size > stream->output_offset) {
                        continue;
                    }
                    if (copied > 0) {
                        memset(buffer + copied, 0, size - copied);
                        if (received) {
                            *received = (size_t)size;
                        }
                        return SR_SUCCESS;
                    }
                }
                return ret;
            }
        }

        if (stream->remux_ogg) {
            AVPacket *packet = av_packet_clone(stream->packet);
            if (!packet) {
                av_packet_unref(stream->packet);
                return SR_ERROR_CANT_ALLOC_MEMORY;
            }
            av_packet_rescale_ts(packet, stream->format->streams[stream->audio_stream]->time_base,
                                 stream->output_format->streams[0]->time_base);
            packet->stream_index = 0;
            if (av_interleaved_write_frame(stream->output_format, packet) < 0) {
                av_packet_free(&packet);
                av_packet_unref(stream->packet);
                return SR_ERROR_CANT_WRITE_TO_FILE;
            }
            av_packet_free(&packet);
            av_packet_unref(stream->packet);
            stream->packet_offset = 0;
            avio_flush(stream->output_io);
            continue;
        }

        available = stream->packet->size - stream->packet_offset;
        amount = size - copied;
        if (amount > available) {
            amount = available;
        }
        memcpy(buffer + copied, stream->packet->data + stream->packet_offset, amount);
        copied += amount;
        stream->packet_offset += amount;

        if (stream->packet_offset == stream->packet->size) {
            av_packet_unref(stream->packet);
            stream->packet_offset = 0;
        }
    }

    if (received) {
        *received = (size_t)copied;
    }
    return SR_SUCCESS;
}

int ffmpeg_stream_get_metadata(FFmpegStream *stream, char *metadata, int metadata_size) {
    static const char *const keys[] = {"StreamTitle", "icy-title", "title", "artist", NULL};
    int i;

    if (!stream || !metadata || metadata_size <= 0) {
        return 0;
    }
    metadata[0] = '\0';

    for (i = 0; keys[i]; i++) {
        AVDictionaryEntry *entry =
            av_dict_get(stream->format->metadata, keys[i], NULL, AV_DICT_MATCH_CASE);
        if (entry && entry->value && entry->value[0]) {
            if (!strcmp(stream->last_metadata, entry->value)) {
                return 0;
            }
            snprintf(metadata, metadata_size, "%s", entry->value);
            snprintf(stream->last_metadata, sizeof(stream->last_metadata), "%s", entry->value);
            return 1;
        }
    }
    return 0;
}

const char *ffmpeg_stream_get_format(FFmpegStream *stream) {
    if (!stream || !stream->format->iformat || !stream->format->iformat->name) {
        return "";
    }
    return stream->format->iformat->name;
}

const AVCodecParameters *ffmpeg_stream_get_codec_parameters(FFmpegStream *stream) {
    if (!stream || stream->audio_stream < 0) {
        return NULL;
    }
    return stream->format->streams[stream->audio_stream]->codecpar;
}

int ffmpeg_stream_get_audio_stream_index(FFmpegStream *stream) {
    return stream ? stream->audio_stream : -1;
}

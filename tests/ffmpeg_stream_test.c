#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/packet.h>

#include "ffmpeg_stream.h"

static void
check_stream (const char *path, int expected_content_type, const char *magic)
{
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config;
    FFmpegStreamInfo info;
    volatile int running = 1;
    char buffer[1024];
    error_code result;

    memset (&config, 0, sizeof (config));
    config.url = path;
    config.timeout_ms = 1000;
    config.abort_fd = -1;
    config.running = &running;
    result = ffmpeg_stream_open (&stream, &config, &info);
    assert (result == SR_SUCCESS);
    assert (info.content_type == expected_content_type);
    assert (ffmpeg_stream_read_data (stream, buffer, sizeof (buffer))
	    == (int)sizeof (buffer));
    assert (!memcmp (buffer, magic, strlen (magic)));
    ffmpeg_stream_close (&stream);
}

int
main (int argc, char **argv)
{
    AVPacket *packet;
    FFmpegStream *stream = NULL;
    FFmpegStreamConfig config;
    FFmpegStreamInfo info;
    volatile int running = 1;
    int packets = 0;
    unsigned char *split_data;
    long split_size;
    FILE *split_file;
    u_long before;
    u_long after;
    error_code result;

    assert (argc == 5);
    memset (&config, 0, sizeof (config));
    config.url = argv[1];
    config.timeout_ms = 1000;
    config.abort_fd = -1;
    config.running = &running;

    result = ffmpeg_stream_open (&stream, &config, &info);
    assert (result == SR_SUCCESS);
    assert (info.content_type == CONTENT_TYPE_MP3);
    assert (info.sample_rate == 44100);
    assert (info.channels == 2);
    assert (strstr (ffmpeg_stream_get_format (stream), "mp3"));

    packet = av_packet_alloc ();
    assert (packet);
    while (ffmpeg_stream_read_packet (stream, packet) == SR_SUCCESS) {
	assert (packet->size > 0);
	packets++;
	av_packet_unref (packet);
    }
    assert (packets > 10);

    av_packet_free (&packet);
    ffmpeg_stream_close (&stream);
    assert (!stream);

    split_file = fopen (argv[2], "rb");
    assert (split_file);
    assert (fseek (split_file, 0, SEEK_END) == 0);
    split_size = ftell (split_file);
    assert (split_size > 0);
    rewind (split_file);
    split_data = malloc (split_size);
    assert (split_data);
    assert (fread (split_data, 1, split_size, split_file)
	    == (size_t)split_size);
    fclose (split_file);

    result = ffmpeg_find_silence ((char *)split_data, split_size,
				  500, 2000, 300, 0, 0, 1, &before, &after);
    if (result != SR_SUCCESS) {
	fprintf (stderr, "split detection failed: %d\n", result);
    }
    assert (result == SR_SUCCESS);
    assert (before < after);
    assert (after + 1 < (u_long)split_size);
    assert (split_data[after] == 0xff);
    assert ((split_data[after + 1] & 0xe0) == 0xe0);
    free (split_data);
    check_stream (argv[3], CONTENT_TYPE_AAC, "\xff\xf1");
    check_stream (argv[4], CONTENT_TYPE_OGG, "OggS");
    return EXIT_SUCCESS;
}

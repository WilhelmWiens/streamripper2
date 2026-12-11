#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "filelib.h"
#include "parse.h"
#include "rip_manager_internal.h"
#include "ripstream.h"
#include <glib/gstdio.h>

static char completed_path[SR_MAX_PATH];

static void init_metadata_parser(RIP_MANAGER_INFO *rmi) {
    assert(metadata_parser_init(&rmi->metadata_parser, NULL) == SR_SUCCESS);
}

static void parser_free(RIP_MANAGER_INFO *rmi) {
    metadata_parser_free(&rmi->metadata_parser);
}

static void set_test_stream_socket(RIP_MANAGER_INFO *rmi, int socket_fd) {
    assert(stream_source_from_socket(&rmi->stream_source, socket_fd, -1, 0) == SR_SUCCESS);
}

static void close_test_stream_socket(RIP_MANAGER_INFO *rmi) {
    stream_source_close(&rmi->stream_source);
}

static void record_track_event(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data) {
    (void)rmi;
    if (message == RM_TRACK_DONE)
        g_strlcpy(completed_path, data, sizeof(completed_path));
}

static void test_raw_stream_metadata(void) {
    static const char *titles[] = {"StreamTitle='Artist - Song';", "StreamTitle=' Artist - Song '",
                                   "StreamTitle=' Artist - Song"};
    size_t i;

    {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char metadata[32] = "StreamTitle='Artist - Song";
        unsigned char length = sizeof(metadata) / 16;
        int pair[2];

        memset(metadata + strlen(metadata), 'x', sizeof(metadata) - strlen(metadata));
        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.http_bitrate = 128;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        assert(write(pair[1], "12345678", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(!strcmp(rmi.current_track.artist, "Artist"));
        assert(!strcmp(rmi.current_track.title, "Songxxxxxx"));
        ripstream_clear(&rmi);
        parser_free(&rmi);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }

    for (i = 0; i < G_N_ELEMENTS(titles); i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char metadata[32] = {0};
        unsigned char length = sizeof(metadata) / 16;
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.http_bitrate = 128;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        g_strlcpy(metadata, titles[i], sizeof(metadata));
        assert(write(pair[1], "12345678", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(rmi.bitrate == 128 && !rmi.ripstream_first_time_through);
        assert(rmi.current_track.have_track_info);
        assert(!strcmp(rmi.current_track.artist, "Artist"));
        assert(!strcmp(rmi.current_track.title, "Song"));
        assert(rmi.find_silence == -1);
        assert(write(pair[1], "abcdefgh", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(!strcmp(rmi.current_track.title, "Song"));
        assert(rmi.find_silence == -1);
        length = 0;
        assert(write(pair[1], "abcdefgh", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(!rmi.current_track.have_track_info && rmi.find_silence == -1);
        ripstream_clear(&rmi);
        parser_free(&rmi);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }

    for (i = 0; i < 3; i++) {
        static const char *empty_metadata[] = {"StreamTitle='';", "StreamTitle=' '",
                                               "StreamUrl='url';"};
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char metadata[32] = {0};
        unsigned char length = sizeof(metadata) / 16;
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        g_strlcpy(metadata, empty_metadata[i], sizeof(metadata));
        assert(write(pair[1], "12345678", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(rmi.current_track.have_track_info);
        assert(!rmi.current_track.artist[0] && !rmi.current_track.title[0]);
        assert(rmi.find_silence == -1);
        ripstream_clear(&rmi);
        parser_free(&rmi);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }

    for (i = 0; i < 3; i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        unsigned char length = i == 0 ? 255 : 1;
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.prefs = &prefs;
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        assert(write(pair[1], "12345678", i == 2 ? 3 : 8) == (i == 2 ? 3 : 8));
        if (i != 2)
            assert(write(pair[1], &length, 1) == 1);
        if (i == 1)
            assert(write(pair[1], "partial", 7) == 7);
        assert(shutdown(pair[1], SHUT_WR) == 0);
        assert(ripstream_rip(&rmi) == (i == 0 ? SR_ERROR_INVALID_METADATA : SR_ERROR_RECV_FAILED));
        assert(rmi.ripstream_first_time_through);
        ripstream_clear(&rmi);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }
}

static void test_raw_stream_without_metadata(void) {
    static const enum ContentType types[] = {CONTENT_TYPE_MP3, CONTENT_TYPE_OGG};
    size_t i;

    for (i = 0; i < G_N_ELEMENTS(types); i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char audio[DEFAULT_META_INTERVAL];
        int pair[2], j;

        memset(audio, 'x', sizeof(audio));
        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = NO_META_INTERVAL;
        rmi.http_info.content_type = types[i];
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        for (j = 0; j < 130; j++) {
            assert(write(pair[1], audio, sizeof(audio)) == sizeof(audio));
            assert(ripstream_rip(&rmi) == SR_SUCCESS);
        }
        assert(!rmi.ripstream_first_time_through);
        assert(!rmi.current_track.have_track_info);
        if (types[i] == CONTENT_TYPE_MP3)
            assert(rmi.bytes_ripped > 0);
        else
            assert(rmi.cbuf2.item_count == 127 * sizeof(audio));
        ripstream_clear(&rmi);
        parser_free(&rmi);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }
}

static void test_raw_stream_split(void) {
    const char *fixture = g_file_test("fixtures/silence.mp3", G_FILE_TEST_EXISTS)
                              ? "fixtures/silence.mp3"
                              : "tests/fixtures/silence.mp3";
    gchar *audio = NULL;
    gsize audio_size;
    int scenario;

    assert(g_file_get_contents(fixture, &audio, &audio_size, NULL));
    assert(audio_size > 1024);
    for (scenario = 0; scenario < 3; scenario++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char chunk[1024], metadata[32] = {0};
        unsigned char metadata_blocks = sizeof(metadata) / 16;
        gchar *dir = g_dir_make_tmp("streamripper-split-XXXXXX", NULL);
        gchar *incomplete_dir, *incomplete_file;
        int pair[2], i;
        error_code ret = SR_SUCCESS;

        assert(dir && socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = sizeof(chunk);
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.http_bitrate = 128;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        prefs.overwrite = OVERWRITE_ALWAYS;
        prefs.sp_opt.xs = scenario == 2 ? XS_NONE : XS_V2;
        prefs.sp_opt.xs_search_window_1 = 200;
        prefs.sp_opt.xs_search_window_2 = 200;
        prefs.sp_opt.xs_silence_length = 100;
        OPT_FLAG_SET(prefs.flags, OPT_INDIVIDUAL_TRACKS, 1);
        assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "",
                            false, "Station") == SR_SUCCESS);
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        completed_path[0] = '\0';
        for (i = 0; i < 150 && rmi.track_count == 0; i++) {
            size_t j;
            for (j = 0; j < sizeof(chunk); j++)
                chunk[j] = scenario ? audio[((size_t)i * sizeof(chunk) + j) % audio_size] : 0;
            memset(metadata, 0, sizeof(metadata));
            g_strlcpy(metadata,
                      i < 40 ? "StreamTitle='Artist - One';" : "StreamTitle='Artist - Two';",
                      sizeof(metadata));
            assert(write(pair[1], chunk, sizeof(chunk)) == sizeof(chunk));
            assert(write(pair[1], &metadata_blocks, 1) == 1);
            assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
            ret = ripstream_rip(&rmi);
            if (ret != SR_SUCCESS)
                break;
        }
        if (scenario) {
            GStatBuf file_info;
            assert(ret == SR_SUCCESS && rmi.track_count == 1);
            assert(g_str_has_suffix(completed_path, "/Artist - One.mp3"));
            assert(g_stat(completed_path, &file_info) == 0 && file_info.st_size > 4096);
        } else {
            assert(ret == SR_ERROR_CANT_DECODE_MP3 && rmi.track_count == 0);
            assert(!completed_path[0]);
        }
        incomplete_file = g_strdup(rmi.filelib_info.m_incomplete_filename);
        ripstream_clear(&rmi);
        parser_free(&rmi);
        filelib_shutdown(&rmi);
        if (completed_path[0])
            assert(g_remove(completed_path) == 0);
        assert(g_remove(incomplete_file) == 0);
        incomplete_dir = g_build_filename(dir, "incomplete", NULL);
        assert(g_rmdir(incomplete_dir) == 0 && g_rmdir(dir) == 0);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
        g_free(incomplete_file);
        g_free(incomplete_dir);
        g_free(dir);
    }
    g_free(audio);
}

static void test_raw_stream_write_failures(void) {
    static const enum ContentType types[] = {CONTENT_TYPE_MP3, CONTENT_TYPE_OGG, CONTENT_TYPE_MP3};
    size_t i;

    for (i = 0; i < G_N_ELEMENTS(types); i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char audio[DEFAULT_META_INTERVAL] = {0};
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        set_test_stream_socket(&rmi, pair[0]);
        rmi.meta_interval = NO_META_INTERVAL;
        rmi.http_info.content_type = types[i];
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        rmi.filelib_info.m_do_show = true;
        rmi.filelib_info.m_cue_file = -1;
        rmi.filelib_info.m_show_file = open(i == 2 ? "/dev/null" : "/dev/full", O_WRONLY);
        assert(rmi.filelib_info.m_show_file >= 0);
        init_metadata_parser(&rmi);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        assert(write(pair[1], audio, sizeof(audio)) == sizeof(audio));
        assert(ripstream_rip(&rmi) == SR_ERROR_CANT_WRITE_TO_FILE);
        assert(i == 2 || !rmi.filelib_info.m_do_show);
        ripstream_clear(&rmi);
        parser_free(&rmi);
        assert(close(rmi.filelib_info.m_show_file) == 0);
        close_test_stream_socket(&rmi);
        assert(close(pair[1]) == 0);
    }
}

static void test_raw_stream_track_open_failure(void) {
    RIP_MANAGER_INFO rmi = {0};
    STREAM_PREFS prefs = {0};
    char audio[DEFAULT_META_INTERVAL] = {0};
    gchar *dir = g_dir_make_tmp("streamripper-track-error-XXXXXX", NULL);
    gchar *incomplete;
    int pair[2];

    assert(dir);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    set_test_stream_socket(&rmi, pair[0]);
    rmi.meta_interval = NO_META_INTERVAL;
    rmi.http_info.content_type = CONTENT_TYPE_MP3;
    rmi.find_silence = -1;
    rmi.prefs = &prefs;
    rmi.status_callback = record_track_event;
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "", false,
                        "Station") == SR_SUCCESS);
    incomplete = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete) == 0);
    init_metadata_parser(&rmi);
    assert(ripstream_init(&rmi) == SR_SUCCESS);
    assert(write(pair[1], audio, sizeof(audio)) == sizeof(audio));
    assert(ripstream_rip(&rmi) == SR_ERROR_CANT_CREATE_FILE);
    ripstream_clear(&rmi);
    parser_free(&rmi);
    filelib_shutdown(&rmi);
    close_test_stream_socket(&rmi);
    assert(close(pair[1]) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete);
    g_free(dir);
}

int main(void) {
    test_raw_stream_metadata();
    test_raw_stream_without_metadata();
    test_raw_stream_split();
    test_raw_stream_write_failures();
    test_raw_stream_track_open_failure();
    return 0;
}

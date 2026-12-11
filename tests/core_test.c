#include <assert.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cbuf2.h"
#include "debug.h"
#include "filelib.h"
#include "ffmpeg_stream.h"
#include "http.h"
#include "parse.h"
#include "prefs.h"
#include "rip_manager.h"
#include "ripstream.h"
#include "socklib.h"
#include <glib/gstdio.h>

static int fail_pipe;
int __real_pipe(int pipefd[2]);

int __wrap_pipe(int pipefd[2]) {
    if (fail_pipe) {
        fail_pipe = 0;
        errno = EMFILE;
        return -1;
    }
    return __real_pipe(pipefd);
}

static void test_buffer(void) {
    CBUF2 buffer = {0};
    char out[8];
    size_t song;

    assert(cbuf2_init(&buffer, CONTENT_TYPE_MP3, 0, 2) == SR_ERROR_INVALID_PARAM);
    assert(cbuf2_init(&buffer, CONTENT_TYPE_MP3, SIZE_MAX, 2) == SR_ERROR_INVALID_PARAM);
    assert(cbuf2_init(&buffer, CONTENT_TYPE_MP3, SIZE_MAX / 2, 1) == SR_ERROR_CANT_ALLOC_MEMORY);
    cbuf2_destroy(&buffer);
    assert(cbuf2_init(&buffer, CONTENT_TYPE_MP3, 4, 2) == SR_SUCCESS);
    assert(cbuf2_peek(&buffer, out, 1) == SR_ERROR_BUFFER_EMPTY);
    assert(cbuf2_extract(&buffer, out, 1, &song) == SR_ERROR_BUFFER_EMPTY);
    assert(cbuf2_peek_rgn(&buffer, out, 0, 1) == SR_ERROR_BUFFER_EMPTY);
    assert(cbuf2_insert_chunk(&buffer, "abcdef", 6) == SR_SUCCESS);
    assert(cbuf2_insert_chunk(&buffer, "xyz", 3) == SR_ERROR_BUFFER_FULL);
    cbuf2_set_next_song(&buffer, 4);
    assert(cbuf2_extract(&buffer, out, 4, &song) == SR_SUCCESS);
    assert(song == 4 && !memcmp(out, "abcd", 4));
    assert(cbuf2_insert_chunk(&buffer, "ghijkl", 6) == SR_SUCCESS);
    assert(cbuf2_peek(&buffer, out, 8) == SR_SUCCESS);
    assert(!memcmp(out, "efghijkl", 8));
    assert(cbuf2_peek_rgn(&buffer, out, 2, 5) == SR_SUCCESS);
    assert(!memcmp(out, "ghijk", 5));
    assert(cbuf2_extract(&buffer, out, 5, &song) == SR_SUCCESS);
    assert(!memcmp(out, "efghi", 5));
    assert(cbuf2_fastforward(&buffer, 9) == SR_ERROR_BUFFER_EMPTY);
    assert(cbuf2_advance(&buffer, 5) == SR_SUCCESS);
    assert(cbuf2_peek(&buffer, out, 3) == SR_SUCCESS);
    assert(!memcmp(out, "jkl", 3));
    assert(cbuf2_fastforward(&buffer, 3) == SR_SUCCESS);
    assert(cbuf2_get_free(&buffer) == 8);
    cbuf2_destroy(&buffer);
}

static void test_metadata(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};

    init_metadata_parser(&rmi, NULL);
    strcpy(track.raw_metadata, "K\xc3\xb6nig - Lied");
    parse_metadata(&rmi, &track);
    assert(track.have_track_info && track.save_track);
    assert(!strcmp(track.artist, "K\xc3\xb6nig"));
    assert(!strcmp(track.title, "Lied"));
    strcpy(track.raw_metadata, "Unknown title");
    parse_metadata(&rmi, &track);
    assert(!strcmp(track.artist, ""));
    assert(!strcmp(track.title, "Unknown title"));
    parser_free(&rmi);

    init_metadata_parser(&rmi, "/nonexistent-streamripper-test-rules");
    strcpy(track.raw_metadata, "Artist - Title");
    parse_metadata(&rmi, &track);
    assert(!strcmp(track.artist, "Artist") && !strcmp(track.title, "Title"));
    parser_free(&rmi);
}

static void test_http_header(void) {
    SR_HTTP_HEADER info;
    char request[MAX_HEADER_LEN + MAX_HOST_LEN + SR_MAX_PATH];
    char error_header[100];
    static const struct {
        int status;
        error_code expected;
    } errors[] = {{400, SR_ERROR_HTTP_400_ERROR}, {401, SR_ERROR_HTTP_401_ERROR},
                  {403, SR_ERROR_HTTP_403_ERROR}, {404, SR_ERROR_HTTP_404_ERROR},
                  {407, SR_ERROR_HTTP_407_ERROR}, {502, SR_ERROR_HTTP_502_ERROR},
                  {503, SR_ERROR_NO_ICY_CODE}};
    static const struct {
        const char *content;
        enum ContentType expected;
    } formats[] = {{"audio/aac", CONTENT_TYPE_AAC},
                   {"application/ogg", CONTENT_TYPE_OGG},
                   {"video/nsv", CONTENT_TYPE_NSV},
                   {"misc/ultravox", CONTENT_TYPE_ULTRAVOX},
                   {"audio/x-scpls", CONTENT_TYPE_PLS}};
    size_t i;
    char header[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
                    "Icy-MetaInt: 8192\r\n\r\n";
    char absent[] = "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n";
    char unterminated[] = "HTTP/1.1 200 OK\r\nIcy-Name: Short";
    char long_header[2200];

    assert(http_parse_sc_header("http://localhost/stream", header, &info) == SR_SUCCESS);
    assert(info.meta_interval == 8192);
    assert(http_parse_sc_header("http://localhost/stream", absent, &info) == SR_SUCCESS);
    assert(info.meta_interval == NO_META_INTERVAL);
    assert(http_parse_sc_header("http://localhost/stream", unterminated, &info) == SR_SUCCESS);
    assert(!strcmp(info.icy_name, "Short"));
    strcpy(long_header, "HTTP/1.1 200 OK\r\nIcy-Name: ");
    memset(long_header + strlen(long_header), 'x', 1800);
    strcpy(long_header + strlen("HTTP/1.1 200 OK\r\nIcy-Name: ") + 1800, "\r\n\r\n");
    assert(http_parse_sc_header("http://localhost/stream", long_header, &info) == SR_SUCCESS);
    assert(strlen(info.icy_name) == 1800);
    assert(http_construct_sc_request("http://user:pass@example.com:8000/radio", request,
                                     "test-agent") == SR_SUCCESS);
    assert(strstr(request, "GET /radio HTTP/1.1"));
    assert(strstr(request, "Host: example.com:8000"));
    assert(strstr(request, "Authorization: Basic dXNlcjpwYXNz"));
    assert(http_construct_page_request("http://example.com/list.m3u", request) == SR_SUCCESS);
    assert(strstr(request, "GET /list.m3u HTTP/1.0"));
    assert(strstr(request, "Host: example.com:80"));
    for (i = 0; i < G_N_ELEMENTS(errors); i++) {
        g_snprintf(error_header, sizeof(error_header), "HTTP/1.1 %d Error\r\n\r\n",
                   errors[i].status);
        assert(http_parse_sc_header("http://localhost/stream", error_header, &info) ==
               errors[i].expected);
    }
    for (i = 0; i < G_N_ELEMENTS(formats); i++) {
        g_snprintf(error_header, sizeof(error_header),
                   "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n\r\n", formats[i].content);
        assert(http_parse_sc_header("http://localhost/stream", error_header, &info) == SR_SUCCESS);
        assert(info.content_type == formats[i].expected);
    }

    {
        char icecast[] = "HTTP/1.1 200 OK\r\nServer: Icecast 2\r\n"
                         "Content-Type: audio/mpeg\r\nIcy-Br: 128\r\n"
                         "Icy-MetaInt: nonsense\r\n\r\n";
        char old_icecast[] = "ICY 200 OK\r\nicecast version 1.3<\r\n"
                             "x-audiocast-name: Station\r\n"
                             "x-audiocast-genre: Jazz\r\n"
                             "x-audiocast-bitrate: 96\r\n"
                             "x-audiocast-server-url: http://example.test/\r\n\r\n";
        char shoutcast[] = "ICY 200 OK\r\nSHOUTcast Server/1.9<\r\n\r\n";
        char apache[] = "HTTP/1.1 200 OK\r\nServer: Apache\r\n"
                        "x-audiocast-name: Test Station\r\n"
                        "x-audiocast-genre: Rock\r\n"
                        "x-audiocast-bitrate: 64\r\n"
                        "x-audiocast-server-url: http://example.test/\r\n\r\n";
        char html[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
        char unknown[] = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n\r\n";
        char redirect[] = "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\n"
                          "Location: http://example.test/stream\r\n\r\n";
        char not_http[] = "not an HTTP response\r\n\r\n";

        assert(http_parse_sc_header("http://localhost/audio.aac", icecast, &info) == SR_SUCCESS);
        assert(info.content_type == CONTENT_TYPE_AAC && info.icy_bitrate == 128);
        assert(info.meta_interval == NO_META_INTERVAL);
        assert(http_parse_sc_header("http://localhost/audio", old_icecast, &info) == SR_SUCCESS);
        assert(!strcmp(info.icy_name, "Station") && !strcmp(info.icy_genre, "Jazz"));
        assert(info.icy_bitrate == 96 && !strcmp(info.server, "icecast/1.3"));
        assert(http_parse_sc_header("http://localhost/audio", shoutcast, &info) == SR_SUCCESS);
        assert(!strcmp(info.server, "SHOUTcast/1.9"));
        assert(http_parse_sc_header("http://localhost/audio", apache, &info) == SR_SUCCESS);
        assert(!strcmp(info.icy_name, "Test Station"));
        assert(!strcmp(info.icy_genre, "Rock") && info.icy_bitrate == 64);
        assert(!strcmp(info.icy_url, "http://example.test/"));
        assert(http_parse_sc_header("http://localhost/", html, &info) ==
               SR_ERROR_NO_RESPONSE_HEADER);
        assert(http_parse_sc_header("http://localhost/audio.ogg", unknown, &info) == SR_SUCCESS &&
               info.content_type == CONTENT_TYPE_OGG);
        assert(http_parse_sc_header("http://localhost/", redirect, &info) == SR_SUCCESS);
        assert(!strcmp(info.http_location, "http://example.test/stream"));
        assert(http_parse_sc_header("http://localhost/", not_http, &info) ==
               SR_ERROR_NO_RESPONSE_HEADER);
        assert(http_parse_sc_header("http://localhost/", NULL, &info) == SR_ERROR_INVALID_PARAM);
        assert(http_construct_sc_request("http://us%65r:p%40ss@example.com/", request, "") ==
               SR_SUCCESS);
        assert(strstr(request, "Authorization: Basic dXNlcjpwQHNz"));
        assert(http_construct_sc_request("http://a:bc@example.com/", request, "") == SR_SUCCESS);
        assert(strstr(request, "Authorization: Basic YTpiYw=="));
        assert(http_construct_sc_request("http://a:bcd@example.com/", request, "") == SR_SUCCESS);
        assert(strstr(request, "Authorization: Basic YTpiY2Q="));
        {
            /* Long credentials must stay on one header line */
            const char *user =
                "uuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuuu";
            char long_url[256];
            gchar *credentials = g_strdup_printf("%s:b", user);
            gchar *encoded = g_base64_encode((const guchar *)credentials, strlen(credentials));
            gchar *expected = g_strdup_printf("Authorization: Basic %s\r\n", encoded);
            snprintf(long_url, sizeof(long_url), "http://%s:b@example.com/", user);
            assert(strlen(credentials) > 54);
            assert(http_construct_sc_request(long_url, request, "") == SR_SUCCESS);
            assert(strstr(request, expected));
            g_free(expected);
            g_free(encoded);
            g_free(credentials);
        }
        assert(http_construct_sc_request("http://example.com:0/", request, "") ==
               SR_ERROR_PARSE_FAILURE);
        assert(http_construct_sc_request("http://user@example.com/", request, "") == SR_SUCCESS);
        assert(!strstr(request, "Authorization:"));
        assert(http_construct_sc_request("http://:pass@example.com/", request, "") ==
               SR_ERROR_PARSE_FAILURE);
        assert(http_construct_page_request("http://example.com:0/", request) ==
               SR_ERROR_PARSE_FAILURE);
        assert(http_parse_sc_header("http://example.com:0/", header, &info) ==
               SR_ERROR_PARSE_FAILURE);
        assert(http_parse_sc_header("http://example.com/", header, NULL) == SR_ERROR_INVALID_PARAM);
        assert(http_parse_sc_header("http://example.com/audio.nsv", unknown, &info) == SR_SUCCESS &&
               info.content_type == CONTENT_TYPE_NSV);
        assert(http_parse_sc_header("http://example.com/list.m3u", unknown, &info) == SR_SUCCESS &&
               info.content_type == CONTENT_TYPE_M3U);
        assert(http_parse_sc_header("http://example.com/audio.mp3", unknown, &info) == SR_SUCCESS &&
               info.content_type == CONTENT_TYPE_MP3);
        assert(http_parse_sc_header("http://example.com/list.pls", unknown, &info) == SR_SUCCESS &&
               info.content_type == CONTENT_TYPE_PLS);
    }
}

static void test_socket_timeout_and_abort(void) {
    RIP_MANAGER_INFO rmi = {0};
    STREAM_PREFS prefs = {0};
    HSOCKET handle = {0};
    SR_HTTP_HEADER info;
    struct sockaddr_in address = {0};
    socklen_t address_len = sizeof(address);
    int pair[2];
    int bound;
    char buffer[8];
    size_t received = 1;

    assert(pipe(rmi.abort_pipe) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    handle.s = pair[0];
    assert(socklib_recvall(&rmi, &handle, buffer, sizeof(buffer), 1, NULL) == SR_ERROR_TIMEOUT);
    assert(write(rmi.abort_pipe[1], "x", 1) == 1);
    assert(socklib_recvall(&rmi, &handle, buffer, sizeof(buffer), 1, NULL) ==
           SR_ERROR_ABORT_PIPE_SIGNALLED);
    assert(read(rmi.abort_pipe[0], buffer, 1) == 1);
    assert(close(pair[1]) == 0);
    assert(socklib_recvall(&rmi, &handle, buffer, sizeof(buffer), 0, &received) == SR_SUCCESS);
    assert(received == 0);
    socklib_close(&handle);
    assert(socklib_sendall(&handle, buffer, 1, NULL) == SR_ERROR_SOCKET_CLOSED);
    assert(socklib_read_header(&rmi, &handle, buffer, sizeof(buffer)) == SR_ERROR_SOCKET_CLOSED);
    assert(close(rmi.abort_pipe[0]) == 0);
    assert(close(rmi.abort_pipe[1]) == 0);

    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    handle.s = pair[0];
    handle.closed = false;
    assert(write(pair[1], "HTTP", 4) == 4);
    assert(shutdown(pair[1], SHUT_WR) == 0);
    assert(socklib_read_header(&rmi, &handle, buffer, sizeof(buffer)) == SR_ERROR_NO_HTTP_HEADER);
    socklib_close(&handle);
    assert(close(pair[1]) == 0);

    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    handle.s = pair[0];
    handle.closed = false;
    assert(write(pair[1], "01234567", 8) == 8);
    assert(socklib_read_header(&rmi, &handle, buffer, sizeof(buffer)) == SR_ERROR_NO_HTTP_HEADER);
    socklib_close(&handle);
    assert(close(pair[1]) == 0);

    assert(pipe(rmi.abort_pipe) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    handle.s = pair[0];
    handle.closed = false;
    assert(close(pair[0]) == 0);
    assert(socklib_recvall(&rmi, &handle, buffer, sizeof(buffer), 0, NULL) == SR_ERROR_RECV_FAILED);
    assert(socklib_recvall(&rmi, &handle, buffer, sizeof(buffer), 1, NULL) ==
           SR_ERROR_SELECT_FAILED);
    assert(socklib_sendall(&handle, buffer, 1, NULL) == SR_ERROR_SEND_FAILED);
    assert(close(pair[1]) == 0);
    assert(close(rmi.abort_pipe[0]) == 0);
    assert(close(rmi.abort_pipe[1]) == 0);
    assert(socklib_open(NULL, "localhost", 80) == SR_ERROR_INVALID_PARAM);

    bound = socket(AF_INET, SOCK_STREAM, 0);
    assert(bound >= 0);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(bound, (struct sockaddr *)&address, sizeof(address)) == 0);
    assert(getsockname(bound, (struct sockaddr *)&address, &address_len) == 0);
    assert(socklib_open(&handle, "127.0.0.1", ntohs(address.sin_port)) == SR_ERROR_CONNECT_FAILED);
    assert(socklib_open(&handle, "localhost", ntohs(address.sin_port)) == SR_ERROR_CONNECT_FAILED);
    rmi.prefs = &prefs;
    assert(http_sc_connect(&rmi, &handle, "http://example.com:0/", &info, "test") ==
           SR_ERROR_PARSE_FAILURE);
    {
        char url[128];
        g_snprintf(url, sizeof(url), "http://127.0.0.1:%u/", ntohs(address.sin_port));
        assert(http_sc_connect(&rmi, &handle, url, &info, "test") == SR_ERROR_CONNECT_FAILED);
    }
    assert(close(bound) == 0);
}

typedef struct {
    int listener;
    unsigned short port;
} TestHttpServer;

static gpointer serve_http_playlists(gpointer data) {
    TestHttpServer *server = data;
    int i;

    for (i = 0; i < 21; i++) {
        char request[4096] = {0};
        char response[4096], body[1024] = "";
        const char *content_type = "audio/mpeg";
        const char *status = "200 OK";
        int client = accept(server->listener, NULL, NULL);
        ssize_t used = 0;
        gsize length;

        assert(client >= 0);
        while (used < (ssize_t)sizeof(request) - 1 && !strstr(request, "\r\n\r\n")) {
            ssize_t n = recv(client, request + used, sizeof(request) - 1 - used, 0);
            assert(n > 0);
            used += n;
            request[used] = 0;
        }
        if (strstr(request, "GET /incomplete ")) {
            assert(send(client, "HTTP/1.1 200", 12, 0) == 12);
            assert(close(client) == 0);
            continue;
        } else if (strstr(request, "GET /station.pls ")) {
            content_type = "audio/x-scpls";
            g_snprintf(body, sizeof(body),
                       "[playlist]\nFile1=http://127.0.0.1:%u/stream\n"
                       "Title1=(#1 - 2/10) Station\n",
                       server->port);
        } else if (strstr(request, "GET /station.m3u ")) {
            content_type = "application/octet-stream";
            g_snprintf(body, sizeof(body), "#EXTM3U\nhttp://127.0.0.1:%u/stream\n", server->port);
        } else if (strstr(request, "GET /bad.pls ")) {
            content_type = "audio/x-scpls";
            strcpy(body, "[playlist]\n");
        } else if (strstr(request, "GET /bad.m3u ")) {
            content_type = "application/octet-stream";
            strcpy(body, "#EXTM3U\n");
        } else if (strstr(request, "GET /empty.pls ")) {
            content_type = "audio/x-scpls";
        } else if (strstr(request, "GET /empty.m3u ")) {
            content_type = "application/octet-stream";
        } else if (strstr(request, "GET /no-title.pls ")) {
            content_type = "audio/x-scpls";
            g_snprintf(body, sizeof(body), "[playlist]\nFile1=http://127.0.0.1:%u/stream\n",
                       server->port);
        } else if (strstr(request, "GET /bad-title.pls ")) {
            content_type = "audio/x-scpls";
            g_snprintf(body, sizeof(body),
                       "[playlist]\nFile1=http://127.0.0.1:%u/stream\n"
                       "Title1=Station\n",
                       server->port);
        } else if (strstr(request, "GET /local.m3u ")) {
            content_type = "application/octet-stream";
            g_snprintf(body, sizeof(body), "#EXTM3U\nlocal.mp3\nhttp://127.0.0.1:%u/stream\n",
                       server->port);
        } else if (strstr(request, "GET /missing ")) {
            status = "404 Not Found";
        } else if (strstr(request, "GET /unauthorized ")) {
            status = "401 Unauthorized";
        } else {
            assert(strstr(request, "GET /stream "));
        }
        g_snprintf(response, sizeof(response),
                   "HTTP/1.1 %s\r\nContent-Type: %s\r\n"
                   "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                   status, content_type, strlen(body), body);
        length = strlen(response);
        for (used = 0; used < (ssize_t)length;) {
            ssize_t n = send(client, response + used, length - used, 0);
            assert(n > 0);
            used += n;
        }
        assert(close(client) == 0);
    }
    return NULL;
}

static void test_http_playlists(void) {
    TestHttpServer server;
    struct sockaddr_in address = {0};
    socklen_t address_len = sizeof(address);
    RIP_MANAGER_INFO rmi = {0};
    STREAM_PREFS prefs = {0};
    HSOCKET socket_handle;
    SR_HTTP_HEADER info;
    GThread *thread;
    char url[128];
    static const struct {
        const char *path;
        error_code result;
    } cases[] = {{"station.pls", SR_SUCCESS},
                 {"station.m3u", SR_SUCCESS},
                 {"no-title.pls", SR_SUCCESS},
                 {"bad-title.pls", SR_SUCCESS},
                 {"local.m3u", SR_SUCCESS},
                 {"bad.pls", SR_ERROR_CANT_PARSE_PLS},
                 {"bad.m3u", SR_ERROR_CANT_PARSE_M3U},
                 {"empty.pls", SR_ERROR_CANT_PARSE_PLS},
                 {"empty.m3u", SR_ERROR_CANT_PARSE_M3U},
                 {"incomplete", SR_ERROR_NO_HTTP_HEADER},
                 {"missing", SR_ERROR_HTTP_404_ERROR},
                 {"unauthorized", SR_ERROR_HTTP_401_ERROR}};
    size_t i;

    server.listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(server.listener >= 0);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(server.listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    assert(getsockname(server.listener, (struct sockaddr *)&address, &address_len) == 0);
    server.port = ntohs(address.sin_port);
    assert(listen(server.listener, 4) == 0);
    assert(pipe(rmi.abort_pipe) == 0);
    prefs.timeout = 2;
    rmi.prefs = &prefs;
    thread = g_thread_new("http-test", serve_http_playlists, &server);
    for (i = 0; i < G_N_ELEMENTS(cases); i++) {
        g_snprintf(url, sizeof(url), "http://127.0.0.1:%u/%s", server.port, cases[i].path);
        assert(http_sc_connect(&rmi, &socket_handle, url, &info, "test") == cases[i].result);
        if (cases[i].result == SR_SUCCESS)
            assert(info.content_type == CONTENT_TYPE_MP3);
        socklib_close(&socket_handle);
    }
    {
        FFmpegStream *stream = NULL;
        FFmpegStreamConfig config = {0};
        FFmpegStreamInfo stream_info;
        static const struct {
            const char *path;
            error_code result;
        } failures[] = {{"missing", SR_ERROR_HTTP_404_ERROR},
                        {"unauthorized", SR_ERROR_HTTP_401_ERROR}};
        config.abort_fd = -1;
        config.timeout_ms = 2000;
        for (i = 0; i < G_N_ELEMENTS(failures); i++) {
            g_snprintf(url, sizeof(url), "http://127.0.0.1:%u/%s", server.port, failures[i].path);
            config.url = url;
            assert(ffmpeg_stream_open(&stream, &config, &stream_info) == failures[i].result);
            assert(!stream);
        }
    }
    g_thread_join(thread);
    assert(close(rmi.abort_pipe[0]) == 0);
    assert(close(rmi.abort_pipe[1]) == 0);
    assert(close(server.listener) == 0);
}

static void test_custom_rules(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *path = NULL;
    int fd = g_file_open_tmp("streamripper-rules-XXXXXX", &path, NULL);
    const char rules[] = "# test rules\ns/UNMATCHED/replacement/gi\n"
                         "m/^skip/e\nm/advertisement/x\n"
                         "m/^([^,]+), (.+)$/A1T2\n";

    assert(fd >= 0);
    assert(write(fd, rules, sizeof(rules) - 1) == sizeof(rules) - 1);
    assert(close(fd) == 0);
    init_metadata_parser(&rmi, path);
    strcpy(track.raw_metadata, "Artist, Title");
    parse_metadata(&rmi, &track);
    assert(!strcmp(track.artist, "Artist"));
    assert(!strcmp(track.title, "Title"));
    assert(track.save_track);
    strcpy(track.raw_metadata, "skip this track");
    parse_metadata(&rmi, &track);
    assert(!track.have_track_info && !track.save_track);
    strcpy(track.raw_metadata, "advertisement");
    parse_metadata(&rmi, &track);
    assert(!track.save_track);
    parser_free(&rmi);
    assert(g_remove(path) == 0);
    g_free(path);
}

static void test_parser_substitution(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *path = NULL;
    int fd = g_file_open_tmp("streamripper-substitution-XXXXXX", &path, NULL);
    const char rules[] = "s/foo/bar/\n";
    static const struct {
        const char *input;
        const char *expected;
    } cases[] = {{"prefix foo suffix", "prefix bar suffix"},
                 {"foo suffix", "bar suffix"},
                 {"prefix foo", "prefix bar"},
                 {"unchanged", "unchanged"}};
    size_t i;

    assert(fd >= 0);
    assert(write(fd, rules, sizeof(rules) - 1) == sizeof(rules) - 1);
    assert(close(fd) == 0);
    init_metadata_parser(&rmi, path);
    for (i = 0; i < G_N_ELEMENTS(cases); i++) {
        strcpy(track.raw_metadata, cases[i].input);
        parse_metadata(&rmi, &track);
        assert(track.have_track_info);
        assert(!strcmp(track.title, cases[i].expected));
    }
    parser_free(&rmi);
    assert(g_remove(path) == 0);
    g_free(path);
}

static void test_parser_rule_validation(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *path = NULL;
    int fd = g_file_open_tmp("streamripper-rule-validation-XXXXXX", &path, NULL);
    const char rules[] = "  \n!bad command\nm-not-a-rule\nm/unterminated\n"
                         "s/match/unterminated\n"
                         "m/x/z\nm/x/A99\nm/[bad/\n"
                         "m/^keep/s\nm/advertisement/x\n"
                         "m/^([^|]+)\\|([^|]+)\\|([^|]+)\\|([0-9]+)\\|([0-9]+)$/A1T2C3N4Y5\n";

    assert(fd >= 0);
    assert(write(fd, rules, sizeof(rules) - 1) == sizeof(rules) - 1);
    assert(close(fd) == 0);
    init_metadata_parser(&rmi, path);
    strcpy(track.raw_metadata, "keepArtist|Title|Album|3|2024");
    parse_metadata(&rmi, &track);
    assert(track.have_track_info && track.save_track);
    assert(!strcmp(track.artist, "keepArtist"));
    assert(!strcmp(track.title, "Title") && !strcmp(track.album, "Album"));
    assert(!strcmp(track.track_p, "3") && !strcmp(track.year, "2024"));
    strcpy(track.raw_metadata, "advertisement|Title|Album|3|2024");
    parse_metadata(&rmi, &track);
    assert(!track.save_track);
    parser_free(&rmi);
    assert(g_file_set_contents(path, "m/unfinished", -1, NULL));
    init_metadata_parser(&rmi, path);
    strcpy(track.raw_metadata, "Unmatched");
    parse_metadata(&rmi, &track);
    assert(!strcmp(track.title, "Unmatched"));
    parser_free(&rmi);
    parser_free(&rmi);
    assert(g_remove(path) == 0);
    g_free(path);
}

static void test_output_files(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-files-XXXXXX", NULL);
    gchar *contents = NULL;
    gchar *version;
    gchar *incomplete_dir;
    gchar output[SR_MAX_PATH];
    gsize length;

    assert(dir);
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "%A - %T", "",
                        false, "Station") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "previous contents", 17) == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "new", 3) == SR_SUCCESS);
    assert(g_file_get_contents(rmi.filelib_info.m_incomplete_filename, &contents, &length, NULL));
    assert(length == 3 && !memcmp(contents, "new", 3));
    g_free(contents);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "first", 5) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_file_get_contents(output, &contents, &length, NULL));
    assert(length == 5 && !memcmp(contents, "first", 5));
    g_free(contents);

    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "new", 3) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_NEVER, true, output) == SR_SUCCESS);
    assert(g_file_get_contents(output, &contents, &length, NULL));
    assert(length == 5 && !memcmp(contents, "first", 5));
    g_free(contents);
    assert(g_remove(rmi.filelib_info.m_incomplete_filename) == 0);

    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "newer!", 6) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_LARGER, false, output) == SR_SUCCESS);
    assert(g_file_get_contents(output, &contents, &length, NULL));
    assert(length == 6 && !memcmp(contents, "newer!", 6));
    g_free(contents);

    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "equal?", 6) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_LARGER, false, output) == SR_SUCCESS);
    assert(g_file_get_contents(output, &contents, &length, NULL));
    assert(length == 6 && !memcmp(contents, "newer!", 6));
    g_free(contents);
    assert(g_remove(rmi.filelib_info.m_incomplete_filename) == 0);

    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "tiny", 4) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_LARGER, false, output) == SR_SUCCESS);
    assert(g_file_get_contents(output, &contents, &length, NULL));
    assert(length == 6 && !memcmp(contents, "newer!", 6));
    g_free(contents);
    assert(g_remove(rmi.filelib_info.m_incomplete_filename) == 0);

    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "version", 7) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_VERSION, false, output) == SR_SUCCESS);
    version = g_build_filename(dir, "Artist - Title (1).mp3", NULL);
    assert(g_file_get_contents(version, &contents, &length, NULL));
    assert(length == 6 && !memcmp(contents, "newer!", 6));
    g_free(contents);
    filelib_shutdown(&rmi);
    assert(g_remove(version) == 0);
    assert(g_remove(output) == 0);
    incomplete_dir = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(version);
    g_free(dir);
}

static void test_incomplete_cleanup(void) {
    RIP_MANAGER_INFO active = {0}, cleaner = {0};
    STREAM_PREFS prefs = {0};
    gchar *dir = g_dir_make_tmp("streamripper-cleanup-XXXXXX", NULL);
    gchar *incomplete = g_build_filename(dir, "incomplete", NULL);
    gchar *old = g_build_filename(incomplete, "old.mp3", NULL);
    gchar *recent = g_build_filename(incomplete, "recent.ogg", NULL);
    gchar *pending = g_build_filename(incomplete, ".streamripper-pending-test.mp3", NULL);
    gchar *other = g_build_filename(incomplete, "notes.txt", NULL);
    gchar *link = g_build_filename(incomplete, "link.mp3", NULL);
    gchar *nested = g_build_filename(incomplete, "nested.mp3", NULL);
    struct timespec times[2];

    assert(dir && g_mkdir(incomplete, 0700) == 0);
    assert(g_file_set_contents(old, "old", -1, NULL));
    assert(g_file_set_contents(recent, "recent", -1, NULL));
    assert(g_file_set_contents(pending, "pending", -1, NULL));
    assert(g_file_set_contents(other, "notes", -1, NULL));
    assert(symlink(old, link) == 0);
    assert(g_mkdir(nested, 0700) == 0);
    times[0].tv_sec = times[1].tv_sec = time(NULL) - 8 * 86400 - 60;
    times[0].tv_nsec = times[1].tv_nsec = 0;
    assert(utimensat(AT_FDCWD, old, times, 0) == 0);
    assert(utimensat(AT_FDCWD, pending, times, 0) == 0);
    assert(utimensat(AT_FDCWD, other, times, 0) == 0);
    times[0].tv_sec = times[1].tv_sec = time(NULL) - 8 * 86400 + 60;
    assert(utimensat(AT_FDCWD, recent, times, 0) == 0);

    assert(filelib_init(&active, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "", false,
                        "Station") == SR_SUCCESS);
    assert(g_file_test(old, G_FILE_TEST_EXISTS));
    prefs.cleanup_incomplete_days = 8;
    cleaner.prefs = &prefs;
    assert(filelib_init(&cleaner, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "",
                        false, "Station") == SR_SUCCESS);
    assert(g_file_test(old, G_FILE_TEST_EXISTS));
    filelib_shutdown(&cleaner);
    filelib_shutdown(&active);

    cleaner.cleanup_incomplete_attempted = false;
    assert(filelib_init(&cleaner, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "",
                        false, "Station") == SR_SUCCESS);
    assert(!g_file_test(old, G_FILE_TEST_EXISTS));
    assert(g_file_test(recent, G_FILE_TEST_EXISTS));
    assert(g_file_test(pending, G_FILE_TEST_EXISTS));
    assert(g_file_test(other, G_FILE_TEST_EXISTS));
    assert(g_file_test(link, G_FILE_TEST_IS_SYMLINK));
    assert(g_file_test(nested, G_FILE_TEST_IS_DIR));
    filelib_shutdown(&cleaner);

    assert(g_remove(recent) == 0 && g_remove(pending) == 0 && g_remove(other) == 0);
    assert(g_remove(link) == 0 && g_rmdir(nested) == 0);
    assert(g_rmdir(incomplete) == 0 && g_rmdir(dir) == 0);
    g_free(nested);
    g_free(link);
    g_free(other);
    g_free(pending);
    g_free(recent);
    g_free(old);
    g_free(incomplete);
    g_free(dir);
}

static void test_show_versioning(void) {
    RIP_MANAGER_INFO rmi = {0};
    gchar *dir = g_dir_make_tmp("streamripper-show-XXXXXX", NULL);
    gchar *show, *cue, *old_show, *old_cue, *second_show, *second_cue, *contents = NULL;
    gsize length;

    assert(dir);
    assert(filelib_init(&rmi, false, false, 0, false, true, CONTENT_TYPE_MP3, dir, "", "show",
                        false, "Station") == SR_SUCCESS);
    show = g_strdup(rmi.filelib_info.m_show_name);
    cue = g_strdup(rmi.filelib_info.m_cue_name);
    assert(filelib_write_show(&rmi, "audio", 5) == SR_SUCCESS);
    filelib_shutdown(&rmi);

    memset(&rmi, 0, sizeof(rmi));
    assert(filelib_init(&rmi, false, false, 0, false, true, CONTENT_TYPE_MP3, dir, "", "show",
                        false, "Station") == SR_SUCCESS);
    filelib_shutdown(&rmi);
    old_show = g_build_filename(dir, "show (1).mp3", NULL);
    old_cue = g_build_filename(dir, "show (1).cue", NULL);
    assert(g_file_get_contents(old_show, &contents, &length, NULL));
    assert(length == 5 && !memcmp(contents, "audio", 5));
    g_free(contents);
    assert(g_file_get_contents(old_cue, &contents, &length, NULL));
    assert(strstr(contents, "FILE \"show (1).mp3\" MP3"));
    g_free(contents);

    memset(&rmi, 0, sizeof(rmi));
    assert(filelib_init(&rmi, false, false, 0, false, true, CONTENT_TYPE_MP3, dir, "", "show.mp3",
                        false, "Station") == SR_SUCCESS);
    filelib_shutdown(&rmi);
    second_show = g_build_filename(dir, "show (2).mp3", NULL);
    second_cue = g_build_filename(dir, "show (2).cue", NULL);
    assert(g_file_test(second_show, G_FILE_TEST_EXISTS));
    assert(g_file_get_contents(second_cue, &contents, &length, NULL));
    assert(strstr(contents, "FILE \"show (2).mp3\" MP3"));
    g_free(contents);
    assert(g_remove(show) == 0);
    assert(g_remove(cue) == 0);
    assert(g_remove(old_show) == 0);
    assert(g_remove(old_cue) == 0);
    assert(g_remove(second_show) == 0);
    assert(g_remove(second_cue) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(show);
    g_free(cue);
    g_free(old_show);
    g_free(old_cue);
    g_free(second_show);
    g_free(second_cue);
    g_free(dir);
}

static void test_output_errors(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-output-errors-XXXXXX", NULL);
    gchar *show, *cue;

    assert(dir);
    assert(filelib_init(&rmi, false, false, 0, false, true, CONTENT_TYPE_MP3, dir, "", "show",
                        false, "Station") == SR_SUCCESS);
    show = g_strdup(rmi.filelib_info.m_show_name);
    cue = g_strdup(rmi.filelib_info.m_cue_name);
    assert(close(rmi.filelib_info.m_cue_file) == 0);
    rmi.filelib_info.m_cue_file = -1;
    assert(filelib_write_cue(&rmi, &track, 0) == SR_ERROR_CANT_WRITE_TO_FILE);
    assert(rmi.filelib_info.m_track_no == 1);
    filelib_shutdown(&rmi);
    assert(g_remove(show) == 0);
    assert(g_remove(cue) == 0);

    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_UNKNOWN, dir, "", "",
                        false, "Station") == SR_ERROR_PROGRAM_ERROR);

    assert(filelib_init(&rmi, false, false, 0, false, false, CONTENT_TYPE_OGG, dir, "", "", false,
                        "Station") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, NULL) == SR_SUCCESS);
    assert(filelib_write_show(&rmi, "data", 4) == SR_SUCCESS);
    assert(filelib_write_cue(&rmi, &track, 0) == SR_SUCCESS);
    filelib_shutdown(&rmi);

    rmi.http_info.content_type = CONTENT_TYPE_OGG;
    assert(filelib_init(&rmi, false, false, 0, false, true, CONTENT_TYPE_OGG, dir, "", "ogg-show",
                        false, "Station") == SR_SUCCESS);
    show = g_realloc(show, strlen(rmi.filelib_info.m_show_name) + 1);
    strcpy(show, rmi.filelib_info.m_show_name);
    assert(rmi.filelib_info.m_cue_file == -1);
    assert(close(rmi.filelib_info.m_show_file) == 0);
    rmi.filelib_info.m_show_file = open("/dev/full", O_WRONLY);
    assert(rmi.filelib_info.m_show_file >= 0);
    assert(filelib_write_show(&rmi, "audio", 5) == SR_ERROR_CANT_WRITE_TO_FILE);
    assert(filelib_write_show(&rmi, "audio", 5) == SR_SUCCESS);
    filelib_shutdown(&rmi);
    assert(g_remove(show) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(show);
    g_free(cue);
    g_free(dir);
}

static void test_sequence_and_incomplete(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-sequence-XXXXXX", NULL);
    gchar *existing, *backup, *incomplete_dir;
    gchar output[SR_MAX_PATH];

    assert(dir);
    existing = g_build_filename(dir, "0004 - earlier.mp3", NULL);
    assert(g_file_set_contents(existing, "old", -1, NULL));
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    assert(filelib_init(&rmi, true, true, -1, true, false, CONTENT_TYPE_MP3, dir, "%q - %A - %T",
                        "", false, "Station") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "old", 3) == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    backup = g_build_filename(dir, "incomplete", "Artist - Title (1).mp3", NULL);
    assert(g_file_test(backup, G_FILE_TEST_EXISTS));
    assert(filelib_write_track(&rmi, "new", 3) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_NEVER, false, output) == SR_SUCCESS);
    assert(g_str_has_suffix(output, "0005 - Artist - Title.mp3"));
    filelib_shutdown(&rmi);
    assert(g_remove(backup) == 0);
    assert(g_remove(output) == 0);
    assert(g_remove(existing) == 0);
    incomplete_dir = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(backup);
    g_free(existing);
    g_free(dir);
}

static void test_output_pattern(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-pattern-XXXXXX", NULL);
    gchar *station_dir, *incomplete_dir;
    gchar output[SR_MAX_PATH];

    assert(dir);
    strcpy(track.artist, ".Art/ist");
    strcpy(track.title, "Title?");
    strcpy(track.album, "Album:1");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_AAC, dir,
                        "%S/%5q-%a-%A-%%-%T", "", false, "Station...") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "data", 4) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_str_has_suffix(output, "/Station/0005-Album-1-Art-ist-%-Title-.aac"));
    assert(g_file_test(output, G_FILE_TEST_EXISTS));
    filelib_shutdown(&rmi);
    assert(g_remove(output) == 0);
    station_dir = g_build_filename(dir, "Station", NULL);
    incomplete_dir = g_build_filename(station_dir, "incomplete", NULL);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(station_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(station_dir);
    g_free(dir);
}

static void test_error_messages(void) {
    int code;

    assert(SR_SUCCESS == 0);
    for (code = 0; code < SR_ERROR_COUNT; code++)
        assert(strcmp(errors_get_string((error_code)code), "Unknown error") != 0);
    assert(!strcmp(errors_get_string(SR_ERROR_COUNT), "Unknown error"));
    assert(!strcmp(errors_get_string((error_code)-1), "Unknown error"));
}

static void test_long_output_directory(void) {
    RIP_MANAGER_INFO rmi = {0};
    gchar long_dir[SR_MAX_PATH];

    /* "incomplete/" would not fit after this directory */
    memset(long_dir, 'a', sizeof(long_dir));
    long_dir[0] = '/';
    long_dir[SR_MAX_PATH - 8] = '\0';
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, long_dir, "", "",
                        false, "Station") == SR_ERROR_DIR_PATH_TOO_LONG);
}

static void test_absolute_date_pattern(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-date-XXXXXX", NULL);
    gchar *pattern = g_build_filename(dir, "%S", "%D_%d_%S-%A-%T", NULL);
    gchar *station_dir = g_build_filename(dir, "Station", NULL);
    gchar *incomplete_dir = g_build_filename(station_dir, "incomplete", NULL);
    gchar *unused_dir = g_build_filename(dir, "unused", NULL);
    gchar output[SR_MAX_PATH];

    assert(dir);
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, unused_dir, pattern,
                        "", true, "Station") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "audio", 5) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_str_has_prefix(output, station_dir));
    assert(strstr(output, rmi.filelib_info.m_session_datebuf));
    assert(g_str_has_suffix(output, "_Station-Artist-Title.mp3"));
    assert(!g_file_test(unused_dir, G_FILE_TEST_EXISTS));
    filelib_shutdown(&rmi);
    assert(g_remove(output) == 0);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(station_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(unused_dir);
    g_free(station_dir);
    g_free(pattern);
    g_free(dir);
}

static void test_literal_output_pattern(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-literal-pattern-XXXXXX", NULL);
    gchar *incomplete_dir;
    gchar output[SR_MAX_PATH];

    assert(dir);
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "%A-%7x-%Z-%%-%",
                        "", false, "Station") == SR_SUCCESS);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "data", 4) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_str_has_suffix(output, "/Artist-%7x-%Z-%-%.mp3"));
    filelib_shutdown(&rmi);
    assert(g_remove(output) == 0);
    incomplete_dir = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(dir);
}

static void test_directory_patterns(void) {
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-directory-pattern-XXXXXX", NULL);
    gchar *literal, *station, *dated, *incomplete;
    gchar output[SR_MAX_PATH];

    assert(dir);
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir,
                        "%Z%%/%S/%d/%A - %T", "", false, "Station") == SR_SUCCESS);
    literal = g_build_filename(dir, "%Z%", NULL);
    station = g_build_filename(literal, "Station", NULL);
    dated = g_build_filename(station, rmi.filelib_info.m_session_datebuf, NULL);
    incomplete = g_build_filename(dated, "incomplete", NULL);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, "data", 4) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_str_has_prefix(output, dated));
    assert(g_str_has_suffix(output, "/Artist - Title.mp3"));
    filelib_shutdown(&rmi);
    assert(g_remove(output) == 0);
    assert(g_rmdir(incomplete) == 0);
    assert(g_rmdir(dated) == 0);
    assert(g_rmdir(station) == 0);
    assert(g_rmdir(literal) == 0);
    g_free(incomplete);
    g_free(dated);
    g_free(station);
    g_free(literal);

    memset(&rmi, 0, sizeof(rmi));
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "literal%", "",
                        false, "Station") == SR_SUCCESS);
    literal = g_build_filename(dir, "literal%", NULL);
    incomplete = g_build_filename(literal, "incomplete", NULL);
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
    assert(g_str_has_prefix(output, literal));
    assert(g_str_has_suffix(output, "/Artist - Title.mp3"));
    filelib_shutdown(&rmi);
    assert(g_remove(output) == 0);
    assert(g_rmdir(incomplete) == 0);
    assert(g_rmdir(literal) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete);
    g_free(literal);
    g_free(dir);
}

static void test_counted_nsv_output(void) {
    const enum ContentType types[] = {CONTENT_TYPE_NSV, CONTENT_TYPE_ULTRAVOX};
    size_t i;

    for (i = 0; i < G_N_ELEMENTS(types); i++) {
        RIP_MANAGER_INFO rmi = {0};
        TRACK_INFO track = {0};
        gchar *dir = g_dir_make_tmp("streamripper-counted-XXXXXX", NULL);
        gchar *incomplete;
        gchar output[SR_MAX_PATH];

        assert(dir);
        strcpy(track.artist, "Artist");
        strcpy(track.title, "Title");
        assert(filelib_init(&rmi, true, true, 12, false, false, types[i], dir, "", "", false,
                            "Station") == SR_SUCCESS);
        assert(filelib_start(&rmi, &track) == SR_SUCCESS);
        assert(filelib_end(&rmi, &track, OVERWRITE_ALWAYS, false, output) == SR_SUCCESS);
        assert(g_str_has_suffix(output, "/0012_Artist - Title.nsv"));
        filelib_shutdown(&rmi);
        incomplete = g_build_filename(dir, "incomplete", NULL);
        assert(g_remove(output) == 0);
        assert(g_rmdir(incomplete) == 0);
        assert(g_rmdir(dir) == 0);
        g_free(incomplete);
        g_free(dir);
    }
}

static char completed_path[SR_MAX_PATH];
static GAsyncQueue *done_events;

static void record_track_event(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data) {
    (void)rmi;
    if (message == RM_TRACK_DONE)
        g_strlcpy(completed_path, data, sizeof(completed_path));
}

static void record_done_event(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data) {
    (void)rmi;
    (void)data;
    if (message == RM_DONE)
        g_async_queue_push(done_events, GINT_TO_POINTER(1));
}

static void test_manager_shutdown_after_failure(void) {
    RIP_MANAGER_INFO *rmi = NULL;
    STREAM_PREFS prefs = {0};
    int read_fd, write_fd;

    done_events = g_async_queue_new();
    strcpy(prefs.url, "/nonexistent-streamripper-test-input");
    assert(rip_manager_start(NULL, &prefs, record_done_event) == SR_ERROR_INVALID_PARAM);
    assert(rip_manager_start(&rmi, NULL, record_done_event) == SR_ERROR_INVALID_PARAM);
    fail_pipe = 1;
    assert(rip_manager_start(&rmi, &prefs, record_done_event) == SR_ERROR_CREATE_PIPE_FAILED);
    assert(!rmi && !fail_pipe);
    assert(rip_manager_start(&rmi, &prefs, record_done_event) == SR_SUCCESS);
    assert(g_async_queue_timeout_pop(done_events, 10 * G_USEC_PER_SEC));
    read_fd = rmi->abort_pipe[0];
    write_fd = rmi->abort_pipe[1];
    rip_manager_stop(rmi);
    assert(!rmi->hthread_ripper && !rmi->parse_rules);
    assert(fcntl(read_fd, F_GETFD) == -1 && errno == EBADF);
    assert(fcntl(write_fd, F_GETFD) == -1 && errno == EBADF);
    rip_manager_stop(rmi);
    free(rmi);
    g_async_queue_unref(done_events);
    done_events = NULL;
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
        rmi.stream_sock.s = pair[0];
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.http_bitrate = 128;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi, NULL);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        assert(write(pair[1], "12345678", 8) == 8);
        assert(write(pair[1], &length, 1) == 1);
        assert(write(pair[1], metadata, sizeof(metadata)) == sizeof(metadata));
        assert(ripstream_rip(&rmi) == SR_SUCCESS);
        assert(!strcmp(rmi.current_track.artist, "Artist"));
        assert(!strcmp(rmi.current_track.title, "Songxxxxxx"));
        ripstream_clear(&rmi);
        parser_free(&rmi);
        assert(close(pair[0]) == 0 && close(pair[1]) == 0);
    }

    for (i = 0; i < G_N_ELEMENTS(titles); i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        char metadata[32] = {0};
        unsigned char length = sizeof(metadata) / 16;
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        rmi.stream_sock.s = pair[0];
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.http_bitrate = 128;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi, NULL);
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
        assert(close(pair[0]) == 0);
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
        rmi.stream_sock.s = pair[0];
        rmi.meta_interval = 8;
        rmi.http_info.content_type = CONTENT_TYPE_MP3;
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi, NULL);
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
        assert(close(pair[0]) == 0);
        assert(close(pair[1]) == 0);
    }

    for (i = 0; i < 3; i++) {
        RIP_MANAGER_INFO rmi = {0};
        STREAM_PREFS prefs = {0};
        unsigned char length = i == 0 ? 255 : 1;
        int pair[2];

        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        rmi.stream_sock.s = pair[0];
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
        assert(close(pair[0]) == 0);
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
        rmi.stream_sock.s = pair[0];
        rmi.meta_interval = NO_META_INTERVAL;
        rmi.http_info.content_type = types[i];
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        init_metadata_parser(&rmi, NULL);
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
        assert(close(pair[0]) == 0);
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
        rmi.stream_sock.s = pair[0];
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
        init_metadata_parser(&rmi, NULL);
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
        assert(close(pair[0]) == 0 && close(pair[1]) == 0);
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
        rmi.stream_sock.s = pair[0];
        rmi.meta_interval = NO_META_INTERVAL;
        rmi.http_info.content_type = types[i];
        rmi.find_silence = -1;
        rmi.prefs = &prefs;
        rmi.status_callback = record_track_event;
        rmi.filelib_info.m_do_show = true;
        rmi.filelib_info.m_cue_file = -1;
        rmi.filelib_info.m_show_file = open(i == 2 ? "/dev/null" : "/dev/full", O_WRONLY);
        assert(rmi.filelib_info.m_show_file >= 0);
        init_metadata_parser(&rmi, NULL);
        assert(ripstream_init(&rmi) == SR_SUCCESS);
        assert(write(pair[1], audio, sizeof(audio)) == sizeof(audio));
        assert(ripstream_rip(&rmi) == SR_ERROR_CANT_WRITE_TO_FILE);
        assert(i == 2 || !rmi.filelib_info.m_do_show);
        ripstream_clear(&rmi);
        parser_free(&rmi);
        assert(close(rmi.filelib_info.m_show_file) == 0);
        assert(close(pair[0]) == 0);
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
    rmi.stream_sock.s = pair[0];
    rmi.meta_interval = NO_META_INTERVAL;
    rmi.http_info.content_type = CONTENT_TYPE_MP3;
    rmi.find_silence = -1;
    rmi.prefs = &prefs;
    rmi.status_callback = record_track_event;
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "", "", false,
                        "Station") == SR_SUCCESS);
    incomplete = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete) == 0);
    init_metadata_parser(&rmi, NULL);
    assert(ripstream_init(&rmi) == SR_SUCCESS);
    assert(write(pair[1], audio, sizeof(audio)) == sizeof(audio));
    assert(ripstream_rip(&rmi) == SR_ERROR_CANT_CREATE_FILE);
    ripstream_clear(&rmi);
    parser_free(&rmi);
    filelib_shutdown(&rmi);
    assert(close(pair[0]) == 0);
    assert(close(pair[1]) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete);
    g_free(dir);
}

static void test_track_lifecycle(void) {
    RIP_MANAGER_INFO rmi = {0};
    STREAM_PREFS prefs = {0};
    TRACK_INFO track = {0};
    gchar *dir = g_dir_make_tmp("streamripper-track-XXXXXX", NULL);
    gchar *incomplete_dir;
    char buffer[8192] = {0};
    int i;

    assert(dir);
    strcpy(track.artist, "Artist");
    strcpy(track.title, "Title");
    track.save_track = true;
    prefs.flags = OPT_INDIVIDUAL_TRACKS;
    prefs.overwrite = OVERWRITE_ALWAYS;
    rmi.prefs = &prefs;
    rmi.status_callback = record_track_event;
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, dir, "%A - %T", "",
                        false, "Station") == SR_SUCCESS);
    assert(rip_manager_start_track(&rmi, &track) == SR_SUCCESS);
    for (i = 0; i < 128; i++)
        assert(rip_manager_put_data(&rmi, buffer, sizeof(buffer)) == SR_SUCCESS);
    assert(rmi.megabytes_ripped == 1 && rmi.bytes_ripped == 0);
    assert(rip_manager_end_track(&rmi, &track) == SR_SUCCESS);
    assert(g_str_has_suffix(completed_path, "/Artist - Title.mp3"));
    assert(g_file_test(completed_path, G_FILE_TEST_EXISTS));
    assert(rip_manager_put_data(&rmi, buffer, sizeof(buffer)) == SR_ERROR_CANT_WRITE_TO_FILE);
    track.save_track = false;
    assert(rip_manager_start_track(&rmi, &track) == SR_SUCCESS);
    assert(rip_manager_put_data(&rmi, buffer, sizeof(buffer)) == SR_SUCCESS);
    filelib_shutdown(&rmi);
    assert(g_remove(completed_path) == 0);
    incomplete_dir = g_build_filename(dir, "incomplete", NULL);
    assert(g_rmdir(incomplete_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(incomplete_dir);
    g_free(dir);
}

static void test_preferences(void) {
    gchar *dir = g_dir_make_tmp("streamripper-prefs-XXXXXX", NULL);
    gchar *prefs_dir = g_build_filename(dir, "streamripper", NULL);
    gchar *path = g_build_filename(prefs_dir, "streamripper.ini", NULL);
    STREAM_PREFS prefs = {0}, loaded = {0};
    gchar *contents = NULL;

    assert(dir);
    assert(g_mkdir(prefs_dir, 0700) == 0);
    assert(
        g_file_set_contents(path,
                            "[sripper]\nversion=1.63.4\n"
                            "[stream defaults]\nxs_padding_1=300\nxs_padding_2=300\n"
                            "output_dir=/tmp/default\nadd_id3=1\nadd_id3v1=1\nadd_id3v2=0\n"
                            "auto_reconnect=0\nseparate_dirs=0\nadd_numeric_prefix=1\n"
                            "add_date_stamp=1\ncheck_max_bytes=1\nkeep_incomplete=1\n"
                            "rip_single_file=1\ntruncate_incomplete_when_in_complete=1\n"
                            "rip_individual_tracks=0\nmaxMB_bytes=12\ndropcount=2\n"
                            "over_write_complete=never\n"
                            "[station]\nurl=http://example.test/stream\noutput_dir=/tmp/station\n",
                            -1, NULL));
    assert(g_setenv("XDG_CONFIG_HOME", dir, true));
    assert(prefs_load());
    prefs_get_stream_prefs(&loaded, "http://example.test/stream");
    assert(!strcmp(loaded.output_directory, "/tmp/station"));
    assert(loaded.sp_opt.xs_padding_1 == 0 && loaded.sp_opt.xs_padding_2 == 0);
    assert(GET_ADD_ID3V1(loaded.flags) && !GET_ADD_ID3V2(loaded.flags));
    assert(!GET_AUTO_RECONNECT(loaded.flags) && !GET_SEPARATE_DIRS(loaded.flags));
    assert(GET_COUNT_FILES(loaded.flags) && GET_DATE_STAMP(loaded.flags));
    assert(GET_CHECK_MAX_BYTES(loaded.flags) && GET_KEEP_INCOMPLETE(loaded.flags));
    assert(GET_SINGLE_FILE_OUTPUT(loaded.flags) && GET_TRUNCATE_DUPS(loaded.flags));
    assert(!GET_INDIVIDUAL_TRACKS(loaded.flags));
    assert(loaded.maxMB_rip_size == 12 && loaded.dropcount == 2);
    assert(loaded.overwrite == OVERWRITE_NEVER);
    prefs = loaded;
    strcpy(prefs.output_directory, "/tmp/changed");
    prefs_set_stream_prefs(&prefs, "station");
    prefs_get_stream_prefs(&loaded, "station");
    assert(!strcmp(loaded.output_directory, "/tmp/changed"));
    prefs_save();
    assert(g_file_get_contents(path, &contents, NULL, NULL));
    assert(strstr(contents, "version=1.64.5"));
    assert(strstr(contents, "output_dir=/tmp/changed"));
    g_free(contents);

    assert(g_file_set_contents(path,
                               "[sripper]\nversion=\n"
                               "[stream defaults]\ndropcount=0\nover_write_complete=larger\n"
                               "xs_padding_1=300\nxs_padding_2=300\n"
                               "auto_reconnect=1\nseparate_dirs=1\nadd_numeric_prefix=0\n"
                               "add_id3=0\nadd_date_stamp=0\ncheck_max_bytes=0\nkeep_incomplete=0\n"
                               "rip_single_file=0\ntruncate_incomplete_when_in_complete=0\n"
                               "rip_individual_tracks=1\nadd_id3v1=0\nadd_id3v2=1\n",
                               -1, NULL));
    assert(prefs_load());
    prefs_get_stream_prefs(&loaded, "stream defaults");
    assert(loaded.dropcount == 1 && loaded.overwrite == OVERWRITE_VERSION);
    assert(loaded.sp_opt.xs_padding_1 == 0 && loaded.sp_opt.xs_padding_2 == 0);
    assert(GET_AUTO_RECONNECT(loaded.flags) && GET_SEPARATE_DIRS(loaded.flags));
    assert(!GET_COUNT_FILES(loaded.flags) && !GET_DATE_STAMP(loaded.flags));
    assert(!GET_CHECK_MAX_BYTES(loaded.flags) && !GET_SINGLE_FILE_OUTPUT(loaded.flags));
    assert(!GET_TRUNCATE_DUPS(loaded.flags) && GET_INDIVIDUAL_TRACKS(loaded.flags));
    assert(!GET_ADD_ID3V1(loaded.flags) && GET_ADD_ID3V2(loaded.flags));

    assert(g_file_set_contents(path,
                               "[sripper]\nversion=1.63.4\n"
                               "[stream defaults]\ndropcount=-3\nmaxMB_bytes=-1\n"
                               "xs_padding_1=120\nxs_padding_2=450\nxs=2\n",
                               -1, NULL));
    assert(prefs_load());
    prefs_get_stream_prefs(&loaded, "http://example.test/unknown");
    assert(!strcmp(loaded.url, "http://example.test/unknown"));
    assert(loaded.dropcount == 1 && loaded.maxMB_rip_size == 0);
    assert(loaded.sp_opt.xs_padding_1 == 120 && loaded.sp_opt.xs_padding_2 == 450);
    assert(loaded.sp_opt.xs == XS_V2);
    assert(g_file_set_contents(path, "[sripper]\nversion=1.64.5\n[stream defaults]\nxs=0\n", -1,
                               NULL));
    assert(prefs_load());
    prefs_get_stream_prefs(&loaded, "http://example.test/unknown");
    assert(loaded.sp_opt.xs == XS_NONE);
    assert(g_file_set_contents(path, "[sripper]\nversion=1.64.5\n[stream defaults]\nxs=7\n", -1,
                               NULL));
    assert(prefs_load());
    prefs_get_stream_prefs(&loaded, "http://example.test/unknown");
    assert(loaded.sp_opt.xs == XS_DEFAULT);
    prefs_set_stream_prefs(&loaded, NULL);
    assert(g_remove(path) == 0);
    assert(g_rmdir(prefs_dir) == 0);
    assert(g_file_set_contents(prefs_dir, "not a directory", -1, NULL));
    prefs_save();
    assert(g_file_get_contents(prefs_dir, &contents, NULL, NULL));
    assert(!strcmp(contents, "not a directory"));
    g_free(contents);
    assert(g_remove(prefs_dir) == 0);
    assert(g_mkdir(prefs_dir, 0700) == 0);
    assert(g_mkdir(path, 0700) == 0);
    prefs_save();
    assert(g_file_test(path, G_FILE_TEST_IS_DIR));
    assert(g_rmdir(path) == 0);
    assert(g_rmdir(prefs_dir) == 0);
    assert(g_rmdir(dir) == 0);
    g_free(path);
    g_free(prefs_dir);
    g_free(dir);
}

static void test_debug_log(void) {
    gchar *dir = g_dir_make_tmp("streamripper-debug-XXXXXX", NULL);
    gchar *path = g_build_filename(dir, "debug.log", NULL);
    gchar *contents = NULL;

    assert(dir);
    debug_set_filename(path);
    debug_enable();
    debug_open();
    debug_open();
    debug_printf("debug message %d\n", 42);
    debug_close();
    debug_printf("reopened\n");
    debug_close();
    assert(g_file_get_contents(path, &contents, NULL, NULL));
    assert(strstr(contents, "debug message 42\n"));
    assert(strstr(contents, "reopened\n"));
    g_free(contents);
    assert(g_remove(path) == 0);
    assert(g_rmdir(dir) == 0);
    debug_printf("unwritable log\n");
    g_free(path);
    g_free(dir);
}

int main(void) {
    test_buffer();
    test_metadata();
    test_http_header();
    test_socket_timeout_and_abort();
    test_http_playlists();
    test_custom_rules();
    test_parser_substitution();
    test_parser_rule_validation();
    test_output_files();
    test_incomplete_cleanup();
    test_show_versioning();
    test_output_errors();
    test_sequence_and_incomplete();
    test_output_pattern();
    test_error_messages();
    test_long_output_directory();
    test_absolute_date_pattern();
    test_literal_output_pattern();
    test_directory_patterns();
    test_counted_nsv_output();
    test_raw_stream_metadata();
    test_raw_stream_without_metadata();
    test_raw_stream_split();
    test_raw_stream_write_failures();
    test_raw_stream_track_open_failure();
    test_track_lifecycle();
    test_manager_shutdown_after_failure();
    test_preferences();
    test_debug_log();
    return 0;
}

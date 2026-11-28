/* rip_manager.c
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */
/******************************************************************************
 * Rip Manager API
 *
 *   Callback Function
 *     void (*status_callback)(RIP_MANAGER_INFO* rmi,
 *                              int message, void *data));
 *   Functions
 *     void rip_manager_init (void);
 *     error_code rip_manager_start (RIP_MANAGER_INFO **rmi,
 *	  STREAM_PREFS *prefs, RIP_MANAGER_CALLBACK status_callback);
 *     void rip_manager_stop (RIP_MANAGER_INFO *rmi);
 *     void rip_manager_cleanup (void);
 *
 *****************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "errors.h"
#include "filelib.h"
#include "socklib.h"
#include "mchar.h"
#include "rip_manager.h"
#include "ripstream.h"
#include "debug.h"
#include "parse.h"
#include "http.h"
#include "ffmpeg_stream.h"

/******************************************************************************
 * Private functions
 *****************************************************************************/
static gpointer ripthread(gpointer thread_arg);
static void post_status(RIP_MANAGER_INFO *rmi, int status);

static void started_signal(RIP_MANAGER_INFO *rmi) {
    g_mutex_lock(&rmi->started_lock);
    rmi->started_signaled = TRUE;
    g_cond_broadcast(&rmi->started_cond);
    g_mutex_unlock(&rmi->started_lock);
}

static void started_wait(RIP_MANAGER_INFO *rmi) {
    g_mutex_lock(&rmi->started_lock);
    while (!rmi->started_signaled) {
        g_cond_wait(&rmi->started_cond, &rmi->started_lock);
    }
    g_mutex_unlock(&rmi->started_lock);
}
static error_code start_ripping(RIP_MANAGER_INFO *rmi);
static void close_stream_input(RIP_MANAGER_INFO *rmi);
void destroy_subsystems(RIP_MANAGER_INFO *rmi);

/******************************************************************************
 * Private Vars
 *****************************************************************************/
static const char *overwrite_opt_strings[] = {"", // UNKNOWN
                                              "always",  "never",      "larger",
                                              "version", "fingerprint"};

/******************************************************************************
 * Public functions
 *****************************************************************************/
void rip_manager_init(void) {
    errors_init();
    socklib_init();
}

/* Create a RMI structure and start the ripping thread */
error_code rip_manager_start(RIP_MANAGER_INFO **rmip, STREAM_PREFS *prefs,
                             RIP_MANAGER_CALLBACK status_callback) {
    RIP_MANAGER_INFO *rmi;
    int rc;

    if (!prefs || !rmip) {
        return SR_ERROR_INVALID_PARAM;
    }

    rmi = (*rmip) = (RIP_MANAGER_INFO *)malloc(sizeof(RIP_MANAGER_INFO));
    if (!rmi)
        return SR_ERROR_CANT_ALLOC_MEMORY;
    memset(rmi, 0, sizeof(RIP_MANAGER_INFO));
    rmi->stream_sock.s = -1;
    rmi->stream_sock.closed = TRUE;
    rmi->filelib_info.m_file = -1;
    rmi->filelib_info.m_show_file = -1;
    rmi->filelib_info.m_cue_file = -1;
    rmi->prefs = prefs;

    /* From select() man page:
       On systems that lack pselect() reliable (and more
       portable)  signal  trapping  can  be achieved using the self-pipe trick
       (where a signal handler writes a byte to a pipe whose other end is mon-
       itored by select() in the main program.
    */
    rc = pipe(rmi->abort_pipe);
    if (rc != 0) {
        free(rmi);
        *rmip = NULL;
        return SR_ERROR_CREATE_PIPE_FAILED;
    }

    rmi->status_callback = status_callback;
    rmi->bytes_ripped = 0;
    rmi->megabytes_ripped = 0;
    rmi->write_data = 1;

    /* Initialize the parsing rules */
    init_metadata_parser(rmi, prefs->rules_file);

    /* Start the ripping thread */
    debug_printf("Pre ripthread: %s\n", rmi->prefs->url);
    rmi->started = 1;
    rmi->hthread_ripper = g_thread_new("ripper", ripthread, rmi);
    return SR_SUCCESS;
}

void rip_manager_stop(RIP_MANAGER_INFO *rmi) {
    // Make sure this function isn't getting called twice
    if (!rmi->hthread_ripper) {
        debug_printf("rip_manager_stop() called while not started\n");
        return;
    }

    if (rmi->started) {
        /* Write to pipe so ripping thread will exit select() */
        debug_printf("Writing to abort_pipe.\n");
        write(rmi->abort_pipe[1], "0", 1);

        // Make sure the ripping started before we try to stop
        debug_printf("Waiting for m_started_sem...\n");
        started_wait(rmi);
        rmi->started = 0;

        /* Causes the code running in the thread to bail */
        if (!rmi->ffmpeg_stream) {
            debug_printf("Closing stream_sock...\n");
            close_stream_input(rmi);
        }
    }

    // blocks until everything is ok and closed
    debug_printf("Waiting for hthread_ripper to close...\n");
    g_thread_join(rmi->hthread_ripper);
    rmi->hthread_ripper = NULL;
    debug_printf("Destroying subsystems...\n");
    destroy_subsystems(rmi);
    debug_printf("Done with rip_manager_stop\n");

    /* Close pipes */
    debug_printf("Closing abort_pipe.\n");
    close(rmi->abort_pipe[0]);
    close(rmi->abort_pipe[1]);
    parser_free(rmi);
    g_mutex_clear(&rmi->started_lock);
    g_cond_clear(&rmi->started_cond);
}

void rip_manager_cleanup(void) {
    socklib_cleanup();
}

/******************************************************************************
 * Private functions
 *****************************************************************************/
static void post_error(RIP_MANAGER_INFO *rmi, error_code err) {
    ERROR_INFO err_info;
    err_info.error_code = err;
    strcpy(err_info.error_str, errors_get_string(err));
    debug_printf("post_error: %d %s\n", err_info.error_code, err_info.error_str);
    rmi->status_callback(rmi, RM_ERROR, &err_info);
}

static void post_status(RIP_MANAGER_INFO *rmi, int status) {
    if (status != 0)
        rmi->status = status;
    rmi->status_callback(rmi, RM_UPDATE, 0);
}

static void compose_console_string(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti) {
    g_snprintf(rmi->filename, SR_MAX_PATH, "%s - %s", ti->artist, ti->title);
}

/*
 * This is called by ripstream when we get a new track.
 * most logic is handled by filelib_start() so we just
 * make sure there are no bad characters in the name and
 * update via the callback
 */
error_code rip_manager_start_track(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti) {
    int ret;

#if defined(commmentout)
    /* GCS FIX -- here is where i would compose the incomplete filename */
    char *trackname = ti->raw_metadata;
    debug_printf("rip_manager_start_track: %s\n", trackname);
    if (rmi->write_data && (ret = filelib_start(trackname)) != SR_SUCCESS) {
        return ret;
    }
#endif

    rmi->write_data = ti->save_track;

    if (rmi->write_data && (ret = filelib_start(rmi, ti)) != SR_SUCCESS) {
        return ret;
    }

    rmi->filesize = 0;

    /* Compose the string for the console output */
    compose_console_string(rmi, ti);
    rmi->filename[SR_MAX_PATH - 1] = '\0';
    rmi->status_callback(rmi, RM_NEW_TRACK, (void *)rmi->filename);
    post_status(rmi, 0);

    return SR_SUCCESS;
}

/* Ok, the end_track()'s function is actually to move
 * tracks out from the incomplete directory. It does
 * get called, but only after the 2nd track is played.
 * the first track is *never* complete.
 */
error_code rip_manager_end_track(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti) {
    gchar mfullpath[SR_MAX_PATH] = "";
    char fullpath[SR_MAX_PATH];
    error_code ret;

    if (rmi->write_data) {
        ret = filelib_end(rmi, ti, rmi->prefs->overwrite, GET_TRUNCATE_DUPS(rmi->prefs->flags),
                          mfullpath);
        if (ret != SR_SUCCESS)
            return ret;
    }
    post_status(rmi, 0);

    if (mfullpath[0] || rmi->prefs->overwrite != OVERWRITE_FINGERPRINT) {
        utf8_copy(fullpath, mfullpath, SR_MAX_PATH);
        rmi->status_callback(rmi, RM_TRACK_DONE, (void *)fullpath);
    }
    filelib_poll(rmi);

    return SR_SUCCESS;
}

error_code rip_manager_put_data(RIP_MANAGER_INFO *rmi, char *buf, int size) {
    int ret;

    if (GET_INDIVIDUAL_TRACKS(rmi->prefs->flags)) {
        if (rmi->write_data) {
            ret = filelib_write_track(rmi, buf, size);
            if (ret != SR_SUCCESS) {
                debug_printf("filelib_write_track returned: %d\n", ret);
                return ret;
            }
        }
    }

    rmi->filesize += size;
    rmi->bytes_ripped += size; /* This is used to determine when to quit */
    while (rmi->bytes_ripped >= 1048576) {
        rmi->bytes_ripped -= 1048576;
        rmi->megabytes_ripped++;
    }

    return SR_SUCCESS;
}

static void debug_ripthread(RIP_MANAGER_INFO *rmi) {
    debug_printf("------ RIP_MANAGER_INFO -------\n");
    debug_printf("streamname = %s\n", rmi->streamname);
    debug_printf("server_name = %s\n", rmi->server_name);
    debug_printf("bitrate = %d\n", rmi->bitrate);
    debug_printf("meta_interval = %d\n", rmi->meta_interval);
    debug_printf("filename = %s\n", rmi->filename);
    debug_printf("filesize = %d\n", rmi->filesize);
    debug_printf("status = %d\n", rmi->status);
    debug_printf("track_count = %d\n", rmi->track_count);
}

static gpointer ripthread(gpointer thread_arg) {
    error_code ret;
    RIP_MANAGER_INFO *rmi = (RIP_MANAGER_INFO *)thread_arg;
    debug_ripthread(rmi);
    debug_stream_prefs(rmi->prefs);

    /* Connect to remote server */
    ret = start_ripping(rmi);
    if (ret != SR_SUCCESS) {
        debug_printf("Ripthread did start_ripping()\n");
        started_signal(rmi);
        post_error(rmi, ret);
        goto DONE;
    }

    rmi->status_callback(rmi, RM_STARTED, (void *)NULL);
    post_status(rmi, RM_STATUS_BUFFERING);
    debug_printf("Ripthread did initialization\n");
    started_signal(rmi);

    while (TRUE) {
        debug_printf("Gonna ripstream_rip\n");
        ret = ripstream_rip(rmi);
        filelib_poll(rmi);
        debug_printf("Did ripstream_rip\n");

        if (!rmi->started) {
            break;
        } else if (rmi->megabytes_ripped >= rmi->prefs->maxMB_rip_size &&
                   GET_CHECK_MAX_BYTES(rmi->prefs->flags)) {
            /* GCS Aug 23, 2003: bytes_ripped can still overflow */
            close_stream_input(rmi);
            destroy_subsystems(rmi);
            // post_error (rmi, SR_ERROR_MAX_BYTES_RIPPED);
            break;
        } else if (ret == SR_SUCCESS_BUFFERING) {
            post_status(rmi, RM_STATUS_BUFFERING);
            /* Fall through */
        } else if (ret == SR_ERROR_CANT_DECODE_MP3) {
            post_error(rmi, ret);
            continue;
        } else if ((ret == SR_ERROR_RECV_FAILED || ret == SR_ERROR_TIMEOUT ||
                    ret == SR_ERROR_NO_TRACK_INFO || ret == SR_ERROR_SELECT_FAILED) &&
                   GET_AUTO_RECONNECT(rmi->prefs->flags)) {
            /* Try to reconnect */
            post_status(rmi, RM_STATUS_RECONNECTING);
            while (rmi->started) {
                close_stream_input(rmi);
                destroy_subsystems(rmi);
                ret = start_ripping(rmi);
                if (ret == SR_SUCCESS)
                    break;
                g_usleep(G_USEC_PER_SEC);
            }
            if (!rmi->started) {
                break;
            }
            /* Fall through */
        } else if (ret == SR_ERROR_ABORT_PIPE_SIGNALLED) {
            /* Normal exit condition CTRL-C on unix */
            destroy_subsystems(rmi);
            break;
        } else if (ret != SR_SUCCESS) {
            destroy_subsystems(rmi);
            post_error(rmi, ret);
            break;
        }

        /* All systems go.  Caller should update GUI that it is ripping */
        if (rmi->filesize > 0) {
            post_status(rmi, RM_STATUS_RIPPING);
        }
    }

    // We get here when there was either a fatal error
    // or we we're not auto-reconnecting and the stream just stopped
    // or when we have been told to stop, via the rmi->started flag
DONE:
    filelib_shutdown(rmi);
    rmi->status_callback(rmi, RM_DONE, 0);
    rmi->started = 0;
    debug_printf("ripthread() exiting!\n");
    return NULL;
}

void destroy_subsystems(RIP_MANAGER_INFO *rmi) {
    close_stream_input(rmi);
    ripstream_clear(rmi);
    /* GCS Feb 17,2008.  The socklib_cleanup() is done at program
       shutdown, not rip_manager shutdown. */
    // socklib_cleanup();
    filelib_shutdown(rmi);
}

static error_code start_ripping(RIP_MANAGER_INFO *rmi) {
    STREAM_PREFS *prefs = rmi->prefs;
    FFmpegStreamConfig stream_config;
    FFmpegStreamInfo stream_info = {0};
    error_code ret;

    debug_printf("start_ripping: checkpoint 1\n");

    memset(&stream_config, 0, sizeof(stream_config));
    stream_config.url = rmi->stream_source_url[0] ? rmi->stream_source_url : prefs->url;
    stream_config.user_agent = prefs->useragent;
    stream_config.timeout_ms = prefs->timeout * 1000;
    stream_config.abort_fd = rmi->abort_pipe[0];
    stream_config.running = &rmi->started;

    ret = ffmpeg_stream_open(&rmi->ffmpeg_stream, &stream_config, &stream_info);
    debug_printf("FFmpeg source=%s open=%d icy=%d resolved=%s\n", stream_config.url, ret,
                 stream_info.have_icy_metadata, stream_info.source_url);
    if (ret == SR_SUCCESS && !stream_info.have_icy_metadata) {
        snprintf(rmi->stream_source_url, sizeof(rmi->stream_source_url), "%s",
                 stream_info.source_url[0] ? stream_info.source_url : stream_config.url);
        memset(&rmi->http_info, 0, sizeof(rmi->http_info));
        rmi->http_info.content_type = stream_info.content_type;
        rmi->http_info.meta_interval =
            stream_info.have_icy_metadata ? DEFAULT_META_INTERVAL : NO_META_INTERVAL;
        rmi->http_info.have_icy_name = stream_info.station_name[0] != '\0';
        strncpy(rmi->http_info.icy_name, stream_info.station_name,
                sizeof(rmi->http_info.icy_name) - 1);
        strncpy(rmi->http_info.icy_genre, stream_info.station_genre,
                sizeof(rmi->http_info.icy_genre) - 1);
        strncpy(rmi->http_info.icy_url, stream_info.station_url,
                sizeof(rmi->http_info.icy_url) - 1);
        strncpy(rmi->http_info.server, stream_info.server, sizeof(rmi->http_info.server) - 1);
        rmi->http_info.icy_bitrate = stream_info.bitrate;
        rmi->http_info.icy_code = 200;
    } else {
        if (stream_info.source_url[0]) {
            snprintf(rmi->stream_source_url, sizeof(rmi->stream_source_url), "%s",
                     stream_info.source_url);
        }
        ffmpeg_stream_close(&rmi->ffmpeg_stream);
        ret = http_sc_connect(rmi, &rmi->stream_sock,
                              rmi->stream_source_url[0] ? rmi->stream_source_url : prefs->url,
                              &rmi->http_info, prefs->useragent);
    }
    if (ret != SR_SUCCESS) {
        debug_printf("stream input failed\n");
        goto RETURN_ERR;
    }

    /* If the icy_name exists, but is empty, set to a bogus name so
       that we can create the directory correctly, etc. */
    if (strlen(rmi->http_info.icy_name) == 0) {
        strcpy(rmi->http_info.icy_name, "Streamripper_rips");
    }

    /* Set the ripinfo struct from the data we now know about the
     * stream, this info are things like server name, type,
     * bitrate etc.. */
    rmi->meta_interval = rmi->http_info.meta_interval;
    rmi->http_bitrate = rmi->http_info.icy_bitrate;
    rmi->detected_bitrate = -1;
    rmi->bitrate = -1;
    strcpy(rmi->streamname, rmi->http_info.icy_name);
    strcpy(rmi->server_name, rmi->http_info.server);

    /* Initialize file writing code. */
    ret = filelib_init(rmi, GET_INDIVIDUAL_TRACKS(rmi->prefs->flags),
                       GET_COUNT_FILES(rmi->prefs->flags), rmi->prefs->count_start,
                       GET_KEEP_INCOMPLETE(rmi->prefs->flags),
                       GET_SINGLE_FILE_OUTPUT(rmi->prefs->flags), rmi->http_info.content_type,
                       rmi->prefs->output_directory, rmi->prefs->output_pattern,
                       rmi->prefs->showfile_pattern, GET_SEPARATE_DIRS(rmi->prefs->flags),
                       GET_DATE_STAMP(rmi->prefs->flags), rmi->http_info.icy_name);
    if (ret != SR_SUCCESS) {
        debug_printf("filelib_init() returned error\n");
        goto RETURN_ERR;
    }

    /* Allocate buffers for ripstream */
    strcpy(rmi->no_meta_name, rmi->http_info.icy_name);
    rmi->getbuffer = 0;
    ripstream_clear(rmi);
    ret = ripstream_init(rmi);
    if (ret != SR_SUCCESS) {
        ripstream_clear(rmi);
        goto RETURN_ERR;
    }

    /* Done. */
    post_status(rmi, RM_STATUS_BUFFERING);
    return SR_SUCCESS;

RETURN_ERR:
    close_stream_input(rmi);
    return ret;
}

static void close_stream_input(RIP_MANAGER_INFO *rmi) {
    if (rmi->ffmpeg_stream) {
        ffmpeg_stream_close(&rmi->ffmpeg_stream);
    } else if (!rmi->stream_sock.closed) {
        socklib_close(&rmi->stream_sock);
    }
}

/* Returns the content type of the stream */
int rip_manager_get_content_type(RIP_MANAGER_INFO *rmi) {
    return rmi->http_info.content_type;
}

enum OverwriteOpt string_to_overwrite_opt(char *str) {
    int i;
    for (i = 0; i < (int)G_N_ELEMENTS(overwrite_opt_strings); i++) {
        if (strcmp(str, overwrite_opt_strings[i]) == 0) {
            return i;
        }
    }
    return OVERWRITE_UNKNOWN;
}

const char *overwrite_opt_to_string(enum OverwriteOpt oo) {
    return overwrite_opt_strings[(int)oo];
}

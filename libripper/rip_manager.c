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
 *     error_code rip_manager_start (RIP_MANAGER_INFO **rmi,
 *	  STREAM_PREFS *prefs, RIP_MANAGER_CALLBACK status_callback);
 *     void rip_manager_stop (RIP_MANAGER_INFO *rmi);
 *
 *****************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <errno.h>
#include <inttypes.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "errors.h"
#include "filelib.h"
#include "mchar.h"
#include "rip_manager.h"
#include "rip_manager_internal.h"
#include "ripstream.h"
#include "debug.h"
#include "parse.h"
#include "stream_source.h"

/******************************************************************************
 * Private functions
 *****************************************************************************/
static gpointer ripthread(gpointer thread_arg);
static void post_status(RIP_MANAGER_INFO *rmi, enum RipStatus status);

static void started_signal(RIP_MANAGER_INFO *rmi) {
    g_mutex_lock(&rmi->started_lock);
    rmi->started_signaled = true;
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
static const char *const overwrite_opt_strings[] = {
    [OVERWRITE_UNKNOWN] = "",        [OVERWRITE_ALWAYS] = "always",
    [OVERWRITE_NEVER] = "never",     [OVERWRITE_LARGER] = "larger",
    [OVERWRITE_VERSION] = "version", [OVERWRITE_FINGERPRINT] = "fingerprint"};

/******************************************************************************
 * Public functions
 *****************************************************************************/
/* Create a RMI structure and start the ripping thread */
error_code rip_manager_start(RIP_MANAGER_INFO **rmip, STREAM_PREFS *prefs,
                             RIP_MANAGER_CALLBACK status_callback) {
    RIP_MANAGER_INFO *rmi;
    error_code ret;
    int rc;

    if (!prefs || !rmip) {
        return SR_ERROR_INVALID_PARAM;
    }

    rmi = (*rmip) = (RIP_MANAGER_INFO *)malloc(sizeof(RIP_MANAGER_INFO));
    if (!rmi)
        return SR_ERROR_CANT_ALLOC_MEMORY;
    memset(rmi, 0, sizeof(RIP_MANAGER_INFO));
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
    g_mutex_init(&rmi->started_lock);
    g_cond_init(&rmi->started_cond);
    g_mutex_init(&rmi->status_lock);

    /* Initialize the metadata parser before starting the worker thread. */
    ret = metadata_parser_init(&rmi->metadata_parser, prefs->rules_file);
    if (ret != SR_SUCCESS) {
        metadata_parser_free(&rmi->metadata_parser);
        close(rmi->abort_pipe[0]);
        close(rmi->abort_pipe[1]);
        g_mutex_clear(&rmi->started_lock);
        g_cond_clear(&rmi->started_cond);
        g_mutex_clear(&rmi->status_lock);
        free(rmi);
        *rmip = NULL;
        return ret;
    }

    /* Start the ripping thread */
    debug_printf("Pre ripthread: %s\n", rmi->prefs->url);
    g_atomic_int_set(&rmi->started, 1);
    rmi->hthread_ripper = g_thread_new("ripper", ripthread, rmi);
    return SR_SUCCESS;
}

void rip_manager_stop(RIP_MANAGER_INFO *rmi) {
    // Make sure this function isn't getting called twice
    if (!rmi->hthread_ripper) {
        debug_printf("rip_manager_stop() called while not started\n");
        return;
    }

    if (g_atomic_int_get(&rmi->started)) {
        /* Write to pipe so ripping thread will exit select() */
        debug_printf("Writing to abort_pipe.\n");
        ssize_t written;
        do {
            written = write(rmi->abort_pipe[1], "0", 1);
        } while (written < 0 && errno == EINTR);
        if (written != 1) {
            debug_printf("Writing to abort_pipe failed: %s\n", g_strerror(errno));
        }

        // Make sure the ripping started before we try to stop
        debug_printf("Waiting for m_started_sem...\n");
        started_wait(rmi);
        g_atomic_int_set(&rmi->started, 0);

        /* Causes the code running in the thread to bail */
        if (!stream_source_uses_ffmpeg(rmi->stream_source)) {
            debug_printf("Closing stream source...\n");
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
    metadata_parser_free(&rmi->metadata_parser);
    g_mutex_clear(&rmi->started_lock);
    g_cond_clear(&rmi->started_cond);
    g_mutex_clear(&rmi->status_lock);
}

error_code rip_manager_get_status(RIP_MANAGER_INFO *rmi, RIP_MANAGER_STATUS *status) {
    if (!rmi || !status) {
        return SR_ERROR_INVALID_PARAM;
    }

    g_mutex_lock(&rmi->status_lock);
    *status = rmi->status_snapshot;
    g_mutex_unlock(&rmi->status_lock);
    return SR_SUCCESS;
}

void rip_manager_free(RIP_MANAGER_INFO *rmi) {
    if (!rmi) {
        return;
    }
    rip_manager_stop(rmi);
    free(rmi);
}

/******************************************************************************
 * Private functions
 *****************************************************************************/
static void post_error(RIP_MANAGER_INFO *rmi, error_code err) {
    ERROR_INFO err_info;
    err_info.error_code = err;
    g_strlcpy(err_info.error_str, errors_get_string(err), sizeof(err_info.error_str));
    debug_printf("post_error: %d %s\n", err_info.error_code, err_info.error_str);
    rmi->status_callback(rmi, RM_ERROR, &err_info);
}

static void post_status(RIP_MANAGER_INFO *rmi, enum RipStatus status) {
    if (status != RM_STATUS_NONE)
        rmi->status = status;
    g_mutex_lock(&rmi->status_lock);
    g_strlcpy(rmi->status_snapshot.streamname, rmi->streamname,
              sizeof(rmi->status_snapshot.streamname));
    g_strlcpy(rmi->status_snapshot.server_name, rmi->server_name,
              sizeof(rmi->status_snapshot.server_name));
    g_strlcpy(rmi->status_snapshot.filename, rmi->filename, sizeof(rmi->status_snapshot.filename));
    rmi->status_snapshot.status = rmi->status;
    rmi->status_snapshot.filesize = rmi->filesize;
    rmi->status_snapshot.track_count = rmi->track_count;
    rmi->status_snapshot.dropcount = rmi->prefs->dropcount;
    rmi->status_snapshot.http_bitrate = rmi->http_bitrate;
    rmi->status_snapshot.meta_interval = rmi->meta_interval;
    g_mutex_unlock(&rmi->status_lock);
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

    rmi->write_data = ti->save_track;

    if (rmi->write_data && (ret = filelib_start(rmi, ti)) != SR_SUCCESS) {
        return ret;
    }

    rmi->filesize = 0;

    /* Compose the string for the console output */
    compose_console_string(rmi, ti);
    rmi->filename[SR_MAX_PATH - 1] = '\0';
    rmi->status_callback(rmi, RM_NEW_TRACK, (void *)rmi->filename);
    post_status(rmi, RM_STATUS_NONE);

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
    post_status(rmi, RM_STATUS_NONE);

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
    debug_printf("filesize = %" PRIu64 "\n", rmi->filesize);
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

    while (true) {
        debug_printf("Gonna ripstream_rip\n");
        ret = ripstream_rip(rmi);
        filelib_poll(rmi);
        debug_printf("Did ripstream_rip\n");

        if (!g_atomic_int_get(&rmi->started)) {
            break;
        } else if (rmi->megabytes_ripped >= rmi->prefs->maxMB_rip_size &&
                   GET_CHECK_MAX_BYTES(rmi->prefs->flags)) {
            /* GCS Aug 23, 2003: bytes_ripped can still overflow */
            close_stream_input(rmi);
            destroy_subsystems(rmi);
            break;
        } else if (ret == SR_ERROR_CANT_DECODE_MP3) {
            post_error(rmi, ret);
            continue;
        } else if ((ret == SR_ERROR_RECV_FAILED || ret == SR_ERROR_TIMEOUT ||
                    ret == SR_ERROR_NO_TRACK_INFO || ret == SR_ERROR_SELECT_FAILED) &&
                   GET_AUTO_RECONNECT(rmi->prefs->flags)) {
            /* Try to reconnect */
            post_status(rmi, RM_STATUS_RECONNECTING);
            while (g_atomic_int_get(&rmi->started)) {
                close_stream_input(rmi);
                destroy_subsystems(rmi);
                ret = start_ripping(rmi);
                if (ret == SR_SUCCESS)
                    break;
                g_usleep(G_USEC_PER_SEC);
            }
            if (!g_atomic_int_get(&rmi->started)) {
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
    g_atomic_int_set(&rmi->started, 0);
    debug_printf("ripthread() exiting!\n");
    return NULL;
}

void destroy_subsystems(RIP_MANAGER_INFO *rmi) {
    close_stream_input(rmi);
    ripstream_clear(rmi);
    filelib_shutdown(rmi);
}

static error_code start_ripping(RIP_MANAGER_INFO *rmi) {
    STREAM_PREFS *prefs = rmi->prefs;
    StreamSourceConfig stream_config;
    error_code ret;

    debug_printf("start_ripping: checkpoint 1\n");

    memset(&stream_config, 0, sizeof(stream_config));
    stream_config.url = prefs->url;
    stream_config.user_agent = prefs->useragent;
    stream_config.timeout_seconds = prefs->timeout;
    stream_config.abort_fd = rmi->abort_pipe[0];
    stream_config.running = &rmi->started;

    ret = stream_source_open(&rmi->stream_source, &stream_config, &rmi->http_info,
                             rmi->stream_source_url, sizeof(rmi->stream_source_url));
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
    g_strlcpy(rmi->streamname, rmi->http_info.icy_name, sizeof(rmi->streamname));
    g_strlcpy(rmi->server_name, rmi->http_info.server, sizeof(rmi->server_name));

    /* Initialize file writing code. */
    ret = filelib_init(
        rmi, GET_INDIVIDUAL_TRACKS(rmi->prefs->flags), GET_COUNT_FILES(rmi->prefs->flags),
        rmi->prefs->count_start, GET_KEEP_INCOMPLETE(rmi->prefs->flags),
        GET_SINGLE_FILE_OUTPUT(rmi->prefs->flags), rmi->http_info.content_type,
        rmi->prefs->output_directory, rmi->prefs->output_pattern, rmi->prefs->showfile_pattern,
        GET_SEPARATE_DIRS(rmi->prefs->flags), rmi->http_info.icy_name);
    if (ret != SR_SUCCESS) {
        debug_printf("filelib_init() returned error\n");
        goto RETURN_ERR;
    }

    /* Allocate buffers for ripstream */
    g_strlcpy(rmi->no_meta_name, rmi->http_info.icy_name, sizeof(rmi->no_meta_name));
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
    stream_source_close(&rmi->stream_source);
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

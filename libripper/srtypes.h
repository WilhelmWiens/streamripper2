/* srtypes.h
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
#ifndef __SRTYPES_H__
#define __SRTYPES_H__

#include <glib.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "cbuf2.h"
#include "contenttype.h"
/******************************************************************************
 * Types
 *****************************************************************************/
#define NO_META_INTERVAL -1

/* GCS - Grr. I don't care.  Max path is 254 until I get around to
    fixing this. */
#define SR_MAX_PATH 254
#define MAX_HOST_LEN 512
#define MAX_HEADER_LEN 8192
#define MAX_URL_LEN 8192
#define MAX_VERSION_LEN 256
#define MAX_ICY_STRING 4024
#define MAX_SERVER_LEN 1024
#define MAX_TRACK_LEN SR_MAX_PATH /* GCS - be careful here... */
#define MAX_URI_STRING 1024
#define MAX_USERAGENT_STR 1024

#define MAX_METADATA_LEN (127 * 16)

#define MAX_STREAMNAME_LEN 1024

#define DEFAULT_META_INTERVAL 1024

/* Silence detection algorithm. The values are stored in the preferences file. */
enum XsMode { XS_NONE = 0, XS_DEFAULT = 1, XS_V2 = 2 };

/*
 * SPLITPOINT_OPTIONS are the options used to tweek how the silence
 * separation is done.
 */
typedef struct SPLITPOINT_OPTIONSst {
    enum XsMode xs;
    int xs_min_volume;
    int xs_silence_length;
    int xs_search_window_1;
    int xs_search_window_2;
    int xs_offset;
    int xs_padding_1;
    int xs_padding_2;
} SPLITPOINT_OPTIONS;

/*
 * TRACK_INFO is the parsed metadata
 */
typedef struct TRACK_INFOst {
    int have_track_info;
    char raw_metadata[MAX_TRACK_LEN];
    char artist[MAX_TRACK_LEN];
    char title[MAX_TRACK_LEN];
    char album[MAX_TRACK_LEN];
    char track_p[MAX_TRACK_LEN]; /* Track# parsed */
    char track_a[MAX_TRACK_LEN]; /* Track# assigned to id3 */
    char year[MAX_TRACK_LEN];
    bool save_track;
} TRACK_INFO;

typedef struct HSOCKETst {
    int s;
    bool closed;
} HSOCKET;

/*
 * OverwriteOpt controls how files in complete directory are overwritten
 */
enum OverwriteOpt {
    OVERWRITE_UNKNOWN, // Error case
    OVERWRITE_ALWAYS,  // Always replace file in complete with newer
    OVERWRITE_NEVER,   // Never replace file in complete with newer
    OVERWRITE_LARGER,  // Replace file in complete if newer is larger
    OVERWRITE_VERSION, // Never overwrite, instead make a new version
    OVERWRITE_FINGERPRINT
};

/* Information extracted from the stream's HTTP header */
typedef struct SR_HTTP_HEADERst {
    enum ContentType content_type;
    int meta_interval;
    int have_icy_name;
    char icy_name[MAX_ICY_STRING];
    int icy_code;
    int icy_bitrate;
    char icy_genre[MAX_ICY_STRING];
    char icy_url[MAX_ICY_STRING];
    char http_location[MAX_HOST_LEN];
    char server[MAX_SERVER_LEN];
} SR_HTTP_HEADER;

typedef struct URLINFOst {
    char host[MAX_HOST_LEN];
    char path[SR_MAX_PATH];
    uint16_t port;
    char username[MAX_URI_STRING];
    char password[MAX_URI_STRING];
} URLINFO;

typedef struct FFmpegStream FFmpegStream;

#define DATEBUF_LEN 50

typedef struct FILELIB_INFO_struct FILELIB_INFO;
typedef struct FingerprintWorker FingerprintWorker;
struct FILELIB_INFO_struct {
    int m_file;
    int m_show_file;
    int m_cue_file;
    int m_incomplete_lock;
    bool m_incomplete_lock_open;
    int m_count;
    int m_do_show;
    char m_default_pattern[SR_MAX_PATH];
    char m_default_showfile_pattern[SR_MAX_PATH];
    char m_output_directory[SR_MAX_PATH];
    char m_output_pattern[SR_MAX_PATH];
    char m_incomplete_directory[SR_MAX_PATH];
    char m_incomplete_filename[SR_MAX_PATH];
    char m_showfile_directory[SR_MAX_PATH];
    char m_showfile_pattern[SR_MAX_PATH];
    bool m_keep_incomplete;
    int m_max_filename_length;
    char m_show_name[SR_MAX_PATH];
    char m_cue_name[SR_MAX_PATH];
    char m_icy_name[SR_MAX_PATH];
    const char *m_extension;
    bool m_do_individual_tracks;
    char m_session_datebuf[DATEBUF_LEN];
    char m_stripped_icy_name[SR_MAX_PATH];
    int m_track_no;
    FingerprintWorker *m_fingerprint_worker;
};

typedef struct stream_prefs STREAM_PREFS;
struct stream_prefs {
    char label[MAX_URL_LEN];            // logical name for this stream
    char url[MAX_URL_LEN];              // url of the stream to connect to
    char output_directory[SR_MAX_PATH]; // base directory to output files too
    char output_pattern[SR_MAX_PATH];   // filename pattern when ripping
                                        //  with splitting
    char showfile_pattern[SR_MAX_PATH]; // filename base when ripping to
                                        //  single file without splitting
    char rules_file[SR_MAX_PATH];       // file that holds rules for
                                        //  parsing metadata
    char useragent[MAX_USERAGENT_STR];  // optional, use a different useragent
    uint32_t maxMB_rip_size;            // max number of megabytes that
                                        //  can by writen out before we stop
    uint32_t flags;                     // all booleans logically OR'd
                                        //  together (see above)
    uint32_t timeout;                   // timeout, in seconds, before a
                                        //  stalled connection is forcefully
                                        //  closed
    uint32_t dropcount;                 // number of tracks at beginning
                                        //  of connection to always ignore
    int count_start;                    // which number to start counting?
    enum OverwriteOpt overwrite;        // overwrite file in complete?
    SPLITPOINT_OPTIONS sp_opt;          // options for splitpoint rules

    unsigned int cleanup_incomplete_days; // 0 disables incomplete cleanup
};

typedef struct global_prefs GLOBAL_PREFS;
struct global_prefs {
    char version[MAX_VERSION_LEN]; // default stream
    char url[MAX_URL_LEN];         // default stream
    STREAM_PREFS stream_prefs;     // default prefs for new streams
};

/* Messages for the status callback of rip_manager_start().
   Callbacks run on the manager's ripping thread and must not call
   rip_manager_start(), rip_manager_stop(), or rip_manager_free(). Event data
   is only valid for the duration of the callback. Keep callbacks brief to
   avoid stalling input. */
enum RipMessage {
    RM_UPDATE = 1,     // query the current status with rip_manager_get_status()
    RM_ERROR,          // returns the error code
    RM_DONE,           // NULL
    RM_STARTED,        // NULL
    RM_NEW_TRACK,      // Name of the new track
    RM_TRACK_DONE,     // pull path of the track completed
    RM_TRACK_DUPLICATE // Existing recording retained; data is its path
};

/* The possible status values for RIP_MANAGER_INFO */
enum RipStatus {
    RM_STATUS_NONE = 0,
    RM_STATUS_BUFFERING,
    RM_STATUS_RIPPING,
    RM_STATUS_RECONNECTING
};

typedef struct RIP_MANAGER_INFOst RIP_MANAGER_INFO;
typedef struct MetadataParser MetadataParser;
typedef void (*RIP_MANAGER_CALLBACK)(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data);

#endif //__SRIPPER_H__

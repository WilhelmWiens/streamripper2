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
#include <sys/types.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

/******************************************************************************
 * Types
 *****************************************************************************/
#define BOOL int
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define NO_META_INTERVAL -1

/* GCS - Grr. I don't care.  Max path is 254 until I get around to
    fixing this. */
#define SR_MAX_PATH 254
#define MAX_HOST_LEN 512
#define MAX_IP_LEN 3 + 1 + 3 + 1 + 3 + 1 + 3 + 1
#define MAX_HEADER_LEN 8192
#define MAX_URL_LEN 8192
#define MAX_VERSION_LEN 256
#define MAX_ICY_STRING 4024
#define MAX_SERVER_LEN 1024
// #define MAX_TRACK_LEN		MAX_PATH
#define MAX_TRACK_LEN SR_MAX_PATH /* GCS - be careful here... */
#define MAX_URI_STRING 1024
#define MAX_ERROR_STR (4096)
#define MAX_USERAGENT_STR 1024
#define MAX_AUTH_LEN 255
// #define MAX_DROPSTRING_LEN      255

#define MAX_METADATA_LEN (127 * 16)

#define MAX_STATUS_LEN 256
#define MAX_STREAMNAME_LEN 1024
#define MAX_SERVER_LEN 1024

#define DEFAULT_META_INTERVAL 1024

#ifdef __DEFINE_TYPES__
typedef unsigned long u_long;
typedef unsigned char u_char;
typedef unsigned short u_short;
#endif

/* Different types of streams */
#define CONTENT_TYPE_MP3 1
#define CONTENT_TYPE_NSV 2
#define CONTENT_TYPE_OGG 3
#define CONTENT_TYPE_ULTRAVOX 4
#define CONTENT_TYPE_AAC 5
#define CONTENT_TYPE_PLS 6
#define CONTENT_TYPE_M3U 7
#define CONTENT_TYPE_UNKNOWN 99

/*
 * IO_DATA_INPUT is a interface for socket input data, it has one
 * method 'get_data' and is called by a "ripper" which is effectivly
 * only ripshout.c (and the R.I.P. riplive365.c)
 */
typedef struct IO_DATA_INPUTst {
    int (*get_input_data)(char *buffer, int size);
} IO_DATA_INPUT;

#define NO_TRACK_STR "No track info..."

/*
 * SPLITPOINT_OPTIONS are the options used to tweek how the silence
 * separation is done.
 */
typedef struct SPLITPOINT_OPTIONSst {
    int xs;
    int xs_min_volume;
    int xs_silence_length;
    int xs_search_window_1;
    int xs_search_window_2;
    int xs_offset;
    // int xd_offset;
    // int xpadding_1;
    // int xpadding_2;
    int xs_padding_1;
    int xs_padding_2;
} SPLITPOINT_OPTIONS;

/*
 * Parse_Rule is a single line of the parse rules file
 */
struct parse_rule {
    int cmd;
    int flags;
    int artist_idx;
    int title_idx;
    int album_idx;
    int trackno_idx;
    int year_idx;
    GRegex *reg;
    gchar *match;
    gchar *subst;
};
typedef struct parse_rule Parse_Rule;

/*
 * TRACK_INFO is the parsed metadata
 */
typedef struct TRACK_INFOst {
    int have_track_info;
    char raw_metadata[MAX_TRACK_LEN];
    char w_raw_metadata[MAX_TRACK_LEN];
    char artist[MAX_TRACK_LEN];
    char title[MAX_TRACK_LEN];
    char album[MAX_TRACK_LEN];
    char track_p[MAX_TRACK_LEN]; /* Track# parsed */
    char track_a[MAX_TRACK_LEN]; /* Track# assigned to id3 */
    char year[MAX_TRACK_LEN];
    BOOL save_track;
} TRACK_INFO;

typedef struct HSOCKETst {
    int s;
    BOOL closed;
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
    int content_type;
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
    u_short port;
    char username[MAX_URI_STRING];
    char password[MAX_URI_STRING];
} URLINFO;

typedef struct CBUF2_struct {
    char *buf;
    int content_type;
    u_long num_chunks;
    u_long chunk_size;
    u_long size; /* size is chunk_size * num_chunks */
    u_long base_idx;
    u_long item_count; /* Amount filled */
    u_long next_song;  /* start of next song */

    GMutex cbuf_lock;
} CBUF2;

typedef struct FFmpegStream FFmpegStream;

#define DATEBUF_LEN 50

typedef struct FILELIB_INFO_struct FILELIB_INFO;
typedef struct FingerprintWorker FingerprintWorker;
struct FILELIB_INFO_struct {
    int m_file;
    int m_show_file;
    int m_cue_file;
    int m_incomplete_lock;
    BOOL m_incomplete_lock_open;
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
    BOOL m_keep_incomplete;
    int m_max_filename_length;
    char m_show_name[SR_MAX_PATH];
    char m_cue_name[SR_MAX_PATH];
    char m_icy_name[SR_MAX_PATH];
    const char *m_extension;
    BOOL m_do_individual_tracks;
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
    u_long maxMB_rip_size;              // max number of megabytes that
                                        //  can by writen out before we stop
    u_long flags;                       // all booleans logically OR'd
                                        //  together (see above)
    u_long timeout;                     // timeout, in seconds, before a
                                        //  stalled connection is forcefully
                                        //  closed
                                        //  GCS 8/18/07 change int to u_long
    u_long dropcount;                   // number of tracks at beginning
                                        //  of connection to always ignore
                                        //  GCS 8/18/07 change int to u_long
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

typedef struct RIP_MANAGER_INFOst RIP_MANAGER_INFO;
typedef void (*RIP_MANAGER_CALLBACK)(RIP_MANAGER_INFO *rmi, int message, void *data);
struct RIP_MANAGER_INFOst {
    STREAM_PREFS *prefs;
    BOOL cleanup_incomplete_attempted;
    char streamname[MAX_STREAMNAME_LEN];
    char server_name[MAX_SERVER_LEN];
    char stream_source_url[MAX_URL_LEN];
    u_long filesize;
    int status;
    int meta_interval;

    /* Bitrate as reported by http header */
    int http_bitrate;

    /* Bitrate detected in first frame */
    int detected_bitrate;

    /* Bitrate used to compute buffer size */
    int bitrate;

    /* it's not the filename, it's the trackname */
    char filename[SR_MAX_PATH];

    /* Write to the abort pipe to exit select() of the ripping thread */
    int abort_pipe[2];

    /* Is rip manager active? */
    int started;
    GMutex started_lock;
    GCond started_cond;
    BOOL started_signaled;

    /* Info from stream http header. */
    SR_HTTP_HEADER http_info;

    /* Socket for connection to stream */
    HSOCKET stream_sock;

    /* FFmpeg-backed media input */
    FFmpegStream *ffmpeg_stream;

    /* Handle to ripping thread */
    GThread *hthread_ripper;

    /* Callback function */
    // void (*m_status_callback)(RIP_MANAGER_INFO* rmi, int message, void *data);
    RIP_MANAGER_CALLBACK status_callback;

    /* Bytes ripped is stored to send to callback, also used to decide
       when to stop based on bytes ripped. */
    u_long bytes_ripped;
    u_long megabytes_ripped;

    /* Should we write a file for this track? */
    BOOL write_data;

    /* Title & artist info */
    TRACK_INFO old_track;     /* The track that's being ripped now */
    TRACK_INFO new_track;     /* The track that's gonna start soon */
    TRACK_INFO current_track; /* The metadata as I'm parsing it */

    /* After the first buffer, we collect statistics about the stream */
    int ripstream_first_time_through;

    /* What is the title if there is no metadata? */
    char no_meta_name[MAX_TRACK_LEN];

    /* A temporary buffer used by ripstream.c */
    char *getbuffer;
    unsigned long getbuffer_size;

    /* A counter that keeps track of how many more blocks to read before
       we can do silence detection.  Used by ripstream.c */
    int find_silence;

    /* Keep track of bytes ripped, to use by cue sheet to compute time. */
    unsigned int cue_sheet_bytes;

    /* Keep track of how many tracks we have ripped */
    unsigned int track_count;

    /* The circular buffer */
    CBUF2 cbuf2;

    /* CBuf size variables.  Used by ripstream.c */
    int cbuf2_size;           /* blocks */
    int rw_start_to_cb_end;   /* bytes */
    int rw_start_to_sw_start; /* milliseconds */
    int rw_end_to_cb_end;     /* bytes */
    int mic_to_cb_end;        /* blocks */

    /* Private data used by filelib.c */
    FILELIB_INFO filelib_info;

    /* Private data used by parse.c */
    Parse_Rule *parse_rules;
};

#endif //__SRIPPER_H__

#ifndef RIP_MANAGER_INTERNAL_H
#define RIP_MANAGER_INTERNAL_H

#include "rip_manager.h"
#include "stream_source.h"

struct RIP_MANAGER_INFOst {
    STREAM_PREFS *prefs;
    bool cleanup_incomplete_attempted;
    char streamname[MAX_STREAMNAME_LEN];
    char server_name[MAX_SERVER_LEN];
    char stream_source_url[MAX_URL_LEN];
    uint64_t filesize;
    enum RipStatus status;
    int meta_interval;
    int http_bitrate;
    int detected_bitrate;
    int bitrate;
    char filename[SR_MAX_PATH];
    int abort_pipe[2];
    gint started; /* Access only with GLib atomic operations. */
    GMutex started_lock;
    GCond started_cond;
    bool started_signaled;
    GMutex status_lock; /* Protects the public snapshot from concurrent reads. */
    RIP_MANAGER_STATUS status_snapshot;
    SR_HTTP_HEADER http_info;
    StreamSource *stream_source;
    GThread *hthread_ripper;
    RIP_MANAGER_CALLBACK status_callback;
    uint64_t bytes_ripped;
    uint64_t megabytes_ripped;
    bool write_data;
    TRACK_INFO old_track;
    TRACK_INFO new_track;
    TRACK_INFO current_track;
    int ripstream_first_time_through;
    char no_meta_name[MAX_TRACK_LEN];
    char *getbuffer;
    size_t getbuffer_size;
    int find_silence;
    unsigned int cue_sheet_bytes;
    unsigned int track_count;
    CBUF2 cbuf2;
    int cbuf2_size;
    int rw_start_to_cb_end;
    int rw_start_to_sw_start;
    int rw_end_to_cb_end;
    int mic_to_cb_end;
    FILELIB_INFO filelib_info;
    MetadataParser *metadata_parser;
};

#endif

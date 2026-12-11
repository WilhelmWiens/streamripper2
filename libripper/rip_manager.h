/* rip_manager.h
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
#ifndef __RIP_MANANGER_H__
#define __RIP_MANANGER_H__

#include "prefs.h"
#include "srtypes.h"
#include "errors.h"
#include "version.h"

// Rip manager flags options
/* Rip manager flag bits, combined in STREAM_PREFS.flags */
enum OptFlag {
    OPT_AUTO_RECONNECT = 1u << 0,      // reconnect automatically if dropped
    OPT_SEPARATE_DIRS = 1u << 1,       // create a directory named after the server
    OPT_COUNT_FILES = 1u << 5,         // add a index counter to the filenames
    OPT_DATE_STAMP = 1u << 8,          // add a date stamp to the output directory
    OPT_CHECK_MAX_BYTES = 1u << 9,     // use the maxMB_rip_size value to know how much to rip
    OPT_KEEP_INCOMPLETE = 1u << 10,    // overwrite files in the incomplete directory, add counter
                                       // instead
    OPT_SINGLE_FILE_OUTPUT = 1u << 11, // enable ripping to single file
    OPT_TRUNCATE_DUPS = 1u << 12,      // truncate file in the incomplete directory already present
                                       // in complete
    OPT_INDIVIDUAL_TRACKS = 1u << 13,  // should we write the individual tracks?
    OPT_ADD_ID3V1 = 1u << 15,          // Add ID3V1
    OPT_ADD_ID3V2 = 1u << 16           // Add ID3V2
};

#define OPT_FLAG_ISSET(flags, opt) ((flags & opt) > 0)
#define OPT_FLAG_SET(flags, opt, val) (val ? (flags |= opt) : (flags &= (~opt)))

#define GET_AUTO_RECONNECT(flags) (OPT_FLAG_ISSET(flags, OPT_AUTO_RECONNECT))
#define GET_SEPARATE_DIRS(flags) (OPT_FLAG_ISSET(flags, OPT_SEPARATE_DIRS))
#define GET_COUNT_FILES(flags) (OPT_FLAG_ISSET(flags, OPT_COUNT_FILES))
#define GET_DATE_STAMP(flags) (OPT_FLAG_ISSET(flags, OPT_DATE_STAMP))
#define GET_CHECK_MAX_BYTES(flags) (OPT_FLAG_ISSET(flags, OPT_CHECK_MAX_BYTES))
#define GET_KEEP_INCOMPLETE(flags) (OPT_FLAG_ISSET(flags, OPT_KEEP_INCOMPLETE))
#define GET_SINGLE_FILE_OUTPUT(flags) (OPT_FLAG_ISSET(flags, OPT_SINGLE_FILE_OUTPUT))
#define GET_TRUNCATE_DUPS(flags) (OPT_FLAG_ISSET(flags, OPT_TRUNCATE_DUPS))
#define GET_INDIVIDUAL_TRACKS(flags) (OPT_FLAG_ISSET(flags, OPT_INDIVIDUAL_TRACKS))
#define GET_ADD_ID3V1(flags) (OPT_FLAG_ISSET(flags, OPT_ADD_ID3V1))
#define GET_ADD_ID3V2(flags) (OPT_FLAG_ISSET(flags, OPT_ADD_ID3V2))

typedef struct RIP_MANAGER_STATUS {
    char streamname[MAX_STREAMNAME_LEN];
    char server_name[MAX_SERVER_LEN];
    char filename[SR_MAX_PATH];
    enum RipStatus status;
    uint64_t filesize;
    unsigned int track_count;
    uint32_t dropcount;
    int http_bitrate;
    int meta_interval;
} RIP_MANAGER_STATUS;

/* Public functions */
/* After a successful start, stop and free the returned manager, even after RM_DONE. */
error_code rip_manager_start(RIP_MANAGER_INFO **rmi, STREAM_PREFS *prefs,
                             RIP_MANAGER_CALLBACK status_callback);
void rip_manager_stop(RIP_MANAGER_INFO *rmi);
void rip_manager_free(RIP_MANAGER_INFO *rmi);
/* Copies a consistent status snapshot; valid until rip_manager_stop completes. */
error_code rip_manager_get_status(RIP_MANAGER_INFO *rmi, RIP_MANAGER_STATUS *status);
error_code rip_manager_start_track(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti);
error_code rip_manager_end_track(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti);
error_code rip_manager_put_data(RIP_MANAGER_INFO *rmi, char *buf, int size);

const char *overwrite_opt_to_string(enum OverwriteOpt oo);
enum OverwriteOpt string_to_overwrite_opt(char *str);

#endif //__RIP_MANANGER_H__

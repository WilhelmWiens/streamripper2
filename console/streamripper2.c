/* streamripper2.c
 * Command line front end for libripper.
 *
 * main() shows how to call rip_manager_start() and rip_callback() how to
 * find out what is going on with the rip. The rest of this file is command
 * line parsing and a signal handler for CTRL+C.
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

#include <unistd.h>

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <getopt.h>
#include <errno.h>

#include "srtypes.h"
#include "rip_manager.h"
#include "prefs.h"
#include "mchar.h"
#include "filelib.h"
#include "debug.h"

/*****************************************************************************
 * Private functions
 *****************************************************************************/
static void print_usage(FILE *stream);
static void print_status(RIP_MANAGER_INFO *rmi);
static void catch_sig(int code);
static void parse_arguments(STREAM_PREFS *prefs, int argc, char **argv);
static void rip_callback(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data);
static void verify_splitpoint_rules(STREAM_PREFS *prefs);
static void print_to_console(char *fmt, ...);

/*****************************************************************************
 * Private variables
 *****************************************************************************/
static char m_buffer_chars[] = {'\\', '|', '/', '-', '*'}; /* for formating */
static gint m_started = 0;
static gint m_alldone = 0;
static volatile sig_atomic_t m_got_sig = 0;
static bool m_dont_print = false;
static bool m_print_stderr = false;
static time_t m_stop_time = 0;

/* main()
 * parse the aguments, tell the rip_mananger to start, we get in rip
 * status from our rip_callback function.
 *
 * Notice the crappy while loop, this is because the streamripper lib
 * is asyncrouns (spelling?) only. It probably should have a blocking
 * call as well, but i needed this for window'd apps.
 */

int main(int argc, char *argv[]) {
    int ret;
    int exit_code = 0;
    time_t temp_time;
    STREAM_PREFS prefs;
    RIP_MANAGER_INFO *rmi = 0;

    sr_set_locale();

    signal(SIGINT, catch_sig);
    signal(SIGTERM, catch_sig);

    parse_arguments(&prefs, argc, argv);

    print_to_console("Connecting...\n");

    /* Launch the ripping thread */
    if ((ret = rip_manager_start(&rmi, &prefs, rip_callback)) != SR_SUCCESS) {
        fprintf(stderr, "Couldn't connect to %s\n", prefs.url);
        exit(1);
    }

    /*
     * The m_got_sig thing is because you can't call into a thread
     * (i.e. rip_manager_stop) from a signal handler.. or at least not
     * in FreeBSD 3.4, i don't know about linux or NT.
     */
    while (!m_got_sig && !g_atomic_int_get(&m_alldone)) {
        sleep(1);
        time(&temp_time);
        if (m_stop_time && (temp_time >= m_stop_time)) {
            print_to_console("\nTime to stop is here, bailing\n");
            break;
        }
    }

    if (m_got_sig) {
        print_to_console("\n");
        if (!g_atomic_int_get(&m_started)) {
            exit_code = 2;
        }
    }

    print_to_console("shutting down\n");

    rip_manager_free(rmi);

    return exit_code;
}

void catch_sig(int code) {
    (void)code;
    m_got_sig = 1;
}

static void print_to_console(char *fmt, ...) {
    va_list argptr;

    if (!m_dont_print) {
        va_start(argptr, fmt);

        if (m_print_stderr) {
            vfprintf(stderr, fmt, argptr);
            fflush(stderr);
        } else {
            vfprintf(stdout, fmt, argptr);
            fflush(stdout);
        }

        va_end(argptr);
    }
}

/*
 * This handles RM_UPDATE messages using a manager status snapshot.
 */
void print_status(RIP_MANAGER_INFO *rmi) {
    RIP_MANAGER_STATUS snapshot;
    char status_str[128];
    char filesize_str[64];
    static int buffering_tick = 0;
    static bool printed_fullinfo = false;

    if (m_dont_print)
        return;
    if (rip_manager_get_status(rmi, &snapshot) != SR_SUCCESS) {
        fprintf(stderr, "Unable to read stream status\n");
        return;
    }

    if (printed_fullinfo && snapshot.filename[0]) {

        switch (snapshot.status) {
        case RM_STATUS_BUFFERING:
            buffering_tick++;
            if (buffering_tick == 5)
                buffering_tick = 0;

            sprintf(status_str, "buffering - %c ", m_buffer_chars[buffering_tick]);

            print_to_console("[%14s] %.50s\r", status_str, snapshot.filename);
            break;

        case RM_STATUS_RIPPING:
            if (snapshot.track_count < snapshot.dropcount) {
                strcpy(status_str, "skipping...   ");
            } else {
                strcpy(status_str, "ripping...    ");
            }
            format_byte_size(filesize_str, snapshot.filesize);
            print_to_console("[%14s] %.50s [%7s]\r", status_str, snapshot.filename, filesize_str);
            break;
        case RM_STATUS_RECONNECTING:
            strcpy(status_str, "re-connecting..");
            print_to_console("[%14s]\r", status_str);
            break;
        case RM_STATUS_NONE:
            break;
        }
    }
    if (!printed_fullinfo) {
        print_to_console("stream: %s\n"
                         "server name: %s\n",
                         snapshot.streamname, snapshot.server_name);
        if (snapshot.http_bitrate > 0) {
            print_to_console("declared bitrate: %d\n", snapshot.http_bitrate);
        }
        if (snapshot.meta_interval != NO_META_INTERVAL) {
            print_to_console("meta interval: %d\n", snapshot.meta_interval);
        }
        printed_fullinfo = true;
    }
}

/*
 * This will get called whenever anything interesting happens with the
 * stream. Interesting are progress updates, error's, when the rip
 * thread stops (RM_DONE) starts (RM_START) and when we get a new track.
 *
 * for the most part this function just checks what kind of message we got
 * and prints out stuff to the screen.
 */
void rip_callback(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data) {
    ERROR_INFO *err;
    switch (message) {
    case RM_UPDATE:
        print_status(rmi);
        break;
    case RM_ERROR:
        err = (ERROR_INFO *)data;
        fprintf(stderr, "\nerror %d [%s]\n", err->error_code, err->error_str);
        g_atomic_int_set(&m_alldone, 1);
        break;
    case RM_DONE:
        print_to_console("bye..\n");
        g_atomic_int_set(&m_alldone, 1);
        break;
    case RM_NEW_TRACK:
        print_to_console("\n");
        break;
    case RM_STARTED:
        g_atomic_int_set(&m_started, 1);
        break;
    case RM_TRACK_DUPLICATE:
        print_to_console("\nDuplicate recording skipped: %s\n", (char *)data);
        break;
    case RM_TRACK_DONE:
        break;
    }
}

/* Usage should be printed to stdout when it is not an error
   http://www.gnu.org/prep/standards/standards.html */
static void print_usage(FILE *stream) {
    fprintf(stream, "Usage: streamripper2 URL [OPTIONS]\n");
    fprintf(stream, "Opts: -h             - Print this listing\n");
    fprintf(stream, "      -v             - Print version info and quit\n");
    fprintf(stream, "      -a [file]      - Rip to single file, default name is timestamped\n");
    fprintf(stream, "      -A             - Don't write individual tracks\n");
    fprintf(stream, "      -d dir         - The destination directory\n");
    fprintf(stream, "      -D pattern     - Write files using specified pattern\n");
    fprintf(stream, "      -s             - Don't create a directory for each stream\n");
    fprintf(stream, "      -o (always|never|larger|version|fingerprint) - When to write tracks\n");
    fprintf(stream, "      -t             - Don't overwrite tracks in incomplete\n");
    fprintf(stream, "      -c             - Don't auto-reconnect\n");
    fprintf(stream, "      -l seconds     - Number of seconds to run, otherwise runs forever\n");
    fprintf(stream, "      -M megabytes   - Stop ripping after this many megabytes\n");
    fprintf(stream, "      -q [start]     - Add sequence number to output file\n");
    fprintf(stream, "      -u useragent   - Use a different UserAgent than \"Streamripper\"\n");
    fprintf(stream, "      -w rulefile    - Parse metadata using rules in file.\n");
    fprintf(stream, "      -m timeout     - Number of seconds before force-closing stalled conn\n");
    fprintf(stream, "      -k count       - Leave <count> tracks in incomplete\n");
    fprintf(stream, "      -T             - Truncate duplicated tracks in incomplete\n");
    fprintf(stream,
            "      --cleanup-incomplete[=days] - Remove old incomplete audio (default 8 days)\n");
    fprintf(stream, "      --quiet        - Don't print ripping status to console\n");
    fprintf(stream, "      --stderr       - Print ripping status to stderr (old behavior)\n");
    fprintf(stream, "      --debug        - Save debugging trace\n");
    fprintf(stream, "ID3 opts (mp3/aac/nsv):  [The default behavior is adding ID3V2.3 only]\n");
    fprintf(stream, "      -i                           - Don't add any ID3 tags to output file\n");
    fprintf(stream, "      --with-id3v1                 - Add ID3V1 tags to output file\n");
    fprintf(stream, "      --without-id3v2              - Don't add ID3V2 tags to output file\n");
    fprintf(stream, "Splitpoint opts (mp3 only):\n");
    fprintf(stream, "      --xs_none                    - Don't search for silence\n");
    fprintf(stream, "      --xs_offset=num              - Shift relative to metadata (msec)\n");
    fprintf(stream, "      --xs_padding=num:num         - Add extra to prev:next track (msec)\n");
    fprintf(stream,
            "      --xs_search_window=num:num   - Search window relative to metadata (msec)\n");
    fprintf(stream, "      --xs_silence_length=num      - Expected length of silence (msec)\n");
    fprintf(stream, "      --xs_min_volume=num          - Maximum silence volume (0-100)\n");
    fprintf(stream,
            "      --xs2                        - Use new algorithm for silence detection\n");
    fprintf(stream, "The xs options can also be written with '-' instead of '_'.\n");
}

/* Short options; the ones taking an optional argument are marked "::" */
static const char short_options[] = "a::Acd:D:fhik:l:m:M:o:Pq::stTu:vw:";

/* Values for options that only exist in long form */
enum {
    LONG_QUIET = 256,
    LONG_STDERR,
    LONG_DEBUG,
    LONG_CLEANUP_INCOMPLETE,
    LONG_VERSION,
    LONG_XS_NONE,
    LONG_XS2,
    LONG_XS_MIN_VOLUME,
    LONG_XS_SILENCE_LENGTH,
    LONG_XS_SEARCH_WINDOW,
    LONG_XS_OFFSET,
    LONG_XS_PADDING,
    LONG_WITH_ID3V2,
    LONG_WITHOUT_ID3V2,
    LONG_WITH_ID3V1,
    LONG_WITHOUT_ID3V1
};

/* Canonical long options. Names containing '_' are also accepted with '-'
   instead (see build_long_options()), so --xs_offset and --xs-offset both work. */
static const struct option base_long_options[] = {
    {"quiet", no_argument, NULL, LONG_QUIET},
    {"stderr", no_argument, NULL, LONG_STDERR},
    {"debug", no_argument, NULL, LONG_DEBUG},
    {"cleanup-incomplete", optional_argument, NULL, LONG_CLEANUP_INCOMPLETE},
    {"version", no_argument, NULL, LONG_VERSION},
    {"xs_none", no_argument, NULL, LONG_XS_NONE},
    {"xs2", no_argument, NULL, LONG_XS2},
    {"xs_min_volume", required_argument, NULL, LONG_XS_MIN_VOLUME},
    {"xs_silence_length", required_argument, NULL, LONG_XS_SILENCE_LENGTH},
    {"xs_search_window", required_argument, NULL, LONG_XS_SEARCH_WINDOW},
    {"xs_offset", required_argument, NULL, LONG_XS_OFFSET},
    {"xs_padding", required_argument, NULL, LONG_XS_PADDING},
    {"with-id3v2", no_argument, NULL, LONG_WITH_ID3V2},
    {"without-id3v2", no_argument, NULL, LONG_WITHOUT_ID3V2},
    {"with-id3v1", no_argument, NULL, LONG_WITH_ID3V1},
    {"without-id3v1", no_argument, NULL, LONG_WITHOUT_ID3V1},
    {NULL, 0, NULL, 0}};

static struct option long_options[2 * G_N_ELEMENTS(base_long_options)];
static char alias_names[G_N_ELEMENTS(base_long_options)][32];

static void build_long_options(void) {
    size_t n = 0, alias_count = 0;
    const struct option *option;

    for (option = base_long_options; option->name; option++) {
        long_options[n++] = *option;
        if (strchr(option->name, '_')) {
            struct option alias = *option;
            g_strlcpy(alias_names[alias_count], option->name, sizeof(alias_names[alias_count]));
            g_strdelimit(alias_names[alias_count], "_", '-');
            alias.name = alias_names[alias_count++];
            long_options[n++] = alias;
        }
    }
}

/* For an option with an optional argument: use the next word if it is not
   an option, otherwise return NULL. */
static const char *optional_arg(int argc, char **argv) {
    if (optarg != NULL)
        return optarg;
    if (optind < argc && argv[optind][0] != '-')
        return argv[optind++];
    return NULL;
}

static void parse_arguments(STREAM_PREFS *prefs, int argc, char **argv) {
    int opt;
    int x, y;
    int opt_argc;
    char **opt_argv;
    const char *arg;

    build_long_options();

    if (argc < 2) {
        print_usage(stdout);
        exit(2);
    }

    // Get URL
    g_strlcpy(prefs->url, argv[1], MAX_URL_LEN);

    // Load prefs
    prefs_load();
    prefs_get_stream_prefs(prefs, prefs->url);
    prefs_save();

    /* A leading URL is not an option, so leave it out of getopt's view */
    if (argv[1][0] == '-') {
        opt_argc = argc;
        opt_argv = argv;
    } else {
        opt_argc = argc - 1;
        opt_argv = argv + 1;
    }

    while ((opt = getopt_long(opt_argc, opt_argv, short_options, long_options, NULL)) != -1) {
        switch (opt) {
        case 'a':
            /* Create single file output + cue sheet */
            OPT_FLAG_SET(prefs->flags, OPT_SINGLE_FILE_OUTPUT, 1);
            prefs->showfile_pattern[0] = 0;
            arg = optional_arg(opt_argc, opt_argv);
            if (arg != NULL)
                g_strlcpy(prefs->showfile_pattern, arg, SR_MAX_PATH);
            break;
        case 'A':
            OPT_FLAG_SET(prefs->flags, OPT_INDIVIDUAL_TRACKS, 0);
            break;
        case 'c':
            OPT_FLAG_SET(prefs->flags, OPT_AUTO_RECONNECT, 0);
            break;
        case 'd':
            g_strlcpy(prefs->output_directory, optarg, SR_MAX_PATH);
            break;
        case 'D':
            g_strlcpy(prefs->output_pattern, optarg, SR_MAX_PATH);
            break;
        case 'f':
            fprintf(stderr, "Error: -f dropstring option is obsolete. "
                            "Please use -w parse_rules instead.\n");
            exit(1);
        case 'h':
            print_usage(stdout);
            exit(0);
        case 'i':
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V1, 0);
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V2, 0);
            break;
        case 'k':
            prefs->dropcount = atoi(optarg);
            break;
        case 'l':
            time(&m_stop_time);
            m_stop_time += atoi(optarg);
            break;
        case 'm':
            prefs->timeout = atoi(optarg);
            break;
        case 'M':
            prefs->maxMB_rip_size = atoi(optarg);
            OPT_FLAG_SET(prefs->flags, OPT_CHECK_MAX_BYTES, 1);
            break;
        case 'o':
            prefs->overwrite = string_to_overwrite_opt(optarg);
            if (prefs->overwrite == OVERWRITE_UNKNOWN) {
                fprintf(stderr, "Error: -o option requires an argument\n");
                exit(1);
            }
            break;
        case 'P':
            fprintf(stderr, "Error: -P prefix option is obsolete. "
                            "Please use -D pattern instead.\n");
            exit(1);
        case 'q':
            OPT_FLAG_SET(prefs->flags, OPT_COUNT_FILES, 1);
            prefs->count_start = -1; /* -1 means auto-detect */
            arg = optional_arg(opt_argc, opt_argv);
            if (arg != NULL)
                prefs->count_start = atoi(arg);
            break;
        case 's':
            OPT_FLAG_SET(prefs->flags, OPT_SEPARATE_DIRS, 0);
            break;
        case 't':
            OPT_FLAG_SET(prefs->flags, OPT_KEEP_INCOMPLETE, 1);
            break;
        case 'T':
            OPT_FLAG_SET(prefs->flags, OPT_TRUNCATE_DUPS, 1);
            break;
        case 'u':
            g_strlcpy(prefs->useragent, optarg, MAX_USERAGENT_STR);
            break;
        case 'v':
        case LONG_VERSION:
            printf("Streamripper2 %s\n", SRVERSION);
            exit(0);
        case 'w':
            g_strlcpy(prefs->rules_file, optarg, SR_MAX_PATH);
            break;

        /* Logging options */
        case LONG_DEBUG:
            debug_enable();
            break;
        case LONG_CLEANUP_INCOMPLETE: {
            char *end;
            unsigned long days;
            if (!optarg) {
                if (optind < opt_argc && opt_argv[optind][0] != '-') {
                    fprintf(stderr, "Error: use --cleanup-incomplete=days to set the age\n");
                    exit(1);
                }
                prefs->cleanup_incomplete_days = 8;
                break;
            }
            errno = 0;
            days = strtoul(optarg, &end, 10);
            if (errno || end == optarg || *end || optarg[0] < '0' || optarg[0] > '9' || days == 0 ||
                days > 365000) {
                fprintf(stderr, "Error: --cleanup-incomplete requires 1 to 365000 days\n");
                exit(1);
            }
            prefs->cleanup_incomplete_days = (unsigned int)days;
            break;
        }
        case LONG_STDERR:
            m_print_stderr = true;
            break;
        case LONG_QUIET:
            m_dont_print = true;
            break;

        /* Splitpoint options */
        case LONG_XS_NONE:
            prefs->sp_opt.xs = XS_NONE;
            debug_printf("Disable silence detection");
            break;
        case LONG_XS2:
            prefs->sp_opt.xs = XS_V2;
            debug_printf("Setting xs2\n");
            break;
        case LONG_XS_MIN_VOLUME:
            prefs->sp_opt.xs_min_volume = atoi(optarg);
            debug_printf("Setting minimum volume to %d\n", prefs->sp_opt.xs_min_volume);
            break;
        case LONG_XS_SILENCE_LENGTH:
            prefs->sp_opt.xs_silence_length = atoi(optarg);
            debug_printf("Setting silence length to %d\n", prefs->sp_opt.xs_silence_length);
            break;
        case LONG_XS_SEARCH_WINDOW:
            if (sscanf(optarg, "%d:%d", &x, &y) != 2) {
                fprintf(stderr, "Can't parse --xs-search-window=%s (expected num:num)\n", optarg);
                exit(1);
            }
            prefs->sp_opt.xs_search_window_1 = x;
            prefs->sp_opt.xs_search_window_2 = y;
            debug_printf("Setting search window to (%d:%d)\n", x, y);
            break;
        case LONG_XS_OFFSET:
            prefs->sp_opt.xs_offset = atoi(optarg);
            debug_printf("Setting silence offset to %d\n", prefs->sp_opt.xs_offset);
            break;
        case LONG_XS_PADDING:
            if (sscanf(optarg, "%d:%d", &x, &y) != 2) {
                fprintf(stderr, "Can't parse --xs-padding=%s (expected num:num)\n", optarg);
                exit(1);
            }
            prefs->sp_opt.xs_padding_1 = x;
            prefs->sp_opt.xs_padding_2 = y;
            debug_printf("Setting file output padding to (%d:%d)\n", x, y);
            break;

        /* ID3 options */
        case LONG_WITH_ID3V2:
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V2, 1);
            break;
        case LONG_WITHOUT_ID3V2:
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V2, 0);
            break;
        case LONG_WITH_ID3V1:
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V1, 1);
            break;
        case LONG_WITHOUT_ID3V1:
            OPT_FLAG_SET(prefs->flags, OPT_ADD_ID3V1, 0);
            break;

        default:
            print_usage(stderr);
            exit(2);
        }
    }

    /* Need to verify that splitpoint rules were sane */
    verify_splitpoint_rules(prefs);

    /* Verify that first parameter is URL */
    if (argv[1][0] == '-') {
        fprintf(stderr, "*** The first parameter MUST be the URL\n\n");
        exit(2);
    }
}

static void verify_splitpoint_rules(STREAM_PREFS *prefs) {
    /* xs_silence_length must be non-negative and divisible by two */
    if (prefs->sp_opt.xs_silence_length < 0) {
        prefs->sp_opt.xs_silence_length = 0;
    }
    if (prefs->sp_opt.xs_silence_length % 2) {
        prefs->sp_opt.xs_silence_length++;
    }

    /* search_window values must be non-negative */
    if (prefs->sp_opt.xs_search_window_1 < 0) {
        prefs->sp_opt.xs_search_window_1 = 0;
    }
    if (prefs->sp_opt.xs_search_window_2 < 0) {
        prefs->sp_opt.xs_search_window_2 = 0;
    }

    /* Minimum volume is a percentage of full-scale sample amplitude. */
    if (prefs->sp_opt.xs_min_volume < 0) {
        prefs->sp_opt.xs_min_volume = 0;
    }
    if (prefs->sp_opt.xs_min_volume > 100) {
        prefs->sp_opt.xs_min_volume = 100;
    }

    /* if silence_length is 0, then search window should be zero */
    if (prefs->sp_opt.xs_silence_length == 0) {
        prefs->sp_opt.xs_search_window_1 = 0;
        prefs->sp_opt.xs_search_window_2 = 0;
    }

    /* search_window values must be longer than silence_length */
    if (prefs->sp_opt.xs_search_window_1 + prefs->sp_opt.xs_search_window_2 <
        prefs->sp_opt.xs_silence_length) {
        /* if this happens, disable search */
        prefs->sp_opt.xs_search_window_1 = 0;
        prefs->sp_opt.xs_search_window_2 = 0;
        prefs->sp_opt.xs_silence_length = 0;
    }

    /* search window lengths must be at least 1/2 of silence_length */
    if (prefs->sp_opt.xs_search_window_1 < prefs->sp_opt.xs_silence_length) {
        prefs->sp_opt.xs_search_window_1 = prefs->sp_opt.xs_silence_length;
    }
    if (prefs->sp_opt.xs_search_window_2 < prefs->sp_opt.xs_silence_length) {
        prefs->sp_opt.xs_search_window_2 = prefs->sp_opt.xs_silence_length;
    }
}

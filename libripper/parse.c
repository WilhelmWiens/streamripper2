/* parse.c
 * metadata parsing routines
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "mchar.h"
#include "debug.h"
#include "srtypes.h"

/*****************************************************************************
 * Private global variables
 *****************************************************************************/
#define MAX_RULE_SIZE 2048
#define MAX_SUBMATCHES 24

#define PARSERULE_CMD_MATCH 0x01
#define PARSERULE_CMD_SUBST 0x02

#define PARSERULE_SKIP 0x01
#define PARSERULE_GLOBAL 0x02
#define PARSERULE_ICASE 0x04
#define PARSERULE_SAVE 0x08
#define PARSERULE_EXCLUDE 0x10

static Parse_Rule m_default_rule_list[] = {
    {PARSERULE_CMD_MATCH, PARSERULE_SKIP, 0, 0, 0, 0, 0, 0, "^A suivre:", ""},
    {PARSERULE_CMD_SUBST, PARSERULE_ICASE, 0, 0, 0, 0, 0, 0, "[[:space:]]*-?[[:space:]]*mp3pro$",
     ""},
    {PARSERULE_CMD_MATCH, PARSERULE_ICASE, 1, 2, 0, 0, 0, 0,
     "^[[:space:]]*(.*?[^-[:space:]])[[:space:]]+-[[:space:]]+(.*)[[:space:]]*$", ""},
    {PARSERULE_CMD_MATCH, PARSERULE_ICASE, 1, 2, 0, 0, 0, 0,
     "^[[:space:]]*([^-]*[^-[:space:]])[[:space:]]*-[[:space:]]*(.*)[[:space:]]*$", ""},
    {0x00, 0x00, 0, 0, 0, 0, 0, 0, "", ""}};

// static Parse_Rule* m_global_rule_list = m_default_rule_list;

/*****************************************************************************
 * Public functions
 *****************************************************************************/
/* Returns 1 if successful, 0 if failure */
static int compile_rule(Parse_Rule *pr, gchar *rule_string) {
    GError *error = NULL;

    pr->reg = g_regex_new(rule_string, 0, 0, &error);
    if (error) {
        debug_printf("Error g_regex_new: %s\n", error->message);
        g_error_free(error);
        return 0;
    }
    return 1;
}

static void use_default_rules(RIP_MANAGER_INFO *rmi) {
    Parse_Rule *rulep;

    /* set global rule list to default */
    rmi->parse_rules = (Parse_Rule *)malloc(sizeof(m_default_rule_list));
    memcpy(rmi->parse_rules, m_default_rule_list, sizeof(m_default_rule_list));

    /* compile regular expressions */
    for (rulep = rmi->parse_rules; rulep->cmd; rulep++) {
        rulep->match = g_strdup(rulep->match);
        rulep->subst = g_strdup(rulep->subst);
        compile_rule(rulep, rulep->match);
    }
}

static void copy_rule_result(gchar *dest, GMatchInfo *match_info, int idx) {
    gchar *match = g_match_info_fetch(match_info, idx);
    if (!match)
        return;

    debug_printf("copy_rule_result: idx=%d\n", idx);
    if (idx > 0 && idx <= MAX_SUBMATCHES) {
        g_strlcpy(dest, match, MAX_METADATA_LEN);
    }
    g_free(match);
}

/* Return 1 if successful, or 0 for failure */
static int parse_flags(Parse_Rule *pr, char *flags) {
    char flag1;

    while ((flag1 = *flags++)) {
        int *tag = 0;
        switch (flag1) {
        case 'e':
            pr->flags |= PARSERULE_SKIP;
            if (pr->cmd != PARSERULE_CMD_MATCH)
                return 0;
            break;
        case 'g':
            /* GCS FIX: Not yet implemented */
            pr->flags |= PARSERULE_GLOBAL;
            break;
        case 'i':
            pr->flags |= PARSERULE_ICASE;
            break;
        case 's':
            pr->flags |= PARSERULE_SAVE;
            if (pr->cmd != PARSERULE_CMD_MATCH)
                return 0;
            break;
        case 'x':
            pr->flags |= PARSERULE_EXCLUDE;
            if (pr->cmd != PARSERULE_CMD_MATCH)
                return 0;
            break;
        case 'A':
            tag = &pr->artist_idx;
            break;
        case 'C':
            tag = &pr->album_idx;
            break;
        case 'N':
            tag = &pr->trackno_idx;
            break;
        case 'T':
            tag = &pr->title_idx;
            break;
        case 'Y':
            tag = &pr->year_idx;
            break;
        case 0:
        case '\n':
        case '\r':
            return 1;
        default:
            return 0;
        }
        if (tag) {
            int rc;
            int nchar;
            int idx = 0;

            if (pr->cmd != PARSERULE_CMD_MATCH)
                return 0;
            rc = sscanf(flags, "%d%n", &idx, &nchar);
            if (rc == 0 || idx > MAX_SUBMATCHES) {
                return 0;
            }
            flags += nchar;
            *tag = idx;
        }
    }
    return 1;
}

static char *parse_escaped_string(char *outbuf, char *inbuf) {
    int escaped = 0;

    while (1) {
        switch (*outbuf++ = *inbuf++) {
        case '\\':
            escaped = !escaped;
            break;
        case '/':
            if (!escaped) {
                *(--outbuf) = 0;
                return inbuf;
            }
            break;
        case 0:
            return 0;
            break;
        default:
            escaped = 0;
            break;
        }
    }
    /* Never get here */
    return 0;
}

/* This mega-function reads in the rules file, and loads
    all the rules into the rmi->parse_rules data structure */
void init_metadata_parser(RIP_MANAGER_INFO *rmi, char *rules_file) {
    FILE *fp;
    int ri; /* Rule index */
    int rn; /* Number of rules allocated */

    if (!rules_file || !*rules_file) {
        use_default_rules(rmi);
        return;
    }
    fp = fopen(rules_file, "r");
    if (!fp) {
        use_default_rules(rmi);
        return;
    }

    rmi->parse_rules = 0;
    ri = rn = 0;
    while (1) {
        char rule_buf[MAX_RULE_SIZE];
        char match_buf[MAX_RULE_SIZE];
        char subst_buf[MAX_RULE_SIZE];
        gchar w_match_buf[MAX_RULE_SIZE];
        gchar w_subst_buf[MAX_RULE_SIZE];
        char *rbp;
        char *rp;
        int got_command;
        int rc;

        /* Allocate memory for rule, if necessary. */
        /* If there are no more rules in the file, */
        /* this rule will become the sentinel null rule */
        if (ri + 1 != rn) {
            rmi->parse_rules = realloc(rmi->parse_rules, (ri + 1) * sizeof(Parse_Rule));
            rn = ri + 1;
        }
        memset(&rmi->parse_rules[ri], 0, sizeof(Parse_Rule));

        /* Get next line from file */
        rp = fgets(rule_buf, 2048, fp);
        if (!rp)
            break;

        /* Skip leading whitespace */
        rbp = rule_buf;
        while (*rbp && isspace(*rbp))
            rbp++;
        if (!*rbp)
            continue;

        /* Get command */
        got_command = 0;
        switch (*rbp++) {
        case 'm':
            got_command = 1;
            rmi->parse_rules[ri].cmd = PARSERULE_CMD_MATCH;
            break;
        case 's':
            got_command = 1;
            rmi->parse_rules[ri].cmd = PARSERULE_CMD_SUBST;
            break;
        case '#':
            got_command = 0;
            break;
        default:
            got_command = 0;
            printf("Warning: malformed command in rules file:\n%s\n", rule_buf);
            break;
        }
        if (!got_command)
            continue;

        /* Skip past fwd slash */
        if (*rbp++ != '/') {
            printf("Warning: malformed command in rules file:\n%s\n", rule_buf);
            continue;
        }

        /* Parse match string */
        rbp = parse_escaped_string(match_buf, rbp);
        debug_printf("match_buf=%s\n", match_buf);
        if (!rbp) {
            printf("Warning: malformed command in rules file:\n%s\n", rule_buf);
            continue;
        }

        /* Parse subst string */
        if (rmi->parse_rules[ri].cmd == PARSERULE_CMD_SUBST) {
            rbp = parse_escaped_string(subst_buf, rbp);
            debug_printf("subst_buf=%s\n", subst_buf);
            if (!rbp) {
                printf("Warning: malformed command in rules file:\n%s\n", rule_buf);
                continue;
            }
        }

        /* Parse flags */
        rc = parse_flags(&rmi->parse_rules[ri], rbp);
        if (!rc) {
            printf("Warning: malformed command in rules file:\n%s\n", rule_buf);
            continue;
        }

        /* Compile the rule */
        debug_printf("Compiling the rule\n");
        utf8_copy(w_match_buf, match_buf, MAX_RULE_SIZE);
        if (!compile_rule(&rmi->parse_rules[ri], w_match_buf)) {
            printf("Warning: malformed regular expression:\n%s\n", match_buf);
            continue;
        }

        /* Copy rule strings */
        debug_printf("Copying rule string (1)\n");
        debug_printf("String is %s\n", w_match_buf);
        rmi->parse_rules[ri].match = g_strdup(w_match_buf);
        debug_printf("Copying rule string (2)\n");
        if (rmi->parse_rules[ri].cmd == PARSERULE_CMD_SUBST) {
            debug_printf("Copying rule string (3)\n");
            utf8_copy(w_subst_buf, subst_buf, MAX_RULE_SIZE);
            debug_printf("Copying rule string (4)\n");
            rmi->parse_rules[ri].subst = g_strdup(w_subst_buf);
            debug_printf("Copying rule string (5)\n");
        }

        debug_printf("End of loop\n");
        ri++;
    }
    fclose(fp);
}

void parse_metadata(RIP_MANAGER_INFO *rmi, TRACK_INFO *ti) {
    int i;
    int rc;
    gchar query_string[MAX_TRACK_LEN];
    Parse_Rule *rulep;

    /* Has any m/.../s rule matched? */
    BOOL save_track_matched = FALSE;

    /* Has any m/.../x rule matched? */
    BOOL exclude_track_matched = FALSE;

    ti->artist[0] = 0;
    ti->title[0] = 0;
    ti->album[0] = 0;
    ti->save_track = TRUE;

    /* Loop through rules, if we find a matching rule, then use it */
    /* For now, only default rules supported with ascii
       regular expressions. */
    debug_printf("Converting query string to wide\n");
    utf8_copy(query_string, ti->raw_metadata, MAX_TRACK_LEN);
    for (rulep = rmi->parse_rules; rulep->cmd; rulep++) {
        if (rulep->cmd == PARSERULE_CMD_MATCH) {
            debug_printf("Testing match rule: %s vs. %s\n", query_string, rulep->match);
            if (rulep->flags & PARSERULE_SKIP) {
                if (!g_regex_match(rulep->reg, query_string, 0, NULL)) {
                    continue;
                }
                /* GCS FIX: We need to return to the
                   caller that the metadata should be dropped. */
                debug_printf("Skip rule matched\n");
                ti->save_track = FALSE;
                ti->have_track_info = 0;
                return;
            } else if (rulep->flags & PARSERULE_SAVE) {
                if (!g_regex_match(rulep->reg, query_string, 0, NULL)) {
                    if (!save_track_matched)
                        ti->save_track = FALSE;
                    continue;
                }
                if (!exclude_track_matched) {
                    ti->save_track = TRUE;
                    save_track_matched = TRUE;
                }
            } else if (rulep->flags & PARSERULE_EXCLUDE) {
                if (g_regex_match(rulep->reg, query_string, 0, NULL) && !save_track_matched) {
                    /* Rule matched => Exclude track */
                    ti->save_track = FALSE;
                    exclude_track_matched = TRUE;
                }
            } else {
                GMatchInfo *match_info;
                gint nmatch;

                rc = g_regex_match(rulep->reg, query_string, 0, &match_info);
                if (rc == 0) {
                    /* Didn't match rule. */
                    g_match_info_free(match_info);
                    continue;
                }
                nmatch = g_match_info_get_match_count(match_info);
                debug_printf("Got %d matches\n", nmatch);
                for (i = 0; i < nmatch; i++) {
                    gchar *match = g_match_info_fetch(match_info, i);
                    debug_printf("[%d] = %s\n", i, match);
                    g_free(match);
                }
                copy_rule_result(ti->artist, match_info, rulep->artist_idx);
                copy_rule_result(ti->title, match_info, rulep->title_idx);
                copy_rule_result(ti->album, match_info, rulep->album_idx);
                copy_rule_result(ti->track_p, match_info, rulep->trackno_idx);
                copy_rule_result(ti->year, match_info, rulep->year_idx);
                g_match_info_free(match_info);
                ti->have_track_info = 1;
                debug_printf("Parsed track info.\n"
                             "ARTIST: %s\n"
                             "TITLE: %s\n"
                             "ALBUM: %s\n"
                             "TRACK: %s\n"
                             "YEAR: %s\n",
                             ti->artist, ti->title, ti->album, ti->track_p, ti->year);
                return;
            }
        } else if (rulep->cmd == PARSERULE_CMD_SUBST) {
            GMatchInfo *match_info;
            gint start_pos, end_pos;
            gchar *tmp, *subst_string;

            debug_printf("Testing subst rule: %s vs. %s\n", query_string, rulep->match);
            rc = g_regex_match(rulep->reg, query_string, 0, &match_info);
            if (rc == 0) {
                /* Didn't match rule. */
                g_match_info_free(match_info);
                continue;
            }
            rc = g_match_info_fetch_pos(match_info, 0, &start_pos, &end_pos);
            if (!rc) {
                debug_printf("g_match_info_fetch_pos returned 0\n");
                g_match_info_free(match_info);
                continue;
            }
            debug_printf("Matched at (%d,%d)\n", start_pos, end_pos);
            if (start_pos == -1) {
                g_match_info_free(match_info);
                continue;
            }
            tmp = g_strndup(query_string, start_pos);
            tmp[start_pos] = 0;
            subst_string = g_strconcat(tmp, rulep->subst, &query_string[end_pos], NULL);
            g_free(tmp);
            g_match_info_free(match_info);
            g_strlcpy(query_string, subst_string, MAX_TRACK_LEN);
            g_free(subst_string);
        }
    }
    debug_printf("Fell through while parsing data...\n");
    g_strlcpy(ti->title, query_string, MAX_TRACK_LEN);
    ti->have_track_info = 1;
}

void parser_free(RIP_MANAGER_INFO *rmi) {
    Parse_Rule *rulep;

    if (!rmi->parse_rules)
        return;
    for (rulep = rmi->parse_rules; rulep->cmd; rulep++) {
        if (rulep->reg)
            g_regex_unref(rulep->reg);
        g_free(rulep->match);
        g_free(rulep->subst);
    }
    free(rmi->parse_rules);
    rmi->parse_rules = 0;
}

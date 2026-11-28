/* mchar.c
 * UTF-8 and wide character processing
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
 *
 * REFS:
 *   http://mail.nl.linux.org/linux-utf8/2001-04/msg00083.html
 *   http://www.cl.cam.ac.uk/~mgk25/unicode.html
 *   http://mail.nl.linux.org/linux-utf8/2001-06/msg00020.html
 *   http://mail.nl.linux.org/linux-utf8/2001-04/msg00254.html
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <unistd.h>
#include <ctype.h>
#include <locale.h>
#include <time.h>
#include <errno.h>

#include "debug.h"
#include "srtypes.h"
#include "mchar.h"

/*****************************************************************************
 * Public functions
 *****************************************************************************/
char *left_str(char *str, int len);
char *subnstr_until(const char *str, char *until, char *newstr, int maxlen);
char *format_byte_size(char *str, long size);
void trim(char *str);

/*****************************************************************************
 * These functions are NOT mchar related
 *****************************************************************************/
char *subnstr_until(const char *str, char *until, char *newstr, int maxlen) {
    const char *p = str;
    int len = 0;

    for (len = 0; strncmp(p, until, strlen(until)) != 0 && len < maxlen - 1; p++) {
        newstr[len] = *p;
        len++;
    }
    newstr[len] = '\0';

    return newstr;
}

char *left_str(char *str, int len) {
    int slen = strlen(str);

    if (slen <= len)
        return str;

    str[len] = '\0';
    return str;
}

char *format_byte_size(char *str, long size) {
    const long ONE_K = 1024;
    const long ONE_M = ONE_K * ONE_K;

    if (size < ONE_K)
        sprintf(str, "%ldb", size);
    else if (size < ONE_M)
        sprintf(str, "%ldkb", size / ONE_K);
    else
        sprintf(str, "%.2fM", (float)size / (ONE_M));

    return str;
}

void trim(char *str) {
    char *start = str;
    char *end;
    char *original_end;
    char *test;

    /* skip over initial whitespace */
    while (*start && isspace(*start)) {
        ++start;
    }

    /* locate end of string */
    end = start;
    while (*end) {
        ++end;
    }
    original_end = end;

    /* backtrack over final whitespace */
    while (end > start) {
        test = end - 1;
        if (isspace(*test)) {
            end = test;
        } else {
            break;
        }
    }

    /* move non-whitespace text if initial whitespace was found above. */
    /* move is unnecessary if resulting string is empty */
    if (start > str && start != end) {
        memmove(str, start, end - start);
    }

    /* null-terminate resulting string. */
    /* this is necessary in all cases except when the string was not modified */
    if (start > str || end < original_end) {
        str[end - start] = '\0';
    }
}

/* This is a little different from standard strncpy, because:
   1) behavior is known when dst & src overlap
   2) only copy n-1 characters max
   3) then add the null char
*/
void sr_strncpy(char *dst, char *src, int n) {
    int i = 0;
    for (i = 0; i < n - 1; i++) {
        if (!(dst[i] = src[i])) {
            return;
        }
    }
    dst[i] = 0;
}

/*****************************************************************************
 * These functions ARE mchar related
 *****************************************************************************/
/* Copy UTF-8 src into dst, which has room for dst_size bytes. The copy
   never ends inside a character, and invalid bytes are replaced.
   Returns the number of bytes copied, not including the null character. */
int utf8_copy(gchar *dst, const gchar *src, int dst_size) {
    gchar *valid;
    int len;

    if (dst_size <= 0)
        return 0;
    dst[0] = 0;
    if (!src)
        return 0;

    valid = g_utf8_make_valid(src, -1);
    len = strlen(valid);
    if (len >= dst_size) {
        len = g_utf8_find_prev_char(valid, valid + dst_size) - valid;
    }
    memcpy(dst, valid, len);
    dst[len] = 0;
    g_free(valid);
    return len;
}

/* Return the UTF-16 byte count including BOM and terminator, or -1 on error. */
int id3_string_from_utf8(char *c, int clen, const gchar *m) {
    gchar *valid, *end, *converted;
    gsize length;
    GError *error = NULL;

    if (!c || clen < 4)
        return -1;
    valid = g_utf8_make_valid(m ? m : "", -1);
    end = valid + strlen(valid);
    for (;;) {
        converted = g_convert(valid, end - valid, "UTF-16LE", "UTF-8", NULL, &length, &error);
        if (!converted) {
            debug_printf("ID3v2 conversion failed: %s\n", error->message);
            g_error_free(error);
            g_free(valid);
            return -1;
        }
        if (length + 4 <= (gsize)clen)
            break;
        g_free(converted);
        if (end == valid) {
            g_free(valid);
            return -1;
        }
        end = (gchar *)g_utf8_find_prev_char(valid, end);
    }
    c[0] = (char)0xff;
    c[1] = (char)0xfe;
    memcpy(c + 2, converted, length);
    c[length + 2] = c[length + 3] = 0;
    g_free(converted);
    g_free(valid);
    return length + 4;
}

/* Convert UTF-8 to the ISO-8859-1 text encoding used by ID3v1. */
int id3v1_field_from_utf8(char *dst, int dst_size, const gchar *src) {
    gchar *converted, *valid;
    gsize converted_len;
    GError *error = NULL;

    if (!dst || dst_size <= 0)
        return -1;
    memset(dst, 0, dst_size);
    valid = g_utf8_make_valid(src ? src : "", -1);
    converted = g_convert_with_fallback(valid, -1, "ISO-8859-1", "UTF-8", "?", NULL, &converted_len,
                                        &error);
    g_free(valid);
    if (!converted) {
        debug_printf("ID3v1 conversion failed: %s\n", error->message);
        g_error_free(error);
        return -1;
    }
    if (converted_len > (gsize)dst_size)
        converted_len = dst_size;
    memcpy(dst, converted, converted_len);
    g_free(converted);
    return converted_len;
}

int id3v1_string_from_utf8(char *dst, int dst_size, const gchar *src) {
    int length;

    if (!dst || dst_size <= 0)
        return -1;
    dst[dst_size - 1] = 0;
    if (dst_size == 1)
        return 0;
    length = id3v1_field_from_utf8(dst, dst_size - 1, src);
    return length;
}

void sr_set_locale(void) {
    setlocale(LC_ALL, "");
    setlocale(LC_CTYPE, "");
    debug_printf("LOCALE is %s\n", setlocale(LC_ALL, NULL));
}

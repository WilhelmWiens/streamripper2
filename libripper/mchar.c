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
char	*left_str(char *str, int len);
char	*subnstr_until(const char *str, char *until, char *newstr, int maxlen);
char	*format_byte_size(char *str, long size);
void	trim(char *str);


/*****************************************************************************
 * These functions are NOT mchar related
 *****************************************************************************/
char*
subnstr_until(const char *str, char *until, char *newstr, int maxlen)
{
    const char *p = str;
    int len = 0;

    for (len = 0; strncmp(p, until, strlen(until)) != 0 && len < maxlen-1; p++)
    {
	newstr[len] = *p;
	len++;
    }
    newstr[len] = '\0';

    return newstr;
}

char *left_str(char *str, int len)
{
    int slen = strlen(str);

    if (slen <= len)
	return str;

    str[len] = '\0';
    return str;
}

char *format_byte_size(char *str, long size)
{
    const long ONE_K = 1024;
    const long ONE_M = ONE_K*ONE_K;

    if (size < ONE_K)
	sprintf(str, "%ldb", size);
    else if (size < ONE_M)
	sprintf(str, "%ldkb", size/ONE_K);
    else 
	sprintf(str, "%.2fM", (float)size/(ONE_M));
	
    return str;
}

void trim(char *str)
{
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
        test = end-1;
        if (isspace(*test)) {
            end = test;
        } else {
            break;
        }
    }
    
    /* move non-whitespace text if initial whitespace was found above. */
    /* move is unnecessary if resulting string is empty */
    if (start > str && start != end) {
        memmove(str, start, end-start);
    }
    
    /* null-terminate resulting string. */
    /* this is necessary in all cases except when the string was not modified */
    if (start > str || end < original_end) {
        str[end-start] = '\0';
    }
}

/* This is a little different from standard strncpy, because:
   1) behavior is known when dst & src overlap
   2) only copy n-1 characters max
   3) then add the null char
*/
void
sr_strncpy (char* dst, char* src, int n)
{
    int i = 0;
    for (i = 0; i < n-1; i++) {
	if (!(dst[i] = src[i])) {
	    return;
	}
    }
    dst[i] = 0;
}

/*****************************************************************************
 * These functions ARE mchar related
 *****************************************************************************/
void
gmem_concat
(
 gchar** base_mem,          /* In/Out: The memory to be concatenated to */
 gsize base_bytes,          /* Input: Size of base memory (in bytes) */
 char* concat_mem,	    /* Input: The memory to concatenate */
 gsize concat_bytes	    /* Input: Size of concat_mem (in bytes) */
 )
{
    *base_mem = g_realloc (*base_mem, base_bytes + concat_bytes);
    memcpy (*base_mem + base_bytes, concat_mem, concat_bytes);
}

/* Convert a string, replacing unconvertable characters.
   Returns a gchar* string, which must be freed by caller using g_free. */
void
convert_string_with_replacement
(
 gchar** output_string,     /* Output: The converted string */
 gsize* output_bytes,       /* Output: Size of output string (in bytes) */
 char* input_string,	    /* Input: String to convert */
 gsize input_bytes,	    /* Input: Length of input string (in bytes) */
 char* from_codeset,	    /* Input: Codeset of input string */
 char* to_codeset,	    /* Input: Codeset of output string */
 char* repl		    /* Input: Replacement character (zero terminated,
			       in utf-8) */
 )
{
    GIConv giconv;
    gsize cur = 0;              /* Current byte to convert */
    GError *error = 0;
    gsize bytes_to_convert = input_bytes;
    int need_repl = 1;
    gsize br, bw;
    gchar* repl_string;
    gsize repl_bytes;

    *output_string = 0;
    *output_bytes = 0;

    giconv = g_iconv_open (to_codeset, from_codeset);
    if (giconv == (GIConv) -1) {
	/* Not sure why this would happen */
	debug_printf ("g_iconv_open returned zero\n");
	return;
    }

    /* Convert replacement character from UTF-8 to to_codeset */
    repl_string = g_convert (repl, strlen (repl), 
			     to_codeset, "UTF-8", 
			     &br, &bw, &error);
    if (repl_string && br == strlen (repl)) {
	repl_bytes = bw;
    } else {
	repl_bytes = 0;
	if (repl_string) {
	    g_free (repl_string);
	}
    }

    while (cur < input_bytes) {
	gchar* os;
	int drop_byte = 0;    /* Should we drop a byte? */

	br = 0;
	os = g_convert_with_iconv (&input_string[cur], bytes_to_convert, 
				   giconv, &br, &bw, &error);
	debug_printf ("cur=%d, btc=%d, br=%d, bw=%d (b1=0x%02x)\n", 
		      cur, bytes_to_convert, br, bw, input_string[cur]);

	/* If the conversion was unsuccessful, usually it means that 
	   either the input byte doesn't belong to the from_codeset, 
	   or the code point doesn't belong to the to_codeset.
	*/
	if (error) {
	    /* There could be a partial output -- the specs aren't clear 
	       about this.  Better free it just in case. */
	    if (os) {
		g_free (os);
	    }
	    switch (error->code) {
	    case G_CONVERT_ERROR_ILLEGAL_SEQUENCE:
	    case G_CONVERT_ERROR_FAILED:
	    case G_CONVERT_ERROR_PARTIAL_INPUT:
		debug_printf ("g_convert_with_iconv returned error: %d (%s)\n",
			      error->code, error->message);
		break;
	    case G_CONVERT_ERROR_NO_CONVERSION:
	    default:
		/* This shouldn't happen, as GNU inconv guarantees 
		   conversion to/from UTF-8. */
		debug_printf ("g_convert_with_iconv returned error: %d (%s)\n",
			      error->code, error->message);
		g_error_free (error);
		g_free (repl_string);
		return;
	    }
	    /* How many bytes to try next time? */
	    switch (bytes_to_convert) {
	    case 4:
	    case 3:
	    case 2:
		bytes_to_convert --;
		break;
	    case 1:
		/* Crapped out.  Drop current byte, and add "?" to string. */
		drop_byte = 1;
		break;
	    default:
		/* Best guess based on br value returned from iconv */
		if (br < bytes_to_convert && br > 0) {
		    bytes_to_convert = br;
		} else {
		    bytes_to_convert = 4;
		}
	    }
	    g_error_free (error);
	    error = 0;
	} else {
	    if (br == 0) {
		/* glib 2.16.5 (and probably other versions) doesn't properly 
		   return G_CONVERT_ERROR_PARTIAL_INPUT with partially 
		   translated characters.  We'll detect this condition 
		   when there is no error, but br is 0.	*/
		drop_byte = 1;
	    } else {
		/* A successful conversion. */
		debug_printf ("Successful conversion: %d bytes read\n", br);
		gmem_concat (output_string, *output_bytes, os, bw);
		g_free (os);
		cur += br;
		bytes_to_convert = input_bytes - cur;
		*output_bytes += bw;
		need_repl = 1;
	    }
	}

	/* drop_byte will be true if a conversion failure happened.  
	   Drop current byte from input, and append replacement 
	   character into output.  But only append a single replacement 
	   character for each group of dropped bytes. */
	if (drop_byte) {
	    cur ++;
	    bytes_to_convert = input_bytes - cur;
	    if (need_repl) {
		gmem_concat (output_string, *output_bytes, repl, repl_bytes);
		*output_bytes += repl_bytes;
		need_repl = 0;
	    }
	}
    }
    g_free (repl_string);
    g_iconv_close (giconv);
    debug_printf ("convert_string_with_replacement |%s| -> |%s| (%s -> %s)\n",
		  input_string, *output_string, from_codeset, to_codeset);
    return;
}

/* Copy UTF-8 src into dst, which has room for dst_size bytes. The copy
   never ends inside a character, and invalid bytes are replaced.
   Returns the number of bytes copied, not including the null character. */
int
utf8_copy (gchar* dst, const gchar* src, int dst_size)
{
    gchar* valid;
    int len;

    if (dst_size <= 0) return 0;
    dst[0] = 0;
    if (!src) return 0;

    valid = g_utf8_make_valid (src, -1);
    len = strlen (valid);
    if (len >= dst_size) {
	len = dst_size - 1;
	/* Back up to the start of the character that would be cut */
	while (len > 0 && (valid[len] & 0xC0) == 0x80) len--;
    }
    memcpy (dst, valid, len);
    dst[len] = 0;
    g_free (valid);
    return len;
}

/* Convert UTF-8 m to the UTF-16 used for ID3 tags.
   Returns the number of bytes written, not including the null character. */
int
id3_string_from_utf8 (char* c, int clen, gchar* m)
{
    gchar* cstring;
    gsize cstring_len;

    if (clen <= 0) return 0;
    *c = 0;
    if (!m) return 0;

    convert_string_with_replacement (&cstring, &cstring_len,
				     m, strlen(m) + 1,
				     "UTF-8", "UTF-16", "?");
    if (!cstring) {
	debug_printf ("Error converting id3_string_from_utf8\n");
	return 0;
    }
    /* GCS FIX: truncation can chop multibyte string */
    if (cstring_len >= clen) {
	cstring_len = clen - 1;
    }
    memcpy (c, cstring, cstring_len);
    c[cstring_len] = 0;
    g_free (cstring);
    return cstring_len;
}

void
sr_set_locale (void)
{
    setlocale (LC_ALL, "");
    setlocale (LC_CTYPE, "");
    debug_printf ("LOCALE is %s\n",setlocale(LC_ALL,NULL));
}



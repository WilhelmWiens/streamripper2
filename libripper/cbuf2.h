/* cbuf2.h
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
#ifndef __CBUF2_H__
#define __CBUF2_H__

#include <glib.h>
#include <stddef.h>

#include "errors.h"
#include "contenttype.h"

/* Circular buffer of audio data */
typedef struct CBUF2_struct {
    char *buf;
    enum ContentType content_type;
    size_t size; /* chunk_size * num_chunks, as given to cbuf2_init() */
    size_t base_idx;
    size_t item_count; /* Amount filled */
    size_t next_song;  /* start of next song */

    GMutex cbuf_lock;
} CBUF2;

/*****************************************************************************
 * Function prototypes
 *****************************************************************************/
error_code cbuf2_init(CBUF2 *cbuf2, enum ContentType content_type, size_t chunk_size,
                      size_t num_chunks);
void cbuf2_destroy(CBUF2 *buffer);
error_code cbuf2_extract(CBUF2 *cbuf2, char *data, size_t count, size_t *curr_song);
error_code cbuf2_peek(CBUF2 *buffer, char *items, size_t count);
error_code cbuf2_insert_chunk(CBUF2 *cbuf2, const char *data, size_t count);
error_code cbuf2_fastforward(CBUF2 *buffer, size_t count);
error_code cbuf2_peek_rgn(CBUF2 *buffer, char *out_buf, size_t start, size_t length);

size_t cbuf2_get_free(CBUF2 *buffer);
size_t cbuf2_get_free_tail(CBUF2 *cbuf2);
size_t cbuf2_write_index(CBUF2 *cbuf2);

void cbuf2_set_next_song(CBUF2 *cbuf2, size_t pos);

error_code cbuf2_advance(CBUF2 *cbuf2, int requested_free_size);

#endif

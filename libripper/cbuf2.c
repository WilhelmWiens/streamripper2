/* cbuf2.c
 * circular buffer lib - version 2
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
/*****************************************************************************
 * Notes:
 *
 *   The terminology "count" should refer to a length, starting from
 *   the first filled byte.
 *
 *   The terminology "offset" == "count"
 *
 *   The terminology "pos" should refer to the absolute array index,
 *   starting from the beginning of the allocated buffer.
 *
 *   The terminology "idx" == "pos"
 *
 *   The read & write indices always point to the next byte to be read
 *   or written.  When the buffer is full or empty, they are equal.
 *   Use the item_count to distinguish these cases.
 *
 *   cbuf2->base_idx refers to the beginning of the filled region
 *
 *   Chunks are always absolute
 *
 *****************************************************************************/
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "errors.h"
#include "cbuf2.h"
#include "debug.h"

/*****************************************************************************
 * Private functions
 *****************************************************************************/
static size_t cbuf2_add(CBUF2 *cbuf2, size_t pos, size_t len);
static void cbuf2_get_used_fragments(CBUF2 *cbuf2, size_t *frag1, size_t *frag2);

/*****************************************************************************
 * Function definitions
 *****************************************************************************/
error_code cbuf2_init(CBUF2 *cbuf2, enum ContentType content_type, size_t chunk_size,
                      size_t num_chunks) {
    if (chunk_size == 0 || num_chunks == 0 || chunk_size > SIZE_MAX / num_chunks) {
        return SR_ERROR_INVALID_PARAM;
    }
    cbuf2->size = chunk_size * num_chunks;
    cbuf2->buf = (char *)malloc(cbuf2->size);
    if (!cbuf2->buf) {
        return SR_ERROR_CANT_ALLOC_MEMORY;
    }
    cbuf2->content_type = content_type;
    cbuf2->base_idx = 0;
    cbuf2->item_count = 0;
    cbuf2->next_song = 0;

    g_mutex_init(&cbuf2->cbuf_lock);

    return SR_SUCCESS;
}

void cbuf2_destroy(CBUF2 *cbuf2) {
    if (cbuf2->buf) {
        free(cbuf2->buf);
        cbuf2->buf = NULL;
        g_mutex_clear(&cbuf2->cbuf_lock);
    }
}

static error_code cbuf2_insert(CBUF2 *cbuf2, const char *data, size_t count) {
    size_t ft;
    size_t write_idx;

    if (cbuf2_get_free(cbuf2) < count) {
        return SR_ERROR_BUFFER_FULL;
    }

    write_idx = cbuf2_write_index(cbuf2);
    ft = cbuf2_get_free_tail(cbuf2);
    if (ft >= count) {
        memcpy(&cbuf2->buf[write_idx], data, count);
    } else {
        memcpy(&cbuf2->buf[write_idx], data, ft);
        memcpy(&cbuf2->buf[0], &data[ft], count - ft);
    }
    cbuf2->item_count += count;
    return SR_SUCCESS;
}

void cbuf2_set_next_song(CBUF2 *cbuf2, size_t pos) {
    cbuf2->next_song = pos;
}

/* Drop the oldest data so that requested_free_size bytes are free */
error_code cbuf2_advance(CBUF2 *cbuf2, int requested_free_size) {
    size_t count;

    if (cbuf2->item_count + requested_free_size <= cbuf2->size) {
        return SR_SUCCESS;
    }

    debug_printf("Waiting for cbuf2->cbuf_lock\n");
    g_mutex_lock(&cbuf2->cbuf_lock);

    /* count is the amount we're going to free up */
    count = requested_free_size - (cbuf2->size - cbuf2->item_count);

    cbuf2->base_idx = cbuf2_add(cbuf2, cbuf2->base_idx, count);
    cbuf2->item_count -= count;

    g_mutex_unlock(&cbuf2->cbuf_lock);

    if (cbuf2->item_count + requested_free_size <= cbuf2->size) {
        return SR_SUCCESS;
    } else {
        return SR_ERROR_BUFFER_EMPTY;
    }
}

error_code cbuf2_extract(CBUF2 *cbuf2, char *data, size_t count, size_t *curr_song) {
    size_t frag1, frag2;

    /* Don't need to lock this, only the ripping thread changes it. */
    if (cbuf2->item_count < count) {
        return SR_ERROR_BUFFER_EMPTY;
    }

    debug_printf("Waiting for cbuf2->cbuf_lock\n");
    g_mutex_lock(&cbuf2->cbuf_lock);
    cbuf2_get_used_fragments(cbuf2, &frag1, &frag2);
    if (frag1 >= count) {
        memcpy(data, &cbuf2->buf[cbuf2->base_idx], count);
    } else {
        debug_printf("This should never happen\n");
        memcpy(data, &cbuf2->buf[cbuf2->base_idx], frag1);
        memcpy(&data[frag1], &cbuf2->buf[0], count - frag1);
    }
    cbuf2->base_idx = cbuf2_add(cbuf2, cbuf2->base_idx, count);
    cbuf2->item_count -= count;
    debug_printf("CE2: %zu\n", cbuf2->base_idx);

    *curr_song = cbuf2->next_song;
    if (cbuf2->next_song < count) {
        cbuf2->next_song = 0;
    } else {
        cbuf2->next_song -= count;
    }

    g_mutex_unlock(&cbuf2->cbuf_lock);
    return SR_SUCCESS;
}

error_code cbuf2_fastforward(CBUF2 *cbuf2, size_t count) {
    g_mutex_lock(&cbuf2->cbuf_lock);
    if (cbuf2->item_count < count) {
        g_mutex_unlock(&cbuf2->cbuf_lock);
        return SR_ERROR_BUFFER_EMPTY;
    }
    cbuf2->base_idx = cbuf2_add(cbuf2, cbuf2->base_idx, count);
    cbuf2->item_count -= count;

    g_mutex_unlock(&cbuf2->cbuf_lock);
    return SR_SUCCESS;
}

error_code cbuf2_peek(CBUF2 *cbuf2, char *data, size_t count) {
    size_t frag1, frag2;

    if (cbuf2->item_count < count) {
        return SR_ERROR_BUFFER_EMPTY;
    }

    g_mutex_lock(&cbuf2->cbuf_lock);
    cbuf2_get_used_fragments(cbuf2, &frag1, &frag2);
    if (frag1 >= count) {
        memcpy(data, &cbuf2->buf[cbuf2->base_idx], count);
    } else {
        memcpy(data, &cbuf2->buf[cbuf2->base_idx], frag1);
        memcpy(&data[frag1], &cbuf2->buf[0], count - frag1);
    }
    g_mutex_unlock(&cbuf2->cbuf_lock);
    return SR_SUCCESS;
}

error_code cbuf2_insert_chunk(CBUF2 *cbuf2, const char *data, size_t count) {
    error_code rc;

    g_mutex_lock(&cbuf2->cbuf_lock);
    rc = cbuf2_insert(cbuf2, data, count);
    g_mutex_unlock(&cbuf2->cbuf_lock);
    return rc;
}

size_t cbuf2_get_free(CBUF2 *cbuf2) {
    return cbuf2->size - cbuf2->item_count;
}

/* Returns the amount of contiguous free memory immediately
   following the write index */
size_t cbuf2_get_free_tail(CBUF2 *cbuf2) {
    size_t ft = cbuf2->size - cbuf2_write_index(cbuf2);
    size_t fr = cbuf2_get_free(cbuf2);
    if (ft > fr) {
        return fr;
    } else {
        return ft;
    }
}

/* Returns the amount of contiguous used memory from read_ptr
   to end of cbuf, and then from start to end of used. */
static void cbuf2_get_used_fragments(CBUF2 *cbuf2, size_t *frag1, size_t *frag2) {
    size_t ut = cbuf2->size - cbuf2->base_idx;
    size_t us = cbuf2->item_count;
    if (us > ut) {
        *frag1 = ut;
        *frag2 = us - ut;
    } else {
        *frag1 = us;
        *frag2 = 0;
    }
}

size_t cbuf2_write_index(CBUF2 *cbuf2) {
    return cbuf2_add(cbuf2, cbuf2->base_idx, cbuf2->item_count);
}

static size_t cbuf2_add(CBUF2 *cbuf2, size_t pos, size_t len) {
    pos += len;
    if (pos >= cbuf2->size)
        pos -= cbuf2->size;
    return pos;
}

error_code cbuf2_peek_rgn(CBUF2 *cbuf2, char *out_buf, size_t start_offset, size_t length) {
    size_t sidx;

    if (length > cbuf2->item_count)
        return SR_ERROR_BUFFER_EMPTY;
    sidx = cbuf2_add(cbuf2, cbuf2->base_idx, start_offset);
    if (sidx + length > cbuf2->size) {
        size_t first_hunk = cbuf2->size - sidx;
        memcpy(out_buf, cbuf2->buf + sidx, first_hunk);
        sidx = 0;
        length -= first_hunk;
        out_buf += first_hunk;
    }
    memcpy(out_buf, cbuf2->buf + sidx, length);

    return SR_SUCCESS;
}

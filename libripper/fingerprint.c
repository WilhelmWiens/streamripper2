#include "fingerprint.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

struct AudioFingerprint {
    guint32 *words;
    gsize length;
    bool usable;
};

static bool fingerprint_informative(const AudioFingerprint *fingerprint);

AudioFingerprint *fingerprint_read(const char *path, GError **error) {
    gchar *output = NULL, *diagnostic = NULL, *bytes = NULL;
    gchar *path_copy = NULL;
    gchar *argv[] = {
        "ffmpeg",     "-nostdin", "-v", "error", "-y",    "-xerror", "-protocol_whitelist",
        "file,pipe",  "-i",       NULL, "-map",  "0:a:0", "-f",      "chromaprint",
        "-fp_format", "raw",      NULL, NULL};
    AudioFingerprint *fingerprint = NULL;
    gsize size = 0, i;
    gint status, fd;
    GStatBuf file_stat;

    fd = g_file_open_tmp("streamripper-fingerprint-XXXXXX", &output, error);
    if (fd < 0)
        return NULL;
    close(fd);
    path_copy = g_strdup(path);
    argv[9] = path_copy;
    argv[16] = output;
    if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &diagnostic, &status,
                      error))
        goto done;
    if (!g_spawn_check_wait_status(status, error)) {
        if (diagnostic && *diagnostic)
            g_prefix_error(error, "%s: ", g_strstrip(diagnostic));
        goto done;
    }
    if (g_stat(output, &file_stat) != 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "cannot inspect fingerprint: %s", g_strerror(errno));
        goto done;
    }
    if (file_stat.st_size < 4 || file_stat.st_size > 2 * 1024 * 1024 || file_stat.st_size % 4) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "invalid or excessively large fingerprint");
        goto done;
    }
    if (!g_file_get_contents(output, &bytes, &size, error))
        goto done;
    if (size != (gsize)file_stat.st_size) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "fingerprint changed while reading");
        goto done;
    }
    fingerprint = g_new0(AudioFingerprint, 1);
    fingerprint->length = size / 4;
    fingerprint->words = g_new(guint32, fingerprint->length);
    for (i = 0; i < fingerprint->length; i++) {
        const guchar *p = (const guchar *)bytes + i * 4;
        fingerprint->words[i] =
            ((guint32)p[0]) | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
    }
    fingerprint->usable = fingerprint_informative(fingerprint);
done:
    if (g_unlink(output) != 0)
        g_warning("Could not remove temporary fingerprint %s", output);
    g_free(output);
    g_free(path_copy);
    g_free(diagnostic);
    g_free(bytes);
    return fingerprint;
}

static bool fingerprint_informative(const AudioFingerprint *f) {
    GHashTable *distinct;
    gsize i;
    bool result;
    if (f->length < 220)
        return false;
    distinct = g_hash_table_new(g_direct_hash, g_direct_equal);
    for (i = 0; i < f->length; i++)
        g_hash_table_add(distinct, GUINT_TO_POINTER(f->words[i]));
    result = g_hash_table_size(distinct) >= 64;
    g_hash_table_unref(distinct);
    return result;
}

bool fingerprint_is_usable(const AudioFingerprint *f) {
    return f->usable;
}

bool fingerprint_matches(const AudioFingerprint *a, const AudioFingerprint *b) {
    gint offset;
    gsize larger;
    if (!fingerprint_is_usable(a) || !fingerprint_is_usable(b))
        return false;
    larger = MAX(a->length, b->length);
    for (offset = -24; offset <= 24; offset++) {
        gsize ai = offset > 0 ? (gsize)offset : 0;
        gsize bi = offset < 0 ? (gsize)-offset : 0;
        gsize n, i, errors[4] = {0, 0, 0, 0}, counts[4] = {0, 0, 0, 0};
        gsize total = 0;
        if (ai >= a->length || bi >= b->length)
            continue;
        n = MIN(a->length - ai, b->length - bi);
        if (n * 100 < larger * 95)
            continue;
        for (i = 0; i < n; i++) {
            guint32 x = a->words[ai + i] ^ b->words[bi + i];
            guint bits = 0;
            guint section = (guint)(i * 4 / n);
            while (x) {
                x &= x - 1;
                bits++;
            }
            errors[section] += bits;
            counts[section]++;
            total += bits;
            if (total * 100 > n * 32 * 3)
                break;
        }
        if (i != n)
            continue;
        for (i = 0; i < 4; i++)
            if (errors[i] * 100 > counts[i] * 32 * 5)
                break;
        if (i == 4)
            return true;
    }
    return false;
}

void fingerprint_free(AudioFingerprint *fingerprint) {
    if (!fingerprint)
        return;
    g_free(fingerprint->words);
    g_free(fingerprint);
}

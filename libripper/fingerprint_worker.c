#include "fingerprint_worker.h"
#include "fingerprint.h"

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_PENDING 8

typedef struct FingerprintJob {
    char *pending;
    char *target;
} FingerprintJob;

typedef struct CacheEntry {
    struct stat stat;
    AudioFingerprint *fingerprint;
} CacheEntry;

struct FingerprintWorker {
    char *root;
    char *incomplete;
    char *show;
    GAsyncQueue *jobs;
    GAsyncQueue *results;
    GThread *thread;
    GHashTable *cache;
    gint pending_count;
};

static int stop_token;

static gboolean same_file(const struct stat *a, const struct stat *b) {
#ifdef __APPLE__
#define STAT_MTIME st_mtimespec
#define STAT_CTIME st_ctimespec
#else
#define STAT_MTIME st_mtim
#define STAT_CTIME st_ctim
#endif
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size &&
           a->STAT_MTIME.tv_sec == b->STAT_MTIME.tv_sec &&
           a->STAT_MTIME.tv_nsec == b->STAT_MTIME.tv_nsec &&
           a->STAT_CTIME.tv_sec == b->STAT_CTIME.tv_sec &&
           a->STAT_CTIME.tv_nsec == b->STAT_CTIME.tv_nsec;
#undef STAT_MTIME
#undef STAT_CTIME
}

static void cache_entry_free(gpointer data) {
    CacheEntry *entry = data;
    fingerprint_free(entry->fingerprint);
    g_free(entry);
}

static gboolean audio_filename(const char *name) {
    const char *ext = strrchr(name, '.');
    static const char *extensions[] = {".mp3", ".aac",  ".ogg", ".opus",
                                       ".m4a", ".flac", ".wav", NULL};
    int i;
    if (!ext)
        return FALSE;
    for (i = 0; extensions[i]; i++)
        if (!g_ascii_strcasecmp(ext, extensions[i]))
            return TRUE;
    return FALSE;
}

static gboolean is_show_file(const char *path) {
    char *base = g_strdup(path);
    char *dot = strrchr(base, '.');
    char *cue;
    gboolean exists;
    if (!dot) {
        g_free(base);
        return FALSE;
    }
    *dot = 0;
    cue = g_strconcat(base, ".cue", NULL);
    exists = g_file_test(cue, G_FILE_TEST_EXISTS);
    g_free(cue);
    g_free(base);
    return exists;
}

static gboolean find_match(FingerprintWorker *worker, const char *dir,
                           const AudioFingerprint *wanted, char **matched,
                           struct stat *matched_stat) {
    GError *error = NULL;
    GDir *directory;
    const char *name;

    directory = g_dir_open(dir, 0, &error);
    if (!directory) {
        fprintf(stderr, "Fingerprint warning: cannot scan %s: %s\n", dir, error->message);
        g_clear_error(&error);
        return FALSE;
    }
    while ((name = g_dir_read_name(directory))) {
        char *path = g_build_filename(dir, name, NULL);
        struct stat before, after;
        CacheEntry *entry;
        if (g_lstat(path, &before) != 0) {
            fprintf(stderr, "Fingerprint warning: cannot stat %s: %s\n", path, g_strerror(errno));
            g_free(path);
            continue;
        }
        if (S_ISDIR(before.st_mode)) {
            gboolean found = strcmp(path, worker->incomplete) &&
                             find_match(worker, path, wanted, matched, matched_stat);
            g_free(path);
            if (found) {
                g_dir_close(directory);
                return TRUE;
            }
            continue;
        }
        if (!S_ISREG(before.st_mode) || !audio_filename(name) || !strcmp(path, worker->show) ||
            is_show_file(path)) {
            g_free(path);
            continue;
        }
        entry = g_hash_table_lookup(worker->cache, path);
        if (!entry || !same_file(&entry->stat, &before)) {
            AudioFingerprint *fingerprint = fingerprint_read(path, &error);
            if (!fingerprint) {
                fprintf(stderr, "Fingerprint warning: cannot read %s: %s\n", path,
                        error ? error->message : "unknown error");
                g_clear_error(&error);
                g_hash_table_remove(worker->cache, path);
                g_free(path);
                continue;
            }
            if (g_lstat(path, &after) != 0 || !same_file(&before, &after)) {
                fprintf(stderr, "Fingerprint warning: %s changed while reading\n", path);
                fingerprint_free(fingerprint);
                g_hash_table_remove(worker->cache, path);
                g_free(path);
                continue;
            }
            entry = g_new(CacheEntry, 1);
            entry->stat = before;
            entry->fingerprint = fingerprint;
            if (g_hash_table_size(worker->cache) >= 4096)
                g_hash_table_remove_all(worker->cache);
            g_hash_table_replace(worker->cache, g_strdup(path), entry);
        }
        if (fingerprint_matches(wanted, entry->fingerprint)) {
            *matched = path;
            *matched_stat = before;
            g_dir_close(directory);
            return TRUE;
        }
        g_free(path);
    }
    g_dir_close(directory);
    return FALSE;
}

static char *save_versioned(const char *pending, const char *target) {
    char *base = g_strdup(target), *dot = strrchr(base, '.');
    char *extension = dot ? g_strdup(dot) : g_strdup("");
    char *candidate = NULL;
    struct stat source_stat;
    guint i;
    if (g_lstat(pending, &source_stat) != 0 || !S_ISREG(source_stat.st_mode)) {
        fprintf(stderr,
                "Fingerprint error: pending recording is missing or not a regular file: %s\n",
                pending);
        g_free(base);
        g_free(extension);
        return NULL;
    }
    if (dot)
        *dot = 0;
    for (i = 0; i < 100000; i++) {
        g_free(candidate);
        candidate = i ? g_strdup_printf("%s (%u)%s", base, i, extension) : g_strdup(target);
        if (link(pending, candidate) == 0) {
            if (g_unlink(pending) != 0)
                fprintf(stderr, "Fingerprint warning: cannot remove pending file %s: %s\n", pending,
                        g_strerror(errno));
            break;
        }
        if (errno != EEXIST) {
            fprintf(stderr, "Fingerprint error: cannot save %s: %s; recording remains at %s\n",
                    candidate, g_strerror(errno), pending);
            g_clear_pointer(&candidate, g_free);
            break;
        }
    }
    if (i == 100000) {
        fprintf(stderr, "Fingerprint error: no available filename; recording remains at %s\n",
                pending);
        g_clear_pointer(&candidate, g_free);
    }
    g_free(base);
    g_free(extension);
    return candidate;
}

static void process_job(FingerprintWorker *worker, FingerprintJob *job) {
    GError *error = NULL;
    AudioFingerprint *fingerprint = NULL;
    struct stat source_before, source_after, match_before, match_after;
    char *matched = NULL, *lock_path;
    FingerprintResult *result = g_new0(FingerprintResult, 1);
    int lock_fd;

    lock_path = g_build_filename(worker->root, ".streamripper-fingerprint.lock", NULL);
    lock_fd = g_open(lock_path, O_CREAT | O_RDWR, 0600);
    g_free(lock_path);
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "Fingerprint warning: cannot lock output directory: %s\n",
                g_strerror(errno));
    } else if (g_lstat(job->pending, &source_before) != 0 || !S_ISREG(source_before.st_mode)) {
        fprintf(stderr, "Fingerprint warning: cannot inspect pending file %s\n", job->pending);
    } else {
        fingerprint = fingerprint_read(job->pending, &error);
        if (!fingerprint) {
            fprintf(stderr, "Fingerprint warning: cannot fingerprint %s: %s\n", job->pending,
                    error ? error->message : "unknown error");
            g_clear_error(&error);
        } else if (fingerprint_is_usable(fingerprint) &&
                   find_match(worker, worker->root, fingerprint, &matched, &match_before)) {
            if (g_lstat(job->pending, &source_after) != 0 || g_lstat(matched, &match_after) != 0 ||
                !same_file(&source_before, &source_after) ||
                !same_file(&match_before, &match_after)) {
                fprintf(stderr,
                        "Fingerprint warning: files changed during comparison; keeping %s\n",
                        job->pending);
            } else if (g_unlink(job->pending) == 0) {
                result->duplicate = TRUE;
                result->path = g_strdup(matched);
            } else {
                fprintf(stderr, "Fingerprint warning: cannot discard %s: %s\n", job->pending,
                        g_strerror(errno));
            }
        }
    }
    if (!result->path)
        result->path = save_versioned(job->pending, job->target);
    if (lock_fd >= 0)
        close(lock_fd);
    fingerprint_free(fingerprint);
    g_free(matched);
    if (!result->path) {
        result->path = g_strdup(job->pending);
        result->error = TRUE;
    }
    g_async_queue_push(worker->results, result);
}

static gpointer worker_main(gpointer data) {
    FingerprintWorker *worker = data;
    for (;;) {
        FingerprintJob *job = g_async_queue_pop(worker->jobs);
        if (job == (FingerprintJob *)&stop_token)
            break;
        process_job(worker, job);
        g_free(job->pending);
        g_free(job->target);
        g_free(job);
        g_atomic_int_add(&worker->pending_count, -1);
    }
    return NULL;
}

FingerprintWorker *fingerprint_worker_new(const char *root, const char *incomplete,
                                          const char *show) {
    FingerprintWorker *worker = g_new0(FingerprintWorker, 1);
    GError *error = NULL;
    worker->root = g_canonicalize_filename(root, NULL);
    worker->incomplete = g_canonicalize_filename(incomplete, NULL);
    worker->show = show && *show ? g_canonicalize_filename(show, NULL) : g_strdup("");
    worker->jobs = g_async_queue_new();
    worker->results = g_async_queue_new();
    worker->cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, cache_entry_free);
    worker->thread = g_thread_try_new("fingerprints", worker_main, worker, &error);
    if (!worker->thread) {
        fprintf(stderr, "Fingerprint warning: cannot start worker: %s\n", error->message);
        g_clear_error(&error);
    }
    return worker;
}

error_code fingerprint_worker_submit(FingerprintWorker *worker, const char *source,
                                     const char *target) {
    FingerprintJob *job = g_new0(FingerprintJob, 1);
    int fd;
    job->target = g_strdup(target);
    job->pending = g_build_filename(worker->incomplete, ".streamripper-pending-XXXXXX", NULL);
    fd = g_mkstemp(job->pending);
    if (fd < 0) {
        fprintf(stderr, "Fingerprint error: cannot create pending file: %s\n", g_strerror(errno));
        goto fail;
    }
    close(fd);
    if (g_rename(source, job->pending) != 0) {
        fprintf(stderr, "Fingerprint error: cannot move %s to pending: %s\n", source,
                g_strerror(errno));
        if (g_unlink(job->pending) != 0)
            fprintf(stderr, "Fingerprint warning: cannot remove %s: %s\n", job->pending,
                    g_strerror(errno));
        goto fail;
    }
    if (!worker->thread || g_atomic_int_get(&worker->pending_count) >= MAX_PENDING) {
        FingerprintResult *result = g_new0(FingerprintResult, 1);
        fprintf(stderr, "Fingerprint warning: worker unavailable or busy; keeping %s\n", target);
        result->path = save_versioned(job->pending, target);
        if (!result->path) {
            result->path = g_strdup(job->pending);
            result->error = TRUE;
        }
        g_async_queue_push(worker->results, result);
        g_free(job->pending);
        g_free(job->target);
        g_free(job);
        return SR_SUCCESS;
    }
    g_atomic_int_inc(&worker->pending_count);
    g_async_queue_push(worker->jobs, job);
    return SR_SUCCESS;
fail:
    g_free(job->pending);
    g_free(job->target);
    g_free(job);
    return SR_ERROR_FAILED_TO_MOVE_FILE;
}

FingerprintResult *fingerprint_worker_pop(FingerprintWorker *worker) {
    return g_async_queue_try_pop(worker->results);
}

void fingerprint_result_free(FingerprintResult *result) {
    g_free(result->path);
    g_free(result);
}

void fingerprint_worker_stop(FingerprintWorker *worker) {
    if (!worker || !worker->thread)
        return;
    g_async_queue_push(worker->jobs, &stop_token);
    g_thread_join(worker->thread);
    worker->thread = NULL;
}

void fingerprint_worker_free(FingerprintWorker *worker) {
    FingerprintResult *result;
    if (!worker)
        return;
    fingerprint_worker_stop(worker);
    while ((result = fingerprint_worker_pop(worker)))
        fingerprint_result_free(result);
    g_async_queue_unref(worker->jobs);
    g_async_queue_unref(worker->results);
    g_hash_table_unref(worker->cache);
    g_free(worker->root);
    g_free(worker->incomplete);
    g_free(worker->show);
    g_free(worker);
}

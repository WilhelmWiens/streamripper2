#include "fingerprint.h"
#include "fingerprint_worker.h"
#include "filelib.h"
#include "rip_manager.h"
#include "rip_manager_internal.h"

#include <assert.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/file.h>

static int completed, duplicates;

static void record_result(RIP_MANAGER_INFO *rmi, enum RipMessage message, void *data) {
    (void)rmi;
    assert(data);
    if (message == RM_TRACK_DONE)
        completed++;
    else if (message == RM_TRACK_DUPLICATE)
        duplicates++;
    else
        assert(0);
}

static void copy_file(const char *from, const char *to) {
    char *contents;
    gsize length;
    assert(g_file_get_contents(from, &contents, &length, NULL));
    assert(g_file_set_contents(to, contents, length, NULL));
    g_free(contents);
}

static AudioFingerprint *read_fingerprint(const char *path) {
    GError *error = NULL;
    AudioFingerprint *value = fingerprint_read(path, &error);
    if (!value)
        g_error("Cannot fingerprint %s: %s", path, error->message);
    return value;
}

int main(int argc, char **argv) {
    AudioFingerprint *original, *encoded, *shifted, *different, *shorter, *silence;
    FingerprintWorker *worker;
    FingerprintResult *result;
    char *root, *incomplete, *nested, *existing, *source, *target, *lock;
    char *contents;
    gsize length;
    char *saved_path;
    char *show, *symlink_path, *uncertain;
    int lock_fd;
    char *original_path = g_strdup(g_getenv("PATH"));
    RIP_MANAGER_INFO rmi = {0};
    TRACK_INFO track = {0};
    char fullpath[SR_MAX_PATH];
    assert(argc == 7);
    original = read_fingerprint(argv[1]);
    encoded = read_fingerprint(argv[2]);
    shifted = read_fingerprint(argv[3]);
    different = read_fingerprint(argv[4]);
    shorter = read_fingerprint(argv[5]);
    silence = read_fingerprint(argv[6]);
    assert(fingerprint_matches(original, encoded));
    assert(fingerprint_matches(original, shifted));
    assert(!fingerprint_matches(original, different));
    assert(!fingerprint_matches(original, shorter));
    assert(!fingerprint_matches(silence, silence));
    fingerprint_free(original);
    fingerprint_free(encoded);
    fingerprint_free(shifted);
    fingerprint_free(different);
    fingerprint_free(shorter);
    fingerprint_free(silence);

    root = g_dir_make_tmp("streamripper-fingerprint-test-XXXXXX", NULL);
    assert(root);
    incomplete = g_build_filename(root, "incomplete", NULL);
    nested = g_build_filename(root, "nested", NULL);
    existing = g_build_filename(nested, "song.mp3", NULL);
    source = g_build_filename(incomplete, "source.mp3", NULL);
    target = g_build_filename(root, "duplicate.aac", NULL);
    lock = g_build_filename(root, ".streamripper-fingerprint.lock", NULL);
    assert(g_mkdir(incomplete, 0700) == 0);
    assert(g_mkdir(nested, 0700) == 0);
    copy_file(argv[1], existing);
    copy_file(argv[2], source);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    assert(fingerprint_worker_submit(worker, source, target) == SR_SUCCESS);
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && result->duplicate && !strcmp(result->path, existing));
    assert(!g_file_test(target, G_FILE_TEST_EXISTS));
    assert(!g_file_test(source, G_FILE_TEST_EXISTS));
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);

    copy_file(argv[4], source);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    assert(fingerprint_worker_submit(worker, source, existing) == SR_SUCCESS);
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && !result->duplicate && strcmp(result->path, existing));
    assert(g_file_get_contents(result->path, &contents, &length, NULL));
    g_free(contents);
    assert(g_file_test(existing, G_FILE_TEST_IS_REGULAR));
    saved_path = g_strdup(result->path);
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);

    copy_file(argv[1], source);
    g_setenv("PATH", "/nonexistent", true);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    assert(fingerprint_worker_submit(worker, source, existing) == SR_SUCCESS);
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && !result->duplicate && strcmp(result->path, existing));
    assert(g_file_test(result->path, G_FILE_TEST_IS_REGULAR));
    assert(g_remove(result->path) == 0);
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);
    assert(g_remove(saved_path) == 0);
    assert(g_remove(existing) == 0);
    if (original_path)
        g_setenv("PATH", original_path, true);
    else
        g_unsetenv("PATH");
    g_free(original_path);

    show = g_build_filename(root, "show.mp3", NULL);
    symlink_path = g_build_filename(nested, "linked.mp3", NULL);
    uncertain = g_build_filename(incomplete, "old.mp3", NULL);
    copy_file(argv[1], show);
    copy_file(argv[1], uncertain);
    assert(symlink(argv[1], symlink_path) == 0);
    copy_file(argv[2], source);
    worker = fingerprint_worker_new(root, incomplete, show);
    assert(fingerprint_worker_submit(worker, source, target) == SR_SUCCESS);
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && !result->duplicate && !strcmp(result->path, target));
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);
    assert(g_remove(show) == 0);
    assert(g_remove(symlink_path) == 0);
    assert(g_remove(uncertain) == 0);
    assert(g_remove(target) == 0);
    g_free(show);
    g_free(symlink_path);
    g_free(uncertain);

    copy_file(argv[1], existing);
    copy_file(argv[1], source);
    lock_fd = g_open(lock, O_RDWR);
    assert(lock_fd >= 0 && flock(lock_fd, LOCK_EX) == 0);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    assert(fingerprint_worker_submit(worker, source, target) == SR_SUCCESS);
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && !result->duplicate && !result->error);
    assert(g_file_test(result->path, G_FILE_TEST_IS_REGULAR));
    assert(g_remove(result->path) == 0);
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);
    close(lock_fd);
    assert(g_remove(existing) == 0);

    copy_file(argv[1], existing);
    copy_file(argv[4], source);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    assert(fingerprint_worker_submit(worker, source, target) == SR_SUCCESS);
    result = NULL;
    for (int i = 0; i < 2000 && !result; i++) {
        result = fingerprint_worker_pop(worker);
        if (!result)
            g_usleep(10000);
    }
    assert(result && !result->duplicate && !result->error);
    fingerprint_result_free(result);
    copy_file(argv[4], existing);
    copy_file(argv[1], source);
    {
        char *second_target = g_build_filename(root, "changed.mp3", NULL);
        assert(fingerprint_worker_submit(worker, source, second_target) == SR_SUCCESS);
        fingerprint_worker_stop(worker);
        result = fingerprint_worker_pop(worker);
        assert(result && !result->duplicate && !result->error);
        assert(!strcmp(result->path, second_target));
        fingerprint_result_free(result);
        assert(g_remove(second_target) == 0);
        g_free(second_target);
    }
    fingerprint_worker_free(worker);
    assert(g_remove(target) == 0);
    assert(g_remove(existing) == 0);

    copy_file(argv[5], source);
    worker = fingerprint_worker_new(root, incomplete, NULL);
    {
        char *bad_target = g_build_filename(root, "missing", "song.mp3", NULL);
        assert(fingerprint_worker_submit(worker, source, bad_target) == SR_SUCCESS);
        g_free(bad_target);
    }
    fingerprint_worker_stop(worker);
    result = fingerprint_worker_pop(worker);
    assert(result && result->error && g_file_test(result->path, G_FILE_TEST_IS_REGULAR));
    assert(g_remove(result->path) == 0);
    fingerprint_result_free(result);
    fingerprint_worker_free(worker);

    {
        char *mock_dir = g_build_filename(root, "mock", NULL);
        char *mock_ffmpeg = g_build_filename(mock_dir, "ffmpeg", NULL);
        char *release = g_build_filename(root, "release", NULL);
        char *old_path = g_strdup(g_getenv("PATH"));
        char *outputs[9];
        gint64 start;
        int i, count = 0;
        assert(g_mkdir(mock_dir, 0700) == 0);
        assert(g_file_set_contents(
            mock_ffmpeg,
            "#!/bin/sh\nn=0\nwhile [ ! -e \"$FP_RELEASE\" ] && [ \"$n\" -lt 500 ]; do\n"
            "  /bin/sleep 0.02\n  n=$((n + 1))\ndone\nexit 1\n",
            -1, NULL));
        assert(g_chmod(mock_ffmpeg, 0700) == 0);
        g_setenv("FP_RELEASE", release, true);
        g_setenv("PATH", mock_dir, true);
        worker = fingerprint_worker_new(root, incomplete, NULL);
        start = g_get_monotonic_time();
        for (i = 0; i < 9; i++) {
            char *name = g_strdup_printf("queued-%d.mp3", i);
            outputs[i] = g_build_filename(root, name, NULL);
            g_free(name);
            copy_file(argv[5], source);
            assert(fingerprint_worker_submit(worker, source, outputs[i]) == SR_SUCCESS);
        }
        assert(g_get_monotonic_time() - start < 5 * G_USEC_PER_SEC);
        assert(g_file_test(outputs[8], G_FILE_TEST_IS_REGULAR));
        assert(g_file_set_contents(release, "", 0, NULL));
        fingerprint_worker_stop(worker);
        while ((result = fingerprint_worker_pop(worker))) {
            assert(!result->error && !result->duplicate);
            count++;
            fingerprint_result_free(result);
        }
        assert(count == 9);
        fingerprint_worker_free(worker);
        if (old_path)
            g_setenv("PATH", old_path, true);
        else
            g_unsetenv("PATH");
        g_unsetenv("FP_RELEASE");
        for (i = 0; i < 9; i++) {
            assert(g_remove(outputs[i]) == 0);
            g_free(outputs[i]);
        }
        assert(g_remove(release) == 0);
        assert(g_remove(mock_ffmpeg) == 0);
        assert(g_rmdir(mock_dir) == 0);
        g_free(old_path);
        g_free(release);
        g_free(mock_ffmpeg);
        g_free(mock_dir);
    }

    rmi.status_callback = record_result;
    strcpy(track.artist, "Artist");
    strcpy(track.title, "First");
    assert(filelib_init(&rmi, true, false, 0, false, false, CONTENT_TYPE_MP3, root, "%A - %T", "",
                        false, "Station") == SR_SUCCESS);
    assert(g_file_get_contents(argv[1], &contents, &length, NULL));
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, contents, length) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_FINGERPRINT, false, fullpath) == SR_SUCCESS);
    assert(!*fullpath);
    g_free(contents);
    strcpy(track.title, "Second");
    assert(g_file_get_contents(argv[2], &contents, &length, NULL));
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, contents, length) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_FINGERPRINT, false, fullpath) == SR_SUCCESS);
    g_free(contents);
    strcpy(track.title, "First");
    assert(g_file_get_contents(argv[4], &contents, &length, NULL));
    assert(filelib_start(&rmi, &track) == SR_SUCCESS);
    assert(filelib_write_track(&rmi, contents, length) == SR_SUCCESS);
    assert(filelib_end(&rmi, &track, OVERWRITE_FINGERPRINT, false, fullpath) == SR_SUCCESS);
    g_free(contents);
    filelib_shutdown(&rmi);
    assert(completed == 2 && duplicates == 1);
    {
        char *first = g_build_filename(root, "Artist - First.mp3", NULL);
        char *second = g_build_filename(root, "Artist - Second.mp3", NULL);
        char *version = g_build_filename(root, "Artist - First (1).mp3", NULL);
        assert(g_file_test(first, G_FILE_TEST_IS_REGULAR));
        assert(!g_file_test(second, G_FILE_TEST_EXISTS));
        assert(g_file_test(version, G_FILE_TEST_IS_REGULAR));
        assert(g_remove(first) == 0);
        assert(g_remove(version) == 0);
        g_free(first);
        g_free(second);
        g_free(version);
    }
    assert(g_remove(lock) == 0);
    assert(g_rmdir(incomplete) == 0);
    assert(g_rmdir(nested) == 0);
    assert(g_rmdir(root) == 0);
    g_free(saved_path);
    g_free(lock);
    g_free(target);
    g_free(source);
    g_free(existing);
    g_free(nested);
    g_free(incomplete);
    g_free(root);
    return 0;
}

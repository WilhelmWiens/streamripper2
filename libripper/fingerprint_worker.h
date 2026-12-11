#ifndef FINGERPRINT_WORKER_H
#define FINGERPRINT_WORKER_H

#include <stdbool.h>

#include "errors.h"

typedef struct FingerprintWorker FingerprintWorker;

typedef struct FingerprintResult {
    char *path;
    bool duplicate;
    bool error;
} FingerprintResult;

FingerprintWorker *fingerprint_worker_new(const char *root, const char *incomplete,
                                          const char *show);
error_code fingerprint_worker_submit(FingerprintWorker *worker, const char *source,
                                     const char *target);
FingerprintResult *fingerprint_worker_pop(FingerprintWorker *worker);
void fingerprint_result_free(FingerprintResult *result);
void fingerprint_worker_stop(FingerprintWorker *worker);
void fingerprint_worker_free(FingerprintWorker *worker);

#endif

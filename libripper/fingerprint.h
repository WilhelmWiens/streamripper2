#ifndef FINGERPRINT_H
#define FINGERPRINT_H

#include <glib.h>
#include <stdbool.h>

typedef struct AudioFingerprint AudioFingerprint;

AudioFingerprint *fingerprint_read(const char *path, GError **error);
bool fingerprint_is_usable(const AudioFingerprint *fingerprint);
bool fingerprint_matches(const AudioFingerprint *a, const AudioFingerprint *b);
void fingerprint_free(AudioFingerprint *fingerprint);

#endif

#include <assert.h>
#include <string.h>

#include "mchar.h"

int
main (void)
{
    char latin1[16];
    char truncated[4];
    char cue_text[16];
    char short_cue_text[3];
    const unsigned char expected_latin1[] = { 'K', 0xf6, 'n', 'i', 'g' };

    assert (id3v1_string_from_utf8 (latin1, sizeof (latin1),
                                    "K\xc3\xb6nig") == 5);
    assert (!memcmp (latin1, expected_latin1, sizeof (expected_latin1)));
    assert (latin1[sizeof (expected_latin1)] == 0);

    assert (id3v1_string_from_utf8 (truncated, sizeof (truncated),
                                    "W\xc3\xb6rter") == 3);
    assert (truncated[0] == 'W' && (unsigned char)truncated[1] == 0xf6);
    assert (truncated[2] == 'r' && truncated[3] == 0);

    assert (utf8_copy (cue_text, "K\xc3\xb6nig", sizeof (cue_text)) == 6);
    assert (!strcmp (cue_text, "K\xc3\xb6nig"));
    assert (utf8_copy (short_cue_text, "K\xc3\xb6", sizeof (short_cue_text))
            == 1);
    assert (!strcmp (short_cue_text, "K"));
    return 0;
}

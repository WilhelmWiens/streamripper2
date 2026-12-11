# Testing

The build requires a C compiler, make, pkg-config, GLib development headers
(GLib 2.52 or later), and FFmpeg development headers for libavformat,
libavcodec and libavutil. Tests also require Python 3, ffmpeg and ffprobe;
ffmpeg must provide the libmp3lame, aac and libvorbis encoders.
The FFmpeg failure-path tests require a linker supporting GNU --wrap.
They exercise Ogg remux failures and playlist recovery as well as input and
decoder errors. Core tests cover HTTP playlists, socket failures, output-file
versioning, raw ICY metadata and track splitting, metadata-free MP3/Ogg
buffering and preferences. The CLI tests check invalid invocations, splitpoint
options, timed stops, reconnects, and an HTTP index leading through an M3U
playlist to an audio stream.

The fingerprint tests generate synthetic audio and require an ffmpeg executable
with the Chromaprint muxer; matching tests are skipped if it is unavailable.
They check re-encoding, shifted boundaries, a distinct performance, partial
and silent audio, queued finalization, and the missing-executable fallback.
They also exercise cache invalidation, exclusions, lock contention, a full
queue and recovery from a failed move.
These fixtures do not establish that real-world fingerprint matches are
always correct.

Run the non-container tests from the project root:

    make test

The streaming smoke test checks cue and tag metadata but does not detect
every streamripper2 error, so a pass does not establish that track splitting
completed successfully.

Run line, function and branch coverage with GCC/gcov, lcov and genhtml:

    make coverage

This builds separately under build/coverage, runs the non-container suite,
and produces build/coverage/html/index.html. The 95% minimum applies to
executable lines across all first-party libripper and console C sources,
including unexecuted files; test code and external libraries are excluded.
Branch coverage over the same sources must be strictly above 80%.
The installed lcov must support --branch-coverage. Coverage measures
execution, not correctness.

To check the core tests with Valgrind:

    valgrind --error-exitcode=99 --leak-check=full \
        --errors-for-leak-kinds=definite --track-origins=yes ./tests/core_test

Run the separate container end-to-end suite with:

    make test-e2e

This requires Podman with working container networking, plus access to the
Ubuntu base image and its package repositories during the image build. It
starts a controlled ICY server with silence detection and a real Icecast
server without it, checks streamripper2 errors and recorded metadata, and
removes its containers and image afterward.

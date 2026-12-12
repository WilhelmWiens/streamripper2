# streamripper2

streamripper2 records compatible Shoutcast and Icecast audio streams and can
split recordings into tracks using stream metadata and silence detection. It is
derived from [Streamripper](https://github.com/streamripper/streamripper).

## Differences from Streamripper

Compared with the original repository's
[`master` at 248f771](https://github.com/streamripper/streamripper/tree/248f771250998e38a2d8212aa43ccc4a516f853b):

- The build uses Make, GLib and FFmpeg libraries instead of the original CMake
  build and libmad/ogg/vorbis audio dependencies. This project targets
  Unix-like systems; the original Windows and Winamp plugin projects are not
  included.
- The original relay server and NSV support are not included. The supported
  audio formats are MP3, AAC and Ogg Vorbis.
- `-o fingerprint` can discard high-confidence duplicate recordings using
  local audio fingerprints. It requires an `ffmpeg` executable with the
  Chromaprint muxer. Fingerprints are approximate: false matches and missed
  duplicates are possible. Uncertain recordings are kept; back up recordings
  if losing one would matter.
- `--xs_min_volume` sets the silence threshold (all `--xs_*` options can also
  be written with hyphens, e.g. `--xs-offset`). The opt-in
  `--cleanup-incomplete[=days]` removes old incomplete audio files; see the
  manual for its safeguards and limitations.
- The project includes automated unit and streaming tests, and scripts to
  build Debian and RPM packages.

## Build and install

You need a C compiler, Make, pkg-config, GLib development headers (2.52 or
later), and FFmpeg development headers for libavformat, libavcodec and
libavutil.

```sh
make
sudo make install
```

By default installation uses `/usr/local`; use `make PREFIX=/usr install` to
choose another prefix. To stage installation for packaging, also set
`DESTDIR`.

## Usage

```sh
streamripper2 URL
streamripper2 URL -d /path/to/recordings
streamripper2 URL -l 3600
streamripper2 -h
```

See `man streamripper2` after installation or
[streamripper2.1](streamripper2.1) for the full option reference.
Only record streams when you have permission to do so.

The existing Streamripper preference location and recovery-file names are
retained for compatibility. In fingerprint mode, interrupted work or a
failed final move may leave `.streamripper-pending-*` files in the incomplete
directory; inspect and recover them manually. No audio is sent online for
fingerprinting.

## Tests and releases

Run `make test` for the non-container suite. Tests also require Python 3,
`ffmpeg`, `ffprobe`, and the encoders described in [tests/README.md](tests/README.md).
See that file for coverage, Valgrind, and container end-to-end testing.
`./release.sh` builds Debian and RPM packages when the required native
packaging tools are installed. Set `PACKAGE_FORMAT=deb` or `PACKAGE_FORMAT=rpm`
to build only the native package on Ubuntu or Fedora, respectively.

To publish a release, update `SRVERSION` in `libripper/version.h`, commit the
change, then push a matching tag (for example, `v2.0.0`). GitHub Actions selects
the latest three stable Fedora releases and the latest Ubuntu LTS and newest
Ubuntu release, runs the tests and builds native packages in their containers,
then publishes them to the GitHub release. Fedora RPMs can use compatible
FFmpeg libraries from Fedora or RPM Fusion.
The release workflow also builds Debian GNU/Linux 13 (`debian13`) packages,
which are compatible with Debian-based systems such as OpenMediaVault 8.8.
The release script also passes this version to the RPM spec; when invoking
`rpmbuild` directly, supply `_version` with `--define`.

## License and credits

streamripper2 is distributed under GPL-2.0-only; see [LICENSE](LICENSE).
Copyright (C) 2000-2002 Jon Clegg, 2004-2009 Gregory C. Sharp, and
2026 Streamripper2 contributors.
GLib and FFmpeg are external dependencies with their own licenses; they are
listed in the CycloneDX software bill of materials
[sbom.cdx.json](sbom.cdx.json). Preserve the copyright and contributor notices
in the source, [CHANGES.md](CHANGES.md), and [THANKS.md](THANKS.md).

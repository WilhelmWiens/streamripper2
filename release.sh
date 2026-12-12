#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
VERSION=${VERSION:-$(sed -n 's/^#define SRVERSION[[:space:]]*"\([^"]*\)".*/\1/p' \
	"$ROOT/libripper/version.h")}
OUTPUT=${OUTPUT:-"$ROOT/dist"}
JOBS=${JOBS:-1}
PACKAGE_FORMAT=${PACKAGE_FORMAT:-all}

if [ -z "$VERSION" ]; then
	echo "Unable to determine release version" >&2
	exit 1
fi

require_command()
{
	command -v "$1" >/dev/null 2>&1 || {
		echo "$1 is required to build release packages" >&2
		exit 1
	}
}

require_command make
require_command sed
case "$PACKAGE_FORMAT" in
	all|deb|rpm) ;;
	*) echo "Unknown package format: $PACKAGE_FORMAT" >&2; exit 1 ;;
esac
if [ "$PACKAGE_FORMAT" != rpm ]; then
	require_command dpkg-deb
	require_command dpkg
	require_command objdump
	require_command paste
fi
if [ "$PACKAGE_FORMAT" != deb ]; then
	require_command rpmbuild
	require_command tar
fi

mkdir -p "$OUTPUT"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/streamripper2-release.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

if [ "$PACKAGE_FORMAT" != rpm ]; then
make -C "$ROOT" -j"$JOBS" BUILD="$WORK/build" PROGRAM="$WORK/streamripper2" \
	PREFIX=/usr DESTDIR="$WORK/deb" install

DEB_ROOT="$WORK/deb"
install -D -m 0644 "$ROOT/LICENSE" \
	"$DEB_ROOT/usr/share/doc/streamripper2/copyright"
install -D -m 0644 "$ROOT/README.md" \
	"$DEB_ROOT/usr/share/doc/streamripper2/README.md"
install -D -m 0644 "$ROOT/sbom.cdx.json" \
	"$DEB_ROOT/usr/share/doc/streamripper2/sbom.cdx.json"
install -D -m 0644 "$ROOT/CHANGES.md" \
	"$DEB_ROOT/usr/share/doc/streamripper2/CHANGES.md"
mkdir -p "$DEB_ROOT/DEBIAN"
ARCH=$(dpkg --print-architecture)
DEB_DEPENDS=$(
	objdump -p "$WORK/streamripper2" |
	awk '$1 == "NEEDED" { print $2 }' |
	while IFS= read -r soname; do
		case "$soname" in
			libavformat.so.*) printf 'libavformat%s\n' "${soname#libavformat.so.}" ;;
			libavcodec.so.*) printf 'libavcodec%s\n' "${soname#libavcodec.so.}" ;;
			libavutil.so.*) printf 'libavutil%s\n' "${soname#libavutil.so.}" ;;
			libglib-2.0.so.*) printf 'libglib2.0-0t64 | libglib2.0-0\n' ;;
			libc.so.*|libm.so.*|libpthread.so.*|libdl.so.*|librt.so.*) printf 'libc6\n' ;;
			*) printf '__UNKNOWN__%s\n' "$soname" ;;
		esac
	done | sort -u | paste -sd, -
)
case "$DEB_DEPENDS" in
	*__UNKNOWN__*)
		echo "Cannot map Debian dependency in: $DEB_DEPENDS" >&2
		exit 1
		;;
esac
cat >"$DEB_ROOT/DEBIAN/control" <<EOF
Package: streamripper2
Version: $VERSION
Section: sound
Priority: optional
Architecture: $ARCH
Depends: $DEB_DEPENDS
Maintainer: Streamripper contributors
Description: Record Shoutcast and Icecast streams
 Streamripper2 records streams in their native format and can split tracks
 using stream metadata and silence detection.
EOF
dpkg-deb --build --root-owner-group "$DEB_ROOT" \
	"$OUTPUT/streamripper2_${VERSION}_${ARCH}.deb"
fi

if [ "$PACKAGE_FORMAT" != deb ]; then
TARBALL="$WORK/streamripper2-$VERSION.tar.gz"
tar -czf "$TARBALL" \
	--transform "s,^,streamripper2-$VERSION/," \
	--exclude='./build' \
	--exclude='./tests/fixtures' \
	--exclude='./tests/__pycache__' \
	--exclude='./tests/core_test' \
	--exclude='./tests/encoding_test' \
	--exclude='./tests/ffmpeg_stream_test' \
	--exclude='./tests/fingerprint_test' \
	--exclude='./tests/ripstream_test' \
	-C "$ROOT" \
	.clang-format .gitignore CHANGES.md LICENSE Makefile README.md THANKS.md sbom.cdx.json \
	parse_rules.txt release.sh streamripper2.1 console libripper tests packaging

RPM_TOP="$WORK/rpm"
mkdir -p "$RPM_TOP/BUILD" "$RPM_TOP/BUILDROOT" "$RPM_TOP/RPMS" \
	"$RPM_TOP/SOURCES" "$RPM_TOP/SPECS" "$RPM_TOP/SRPMS"
cp "$TARBALL" "$RPM_TOP/SOURCES/"
rpmbuild -bb \
	--define "_topdir $RPM_TOP" \
	--define "_version $VERSION" \
	--define "_builddir $RPM_TOP/BUILD" \
	--define "_rpmdir $RPM_TOP/RPMS" \
	--define "_srcrpmdir $RPM_TOP/SRPMS" \
	"$ROOT/packaging/streamripper2.spec"
find "$RPM_TOP/RPMS" -type f -name '*.rpm' -exec cp {} "$OUTPUT/" \;
fi

echo "Created packages in $OUTPUT"

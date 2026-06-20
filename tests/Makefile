CC = gcc
PYTHON ?= python3
PKGCONFIG = pkg-config
FFMPEG_PKGS = libavformat libavcodec libavutil
GLIB_CFLAGS = $(shell $(PKGCONFIG) --cflags glib-2.0)
GLIB_LIBS = $(shell $(PKGCONFIG) --libs glib-2.0)
FFMPEG_CFLAGS = $(shell $(PKGCONFIG) --cflags $(FFMPEG_PKGS))
FFMPEG_LIBS = $(shell $(PKGCONFIG) --libs $(FFMPEG_PKGS))
LIBRIPPER_PATH = ../build

CFLAGS = -Wall -Wextra -I../libripper $(GLIB_CFLAGS) $(FFMPEG_CFLAGS)
LDLIBS = $(LIBRIPPER_PATH)/libripper.a -lm $(GLIB_LIBS) $(FFMPEG_LIBS)

.PHONY: all test clean

all: ffmpeg_stream_test fixtures/test.mp3 fixtures/silence.mp3 \
	fixtures/test.aac fixtures/test.ogg fixtures/test.pls fixtures/test.m3u

test: all
	./ffmpeg_stream_test fixtures/test.mp3 fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg
	./ffmpeg_stream_test fixtures/test.pls fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg
	./ffmpeg_stream_test fixtures/test.m3u fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg
	$(MAKE) -C .. >/dev/null
	for media in mp3 aac ogg; do \
		output=$$(mktemp -d); \
		../streamripper fixtures/test.$$media -d "$$output" \
			-c -a show -A >/dev/null; \
		ffprobe -v error -show_entries format=format_name \
			-of default=nw=1 "$$output/show.$$media" >/dev/null || exit 1; \
		rm -rf "$$output"; \
	done
	$(PYTHON) icy_server.py 19876 fixtures/test.mp3 & server=$$!; \
		output=$$(mktemp -d); \
		sleep 1; ../streamripper \
		http://127.0.0.1:19876/stream -d "$$output" -c -l 1 \
		-a show -A >/dev/null; \
		status=$$?; wait $$server; \
		ffprobe -v error -show_entries format=format_name \
		-of default=nw=1 "$$output/show.mp3" | grep -q '^format_name=mp3' || \
		status=1; rm -rf "$$output"; test $$status -eq 0

ffmpeg_stream_test: ffmpeg_stream_test.c $(LIBRIPPER_PATH)/libripper.a
	$(CC) $(CFLAGS) $< $(LDLIBS) -o $@

$(LIBRIPPER_PATH)/libripper.a:
	$(MAKE) -C ..

fixtures/test.mp3:
	mkdir -p fixtures
	ffmpeg -hide_banner -loglevel error -f lavfi \
		-i "sine=frequency=440:duration=1:sample_rate=44100" \
		-ac 2 -codec:a libmp3lame fixtures/test.mp3

fixtures/silence.mp3:
	mkdir -p fixtures
	ffmpeg -hide_banner -loglevel error -f lavfi \
		-i "aevalsrc=if(between(t\,1\,2)\,0\,0.5*sin(2*PI*440*t)):s=44100:d=3" \
		-ac 2 -codec:a libmp3lame fixtures/silence.mp3

fixtures/test.aac:
	mkdir -p fixtures
	ffmpeg -hide_banner -loglevel error -f lavfi \
		-i "sine=frequency=440:duration=1:sample_rate=44100" \
		-ac 2 -codec:a aac -f adts fixtures/test.aac

fixtures/test.ogg:
	mkdir -p fixtures
	ffmpeg -hide_banner -loglevel error -f lavfi \
		-i "sine=frequency=440:duration=1:sample_rate=44100" \
		-ac 2 -codec:a libvorbis fixtures/test.ogg

fixtures/test.pls:
	mkdir -p fixtures
	printf '[playlist]\nNumberOfEntries=1\nFile1=$(CURDIR)/fixtures/test.mp3\n' \
		> fixtures/test.pls

fixtures/test.m3u:
	mkdir -p fixtures
	printf '$(CURDIR)/fixtures/test.mp3\n' > fixtures/test.m3u

clean:
	rm -f ffmpeg_stream_test fixtures/test.mp3 fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg fixtures/test.pls fixtures/test.m3u

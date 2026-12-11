CC = gcc
PYTHON ?= python3
PKGCONFIG = pkg-config
FFMPEG_PKGS = libavformat libavcodec libavutil
GLIB_CFLAGS = $(shell $(PKGCONFIG) --cflags glib-2.0)
GLIB_LIBS = $(shell $(PKGCONFIG) --libs glib-2.0)
FFMPEG_CFLAGS = $(shell $(PKGCONFIG) --cflags $(FFMPEG_PKGS))
FFMPEG_LIBS = $(shell $(PKGCONFIG) --libs $(FFMPEG_PKGS))
LIBRIPPER_PATH ?= ../build
STREAMRIPPER ?= ../streamripper2
TEST_BUILD ?= .

WERROR ?= -Werror
CFLAGS = -Wall -Wextra -Wshadow -Wcast-qual $(WERROR) -I../libripper $(GLIB_CFLAGS) $(FFMPEG_CFLAGS) $(EXTRA_CFLAGS)
LDLIBS = $(LIBRIPPER_PATH)/libripper.a -lm $(GLIB_LIBS) $(FFMPEG_LIBS) $(EXTRA_LDFLAGS)

.PHONY: all test test-e2e clean

all: $(TEST_BUILD)/ffmpeg_stream_test $(TEST_BUILD)/encoding_test $(TEST_BUILD)/core_test \
	$(TEST_BUILD)/ripstream_test $(TEST_BUILD)/fingerprint_test fixtures/test.mp3 fixtures/silence.mp3 \
	fixtures/test.aac fixtures/test.ogg fixtures/test.pls fixtures/test.m3u \
	fixtures/tagged.mp3 fixtures/unsupported.wav

test: all
	sh coverage_gate_test.sh
	$(TEST_BUILD)/encoding_test
	$(TEST_BUILD)/core_test
	$(TEST_BUILD)/ripstream_test
	$(PYTHON) fingerprint_test.py $(TEST_BUILD)/fingerprint_test
	$(PYTHON) cli_test.py $(STREAMRIPPER)
	$(TEST_BUILD)/ffmpeg_stream_test fixtures/test.mp3 fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg fixtures/tagged.mp3 fixtures/unsupported.wav
	$(TEST_BUILD)/ffmpeg_stream_test fixtures/test.pls fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg fixtures/tagged.mp3 fixtures/unsupported.wav
	$(TEST_BUILD)/ffmpeg_stream_test fixtures/test.m3u fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg fixtures/tagged.mp3 fixtures/unsupported.wav
	$(PYTHON) formats_test.py $(STREAMRIPPER)
	$(PYTHON) stream_test.py $(STREAMRIPPER)
	$(PYTHON) stream_test.py $(STREAMRIPPER) fingerprint

test-e2e: fixtures/test.mp3
	$(PYTHON) podman_test.py $(STREAMRIPPER)

$(TEST_BUILD)/ffmpeg_stream_test: ffmpeg_stream_test.c $(LIBRIPPER_PATH)/libripper.a
	mkdir -p $(TEST_BUILD)
	$(CC) $(CFLAGS) $< $(LDLIBS) -Wl,--wrap=av_mallocz -Wl,--wrap=av_malloc \
		-Wl,--wrap=av_packet_alloc -Wl,--wrap=avformat_alloc_context \
		-Wl,--wrap=avformat_open_input -Wl,--wrap=avformat_find_stream_info \
		-Wl,--wrap=av_find_best_stream -Wl,--wrap=avio_alloc_context \
		-Wl,--wrap=av_frame_alloc -Wl,--wrap=avcodec_alloc_context3 \
		-Wl,--wrap=avcodec_parameters_to_context -Wl,--wrap=avcodec_open2 \
		-Wl,--wrap=avcodec_send_packet -Wl,--wrap=avcodec_receive_frame \
		-Wl,--wrap=av_read_frame \
		-Wl,--wrap=avio_open2 -Wl,--wrap=avio_read -Wl,--wrap=realloc \
		-Wl,--wrap=avformat_alloc_output_context2 -Wl,--wrap=av_packet_clone \
		-Wl,--wrap=avformat_new_stream -Wl,--wrap=avcodec_parameters_copy \
		-Wl,--wrap=avformat_write_header \
		-Wl,--wrap=av_interleaved_write_frame -o $@

$(TEST_BUILD)/encoding_test: encoding_test.c $(LIBRIPPER_PATH)/libripper.a
	mkdir -p $(TEST_BUILD)
	$(CC) $(CFLAGS) $< $(LDLIBS) -o $@

$(TEST_BUILD)/core_test: core_test.c $(LIBRIPPER_PATH)/libripper.a
	mkdir -p $(TEST_BUILD)
	$(CC) $(CFLAGS) $< $(LDLIBS) -Wl,--wrap=pipe -o $@

$(TEST_BUILD)/ripstream_test: ripstream_test.c $(LIBRIPPER_PATH)/libripper.a
	mkdir -p $(TEST_BUILD)
	$(CC) $(CFLAGS) $< $(LDLIBS) -o $@

$(TEST_BUILD)/fingerprint_test: fingerprint_test.c $(LIBRIPPER_PATH)/libripper.a
	mkdir -p $(TEST_BUILD)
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

fixtures/tagged.mp3: fixtures/test.mp3
	ffmpeg -hide_banner -loglevel error -y -i fixtures/test.mp3 -c copy \
		-metadata title="A test title" fixtures/tagged.mp3

fixtures/unsupported.wav: fixtures/test.mp3
	ffmpeg -hide_banner -loglevel error -y -i fixtures/test.mp3 -c:a pcm_s16le fixtures/unsupported.wav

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
	rm -f ffmpeg_stream_test encoding_test core_test ripstream_test fingerprint_test \
		fixtures/test.mp3 fixtures/silence.mp3 \
		fixtures/test.aac fixtures/test.ogg fixtures/test.pls fixtures/test.m3u \
		fixtures/tagged.mp3 fixtures/unsupported.wav

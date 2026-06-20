PKG_CONFIG ?= pkg-config
PKGS = glib-2.0 libavformat libavcodec libavutil

ifeq ($(shell $(PKG_CONFIG) --exists $(PKGS) && echo yes),)
$(error Development packages for $(PKGS) are required)
endif

PREFIX ?= /usr/local
BUILD = build

CC ?= gcc
CFLAGS ?= -g -O2
CFLAGS += -Wall -Wextra -MMD -MP -Ilibripper $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS = $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm -pthread

LIB_SRCS = $(wildcard libripper/*.c)
LIB_OBJS = $(LIB_SRCS:libripper/%.c=$(BUILD)/%.o)
LIB = $(BUILD)/libripper.a

.PHONY: all test install clean

all: streamripper

streamripper: $(BUILD)/streamripper.o $(LIB)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(LIB): $(LIB_OBJS)
	ar rcs $@ $^

$(BUILD)/%.o: libripper/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/streamripper.o: console/streamripper.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $@

test: streamripper
	$(MAKE) -C tests test

install: streamripper
	install -D -m 755 streamripper $(DESTDIR)$(PREFIX)/bin/streamripper
	install -D -m 644 streamripper.1 $(DESTDIR)$(PREFIX)/share/man/man1/streamripper.1

clean:
	rm -rf $(BUILD) streamripper
	$(MAKE) -C tests clean

-include $(wildcard $(BUILD)/*.d)

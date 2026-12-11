PKG_CONFIG ?= pkg-config
PKGS = glib-2.0 libavformat libavcodec libavutil

ifeq ($(shell $(PKG_CONFIG) --exists $(PKGS) && echo yes),)
$(error Development packages for $(PKGS) are required)
endif

PREFIX ?= /usr/local
BUILD ?= build
PROGRAM ?= streamripper2

CC ?= gcc
CFLAGS ?= -g -O2
WERROR ?= -Werror
CFLAGS += -Wall -Wextra -Wshadow -Wcast-qual $(WERROR) -MMD -MP -Ilibripper $(shell $(PKG_CONFIG) --cflags $(PKGS))
CFLAGS += $(EXTRA_CFLAGS)
LDFLAGS += $(EXTRA_LDFLAGS)
LDLIBS = $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm -pthread

LIB_SRCS = $(wildcard libripper/*.c)
LIB_OBJS = $(LIB_SRCS:libripper/%.c=$(BUILD)/%.o)
LIB = $(BUILD)/libripper.a

.PHONY: all test test-e2e coverage format format-check install clean

all: $(PROGRAM)

$(PROGRAM): $(BUILD)/streamripper2.o $(LIB)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(LIB): $(LIB_OBJS)
	ar rcs $@ $^

$(BUILD)/%.o: libripper/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/streamripper2.o: console/streamripper2.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD):
	mkdir -p $@

test: $(PROGRAM)
	$(MAKE) -C tests test LIBRIPPER_PATH=../$(BUILD) STREAMRIPPER=../$(PROGRAM)

test-e2e: $(PROGRAM)
	$(MAKE) -C tests test-e2e STREAMRIPPER=../$(PROGRAM)

format:
	find console libripper tests -type f \( -name '*.c' -o -name '*.h' \) \
		-exec clang-format -i {} +

format-check:
	@command -v clang-format >/dev/null || \
		{ echo "clang-format is required for format-check" >&2; exit 1; }
	@status=0; \
	for file in $$(find console libripper tests -type f \( -name '*.c' -o -name '*.h' \)); do \
		clang-format --dry-run --Werror "$$file" || status=1; \
	done; \
	exit $$status

coverage:
	$(MAKE) BUILD=build/coverage PROGRAM=build/coverage/streamripper2 \
		EXTRA_CFLAGS="--coverage -O0" EXTRA_LDFLAGS="--coverage" all
	lcov --zerocounters --directory build/coverage
	lcov --capture --initial --branch-coverage --directory build/coverage \
		--include '*/libripper/*.c' --include '*/console/*.c' \
		--output-file build/coverage/baseline.info
	$(MAKE) -C tests test LIBRIPPER_PATH=../build/coverage \
		STREAMRIPPER=../build/coverage/streamripper2 TEST_BUILD=../build/coverage/tests \
		EXTRA_CFLAGS="--coverage -O0" EXTRA_LDFLAGS="--coverage"
	lcov --capture --branch-coverage --directory build/coverage \
		--include '*/libripper/*.c' --include '*/console/*.c' \
		--output-file build/coverage/run.info
	lcov --add-tracefile build/coverage/baseline.info \
		--add-tracefile build/coverage/run.info --branch-coverage \
		--output-file build/coverage/coverage.info
	genhtml --branch-coverage --output-directory build/coverage/html build/coverage/coverage.info
	lcov --summary build/coverage/coverage.info --branch-coverage
	awk -f tests/coverage_gate.awk build/coverage/coverage.info

install: $(PROGRAM)
	install -D -m 755 $(PROGRAM) $(DESTDIR)$(PREFIX)/bin/streamripper2
	install -D -m 644 streamripper2.1 $(DESTDIR)$(PREFIX)/share/man/man1/streamripper2.1

clean:
	rm -rf $(BUILD) streamripper2
	$(MAKE) -C tests clean

-include $(wildcard $(BUILD)/*.d)

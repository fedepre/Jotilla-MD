# macOS only. Windows continues to use build.cmd.
ARCH ?= $(shell uname -m)
MIN_MACOS := 13.0
OUT := build/macos/$(ARCH)
APP := $(OUT)/Jotilla MD.app
APP_STAMP := $(OUT)/.jotilla-md-app.stamp
CC := xcrun clang
COMMON := -arch $(ARCH) -mmacosx-version-min=$(MIN_MACOS) -O2 -Wall -Wextra -Werror -Isrc
CFLAGS := $(COMMON) -std=c17
OBJCFLAGS := $(COMMON) -fobjc-arc -fblocks
FRAMEWORKS := -framework AppKit -framework Carbon -framework ServiceManagement -framework QuartzCore -framework CoreServices
CORE := src/date.c src/colors.c
CORE_C := src/core/md_doc.c src/core/md_format.c src/core/json_lite.c src/core/config_routes.c
MAC := $(filter-out src/macos/main.m,$(wildcard src/macos/*.m))
CORE_OBJECTS := $(CORE_C:%.c=$(OUT)/%.o)
OBJECTS := $(CORE:%.c=$(OUT)/%.o) $(CORE_OBJECTS) $(MAC:%.m=$(OUT)/%.o)
SIGN_IDENTITY ?= -

.PHONY: all run preview test test-core ui-test profile smoke-test analyze universal package
all: $(APP_STAMP)

$(OUT)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(OUT)/%.o: %.m
	@mkdir -p $(dir $@)
	$(CC) $(OBJCFLAGS) -MMD -MP -c $< -o $@

$(OUT)/Jotilla.icns: assets/jotilla.png tools/macos/icon.sh
	@mkdir -p $(OUT)
	sh tools/macos/icon.sh assets/jotilla.png $(OUT)

$(APP_STAMP): $(OBJECTS) $(OUT)/src/macos/main.o src/macos/Info.plist $(OUT)/Jotilla.icns Makefile
	@mkdir -p "$(APP)/Contents/MacOS" "$(APP)/Contents/Resources"
	$(CC) $(COMMON) $(OBJECTS) $(OUT)/src/macos/main.o $(FRAMEWORKS) -o "$(APP)/Contents/MacOS/Jotilla"
	cp src/macos/Info.plist "$(APP)/Contents/Info.plist"
	cp $(OUT)/Jotilla.icns "$(APP)/Contents/Resources/Jotilla.icns"
	@xattr -cr "$(APP)" 2>/dev/null || true
	codesign --force --sign "$(SIGN_IDENTITY)" --options runtime "$(APP)"
	@touch "$(APP_STAMP)"

run: all
	open "$(APP)"

preview: all
	@mkdir -p notes/macOS-preview.jotillaarchive
	open "$(APP)" --args --portable --archive "$(CURDIR)/notes/macOS-preview.jotillaarchive"

$(OUT)/jotilla-tests: $(OBJECTS) $(OUT)/tests/macos/tests.o
	$(CC) $(COMMON) $^ $(FRAMEWORKS) -o $@

test: $(OUT)/jotilla-tests
	$(OUT)/jotilla-tests

$(OUT)/jotilla-core-tests: $(CORE_OBJECTS) $(OUT)/tests/core/test_core.o
	$(CC) $(CFLAGS) $^ -o $@

$(OUT)/jotilla-config-tests: $(CORE_OBJECTS) $(OUT)/tests/core/test_config_routes.o
	$(CC) $(CFLAGS) $^ -o $@

test-core: $(OUT)/jotilla-core-tests $(OUT)/jotilla-config-tests
	$(OUT)/jotilla-core-tests
	$(OUT)/jotilla-config-tests

$(OUT)/jotilla-ui-tests: $(OBJECTS) $(OUT)/tests/macos/ui.o
	$(CC) $(COMMON) $^ $(FRAMEWORKS) -o $@

ui-test: $(OUT)/jotilla-ui-tests
	$(OUT)/jotilla-ui-tests

profile: $(OUT)/jotilla-ui-tests
	JOTILLA_PROFILE=1 $(OUT)/jotilla-ui-tests

smoke-test: all
	@archive=$$(mktemp -d "$(CURDIR)/$(OUT)/smoke.XXXXXX"); \
	  "$(APP)/Contents/MacOS/Jotilla" --portable --archive "$$archive" --smoke-test

analyze:
	@mkdir -p $(OUT)/analysis
	@for source in $(MAC) src/macos/main.m; do \
	  $(CC) $(OBJCFLAGS) --analyze $$source -o $(OUT)/analysis/$$(basename $$source).plist || exit; \
	done

universal:
	$(MAKE) ARCH=arm64 all
	$(MAKE) ARCH=x86_64 all

package: universal
	SIGN_IDENTITY="$(SIGN_IDENTITY)" sh tools/macos/package.sh

-include $(OBJECTS:.o=.d) $(CORE_OBJECTS:.o=.d) $(OUT)/src/macos/main.d $(OUT)/tests/macos/tests.d $(OUT)/tests/macos/ui.d $(OUT)/tests/core/test_core.d $(OUT)/tests/core/test_config_routes.d

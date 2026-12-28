# hub-setup (the pages about drives), hub-copy and hub-clone (the work).
#
#   make                 for the Pi (needs libdrm)
#   make VIDEO=ppm       hub-setup for a PC: draws into picture files, keys from RHL_FAKE_INPUT
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g
VIDEO ?= drm
PLATFORM ?= ../../games/half-life/src/platform
COMMON ?= ../common
MENU ?= ../menu
BUILD ?= build-$(VIDEO)

SRCS := setup.c $(MENU)/screen.c $(PLATFORM)/scale.c $(PLATFORM)/present_queue.c $(PLATFORM)/video_$(VIDEO).c
ifeq ($(VIDEO),drm)
SRCS += $(PLATFORM)/input_evdev.c $(PLATFORM)/motion.c
DRM_CFLAGS := $(shell $(PKG_CONFIG) --cflags libdrm)
LIBS := $(shell $(PKG_CONFIG) --libs libdrm)
else
SRCS += $(PLATFORM)/input_script.c
endif
override CFLAGS += -std=gnu11 -Wall -Wextra

all: $(BUILD)/hub-setup $(BUILD)/hub-copy $(BUILD)/hub-clone

$(BUILD)/hub-setup: $(SRCS) $(wildcard $(MENU)/*.h $(COMMON)/*.h $(PLATFORM)/*.h)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DRM_CFLAGS) -I$(MENU) -I$(COMMON) -I$(PLATFORM) $(LDFLAGS) $(SRCS) -o $@ $(LIBS) -lm -lpthread

$(BUILD)/hub-copy: copy.c
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) copy.c -o $@

$(BUILD)/hub-clone: clone.c
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) clone.c -o $@

clean:
	rm -rf build-*

.PHONY: all clean

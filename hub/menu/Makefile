# hub-menu: the hub's menu, on Raspberry Half-Life's hardware layer.
#
#   make                 for the Pi (needs libdrm)
#   make VIDEO=ppm       for a PC: draws into picture files, keys from RHL_FAKE_INPUT
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -g
VIDEO ?= drm
PLATFORM ?= ../../games/half-life/src/platform
COMMON ?= ../common
BUILD ?= build-$(VIDEO)

SRCS := menu.c screen.c pointer.c $(COMMON)/settings.c $(COMMON)/games.c $(COMMON)/disks.c $(PLATFORM)/scale.c $(PLATFORM)/present_queue.c $(PLATFORM)/video_$(VIDEO).c
ifeq ($(VIDEO),drm)
SRCS += $(PLATFORM)/input_evdev.c $(PLATFORM)/motion.c
override CFLAGS += $(shell $(PKG_CONFIG) --cflags libdrm)
LIBS := $(shell $(PKG_CONFIG) --libs libdrm)
else
SRCS += $(PLATFORM)/input_script.c
endif
override CFLAGS += -std=gnu11 -Wall -Wextra -I. -I$(COMMON) -I$(PLATFORM)

$(BUILD)/hub-menu: $(SRCS) $(wildcard *.h $(COMMON)/*.h $(PLATFORM)/*.h)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRCS) -o $@ $(LIBS) -lm -lpthread

clean:
	rm -rf build-*

.PHONY: clean

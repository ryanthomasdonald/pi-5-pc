# hub-panel: the front of the case. No libraries: builds on a PC and on the Pi.
CFLAGS ?= -O2 -g
COMMON ?= ../common
override CFLAGS += -std=gnu11 -Wall -Wextra -I$(COMMON)
BUILD ?= build
SRCS = main.c panel.c pages.c face.c frame.c ssd1306.c lights.c fans.c button.c machine.c \
	$(COMMON)/games.c $(COMMON)/disks.c $(COMMON)/settings.c $(COMMON)/sensors.c

$(BUILD)/hub-panel: $(SRCS) $(wildcard *.h $(COMMON)/*.h)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRCS) -o $@ -lm

test: $(BUILD)/hub-panel
	python3 $(COMMON)/font.py --check
	$(BUILD)/hub-panel test

clean:
	rm -rf $(BUILD)

.PHONY: test clean

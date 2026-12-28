# hub-oled: the case's front screen. No libraries: builds on a PC and on the Pi.
CFLAGS ?= -O2 -g
COMMON ?= ../common
override CFLAGS += -std=gnu11 -Wall -Wextra -I$(COMMON)
BUILD ?= build
SRCS = main.c pages.c face.c frame.c ssd1306.c

$(BUILD)/hub-oled: $(SRCS) $(wildcard *.h $(COMMON)/*.h)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRCS) -o $@

test: $(BUILD)/hub-oled
	$(BUILD)/hub-oled test

clean:
	rm -rf $(BUILD)

.PHONY: test clean

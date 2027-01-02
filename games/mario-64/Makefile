# Raspberry Mario 64: the game, from the decompiled source and your own cartridge's data.
#
#   make                      for this computer, as the Pi does it (libdrm, alsa-lib)
#   make BACKEND=fake         without screen, sound card and controllers: for tests (scripts/)
#   make CROSS_COMPILE=aarch64-linux-gnu- CPU="-mcpu=cortex-a76"     for the Pi 5
#
# ROM: Super Mario 64, North America, 8 MB (.z64). Its pictures, sounds and animations become part
# of the program: that, and whatever it is put in, is for yourself alone. Neither is ever in git.
#
# In $(B): a copy of decomp/ with patches/ applied and src/ in it, and the program, $(B)/rm64.

HERE     := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
B        ?= $(HERE)/build
ROM      ?= $(HERE)/baserom.us.z64
BACKEND  ?= drm
CROSS_COMPILE ?=
CPU      ?= $(if $(CROSS_COMPILE),,-msse4.1)
MORE     ?=
HOST_CC  ?= gcc
HOST_CXX ?= g++

SHA1    := 9bef1128717f958171a4afac3ed78ee2bb4e86ce
TREE    := $(B)/sm64
PATCHES := $(sort $(wildcard $(HERE)/patches/*.patch))

all: $(B)/assets
	rsync -a --checksum --delete $(HERE)/src/ $(TREE)/src/pi/
	+env -u CC -u CXX -u CFLAGS -u CPPFLAGS -u LDFLAGS $(MAKE) -C $(TREE) TARGET_N64=0 COMPILER=gcc VERSION=us \
		GRUCODE=f3dex2 NOEXTRACT=1 PI_BACKEND=$(BACKEND) CROSS_COMPILE=$(CROSS_COMPILE) \
		HOST_CC="$(HOST_CC)" HOST_CXX="$(HOST_CXX)" PI_CFLAGS="$(CPU) $(MORE)"
	cp $(TREE)/build/us/rm64 $(B)/rm64

# (again when a patch changed: then only what it touches is compiled again)
$(B)/source: $(PATCHES) $(HERE)/Makefile
	@[ -e $(HERE)/decomp/Makefile ] || { echo "The source isn't here: git submodule update --init --depth 1" >&2; exit 1; }
	mkdir -p $(TREE)
	rsync -a --exclude=.git $(HERE)/decomp/ $(TREE)/
	set -e; for p in $(PATCHES); do patch -d $(TREE) -p1 -s -N --no-backup-if-mismatch -i $$p; done
	touch $@

$(B)/assets: $(B)/source
	@[ -e "$(ROM)" ] || { echo "Your Super Mario 64 is missing: $(ROM)" >&2; exit 1; }
	@echo "$(SHA1)  $(ROM)" | sha1sum -c --quiet - || { echo "$(ROM) has to be the North American version, as .z64 (sha1 $(SHA1))" >&2; exit 1; }
	cp "$(ROM)" $(TREE)/baserom.us.z64
	+env -u CC -u CXX -u CFLAGS -u CPPFLAGS -u LDFLAGS $(MAKE) -C $(TREE)/tools CC="$(HOST_CC)" CXX="$(HOST_CXX)" \
		textconv aifc_decode aiff_extract_codebook vadpcm_enc skyconv
	+env -u CC -u CXX -u CFLAGS -u CPPFLAGS -u LDFLAGS $(MAKE) -C $(TREE)/tools/sm64tools CC="$(HOST_CC)"
	cd $(TREE) && python3 extract_assets.py us > /dev/null
	touch $@

# The sound's way to the card and the rasterizer, each by itself, under the sanitizers (they found what made it hum)
test:
	mkdir -p $(B)
	$(HOST_CC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover -I$(HERE)/src -I$(HERE)/src/platform \
		-o $(B)/test_sound $(HERE)/test/test_sound.c $(HERE)/src/sound.c -lm
	$(B)/test_sound
	$(HOST_CC) -O1 -g $(if $(filter x86_64,$(shell uname -m)),-msse4.1) -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover \
		-I$(HERE)/src -I$(HERE)/src/platform -I$(HERE)/decomp/include -I$(HERE)/decomp/src \
		-o $(B)/test_rdp $(HERE)/test/test_rdp.c $(HERE)/src/rdp.c -lm -lpthread
	$(B)/test_rdp

clean:
	rm -rf $(B)

.PHONY: all test clean

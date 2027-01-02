# Raspberry Mario 64

A Raspberry Pi 5 that turns on into *Super Mario 64*, and nothing else: in the screen's own resolution and shape, with a real N64
controller.

It is the game itself, not an emulator: the [decompiled source code](https://github.com/n64decomp/sm64), built for the Pi's
processor. What the N64 did around it is done by this project's own code, which talks directly to the Linux kernel: DRM/KMS for the
picture, ALSA for the sound, evdev for the controllers. No desktop, no SDL, no OpenGL. It is a sibling of
[Raspberry DOOM](https://github.com/ryanthomasdonald/raspberry-doom),
[Raspberry Quake](https://github.com/ryanthomasdonald/raspberry-quake) and
[Raspberry Half-Life](https://github.com/ryanthomasdonald/raspberry-half-life), and shares its hardware layer with them.

> **Status: it plays on a real Pi 5**, at 1920x1200 and 60 pictures a second, with an N64 controller on a 4dapter and sound over HDMI, past
> King Bob-omb and King Whomp, and in Cool, Cool Mountain so far. See "How far it is".

* **60 pictures a second.** The game's world still moves 30 times a second, as on the N64: all that Mario does depends on it. Between
  every two of its steps another picture is drawn, with everything halfway from where it was to where it is. It costs no delay.
  Where there is no time for it, it is left out, and the game keeps its speed. `RM64_FPS=30` is as it was. Snow, shadows and the sky also
  move between whole units, which are one pixel on the N64 and five or more here.
* **Mario in full, near and far.** The N64 took a Mario with fewer corners from a few steps away on.
* **1920x1200, drawn by all four cores.** One of the N64's pixels is exactly 5x5 of the screen's. Textures and colors are as on the N64.
* **No gaps.** The levels have 5000 places where two surfaces do not quite meet, by a unit or two. One of the N64's pixels hid
  that, five across do not: there the sky shone through. Here each of the level's surfaces goes on a little, behind what is beside it.
* **Really wide**: on a 16:10 or 16:9 screen you see more at the sides, nothing is stretched. 4:3 is a setting.
* **Saves are ordinary `.eep` files**, as emulators and cartridge readers have them, in a folder on the card that any computer can open.
* **Made to have its plug pulled**: the card is written to only for the moment that the game saves.

## What you need

* A Raspberry Pi 5, a screen with HDMI, a microSD card (1 GB or more).
* **Your own *Super Mario 64***, the North American version, as an 8 MB `.z64` file
  (sha1 `9bef1128717f958171a4afac3ed78ee2bb4e86ce`). Its pictures, sounds and animations are not in this repository, and **the
  image you build has them in it: it is for yourself, not for passing on.**
* A controller: an N64 controller on a [4dapter](https://github.com/timville85/4dapter), or any USB gamepad. A keyboard works too.
* For sound: a screen that plays it over HDMI, or a USB sound card (used if there is one).

## Building the image

On a Linux computer with about 20 GB free and
[what Buildroot needs](https://buildroot.org/downloads/manual/manual.html#requirement):

```bash
git submodule update --init --depth 1
```

```bash
cp /path/to/your/game.z64 baserom.us.z64
```

```bash
scripts/build.sh
```

Write `output/images/sdcard.img` to the card with Raspberry Pi Imager ("Use custom"), put it in the Pi, switch on.

It is a development image: `root` can log in with the password `mario` over SSH (Ethernet) and on the serial console.
`RM64_RELEASE=1 scripts/build.sh` builds one without.

## Controls

| N64 | USB gamepad | Keyboard | |
|---|---|---|---|
| Stick | left stick | arrows, WASD | run |
| A | bottom button | X, Space | jump |
| B | left button (and right) | C, Ctrl | punch, grab |
| Z | triggers | Z, Shift | crouch |
| C buttons | right stick (top button: C up) | I J K L | camera |
| R, L | shoulder buttons | E, Q | camera mode |
| Start | Start | Enter | pause |
| L + R + Z + Start, held | the same | Esc | back to the title, from the beginning |

F3 switches the statistics. They are on at first: PICTURE is the time that one takes, of the time there is;
LATE, AT 30 (steps without a picture in between), WORLD, DRAWING and OVERDRAW say what a dip is made of. And
`slow-frames.txt` on the card has the same for each level, with where Mario was in the slowest moments (pause the game before you
pull the plug: that is when it is written).

**The 4dapter** is found by itself, now or when it is plugged in later, with any of its HID firmwares (default, Single, ALT,
4-player): in all of them the N64's socket is the last of the joysticks it shows, and its buttons are in the same order. The
firmware stretches the stick's 80 steps to 127; the game gets the 80 back. SNES, NES and Genesis controllers on its other sockets
can play as well, with L for Z, as far as their buttons go.

## Saves and settings

On the card's `MARIO64` drive:

* `Saves/mario64.eep`: all four files. Copy it before you write a new image to the card. A save from Mupen64Plus can be put in its place.
* `rm64.env`: the settings, each with an explanation: 4:3 or wide, a smaller picture, statistics, sound, and the developers' level select.

## How far it is

**Tried on a real Pi 5** (January 2027), at 1920x1200 and 60 pictures a second: Whomp's Fortress with its king, Cool, Cool Mountain and the
castle, 15,000 steps of the game without one late picture, or one left out. An average picture took 7 to 8 ms of the 16.7 there are, the
slowest 13. (Bob-omb Battlefield with its king was before that, and slower.) Snow, and Mario's shadow on lifts, still jittered: that is
mended since, but not tried there yet.

**Tried on a PC**:

* The title, its demos, a new game, the castle; every one of the 31 levels with random input, without a memory error (GCC's
  address and undefined behavior sanitizers), sound included.
* The program for the Pi's processor makes the same pictures and the same sound as the PC's, bit for bit (QEMU).
* The finished SD card image in an emulator: it starts into the game; a pretend 4dapter, with the real one's USB reports, is
  plugged in while it runs and plays; saves and `slow-frames.txt` get on the card.

**Not tried yet**: playing it through.

**How long a picture takes**, on a PC about as fast, at 1920x1200, with random input in the first area of 30 levels: 3 to 8 ms on average.
The slowest one was 16 ms, in Dire, Dire Docks (water before water); when King Bob-omb blows up it is less than 12.

**Not there**: Rumble.

## How it works

```
decomp/       the game: n64decomp/sm64, unchanged, pinned to a commit (submodule)
patches/      what had to change in it: little
src/          in the console's place
  console.c     the operating system's calls, the frame loop
  rsp_gfx.c     the graphics microcode: display lists, lights, clipping, textures
  rdp.c         the rasterizer: who is in front first, then each pixel once
  tween.c       the pictures between the game's steps
  rsp_audio.c   the audio microcode                     sound.c   to the sound card's rate
  pads.c        controllers                             save.c    the cartridge's memory
  slow.c        notes of what was slow: slow-frames.txt
  platform/     display, sound, keyboard, statistics: the siblings' hardware layer
buildroot/    the system (BR2_EXTERNAL)
test/         the image in an emulator, and a 4dapter that isn't there
```

* **The picture** is drawn in strips of 16 lines. Each core takes the next one and draws all that touches it in memory that
  fits its own cache, depth buffer included, then copies the finished lines to where the display reads them.
* **The sound** comes from the game's own synthesizer, through the microcode's commands, at 32 kHz.
* **The console's whole surface** is some 40 functions: the decompilation is that portable already.

### On a PC

```bash
make BACKEND=fake
```

builds the game without screen, sound card or controllers, for tests: `RM64_HEADLESS=1920x1200` and what `src/console.c` and
`src/pads.c` say about `RM64_FRAMES`, `RM64_SHOTS`, `RM64_SCRIPT` and `RM64_SOUND_TO`. Plain `make` has all of them, for a Linux text console.

The finished image, in an emulator (`test/kernel.sh` once, first):

```bash
test/emulate.py /tmp/try "wait 60 / pad 300 START / wait 5 / shot files"
```

## Licenses

This project's own code is under the [GPL, version 2](LICENSE). The decompiled source is published under CC0 by its authors. *Super Mario
64* and all that is in it belong to Nintendo. This is a fan project, and has nothing to do with Nintendo or with Raspberry Pi Ltd.

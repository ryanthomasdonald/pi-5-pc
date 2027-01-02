# Pi 5 PC

A Raspberry Pi 5 in a [Pironman 5](https://www.sunfounder.com/) case that turns on into a menu of four
classic games, and nothing else.

![The menu: Raspberry DOOM, Raspberry Quake, Raspberry Half-Life, Mario 64](docs/images/menu.png)

It is an operating system of its own, built with [Buildroot](https://buildroot.org/): no desktop, no package
manager, and nothing in the background but what the case and the network need. The games draw straight to the
screen and read the mouse and keyboard straight from the kernel.

## What it does

* **Four games, side by side:** [Raspberry DOOM](https://github.com/ryanthomasdonald/raspberry-doom),
  [Raspberry Quake](https://github.com/ryanthomasdonald/raspberry-quake),
  [Raspberry Half-Life](https://github.com/ryanthomasdonald/raspberry-half-life) and Super Mario 64 from
  [Raspberry 64](https://github.com/ryanthomasdonald/raspberry-64): the game itself, not an emulator, with an N64
  controller if you have an adapter for it.
* **HD at 60 frames a second.** Quake, Half-Life and Mario 64 run in up to 1920x1200, in widescreen, drawn by all four
  cores. On a Pi 5, an average frame takes about 7 ms in Quake, 7 to 9 ms in Half-Life and 7 to 8 ms in Mario 64; 60 FPS allows 16.7.
* **The case joins in.** Its little screen shows health, armor and ammo while you play (or stars and coins), and its lights take the game's
  color and flash when you're hurt. The fans follow the temperature. Holding the power button shuts down properly.
* **Settings on the TV**, with a mouse or a keyboard: fans, lights, front screen, network and Wi-Fi, sound,
  mouse, clock.
* **Made to have its plug pulled.** The system is never written to, and your drive only for the moment that something is
  saved.
* **Newer versions keep your things.** Write a new image onto the same card, and your games, saves and settings
  are still there.

![The case's front screen: the clock, Quake and Half-Life](docs/images/front.png)

| | |
|---|---|
| ![Settings for the case's lights](docs/images/lights.png) | ![Mixing a color, 0 to 255 for each channel](docs/images/user-color.png) |

## What you need

* A **Raspberry Pi 5**, a keyboard and a mouse, and a screen with HDMI. 1920x1200 and 1920x1080 are best; a 4K screen
  runs at 1080p.
* An **SD card** with 4 GB or more.
* **Your own copies of the games.** Only DOOM's shareware episode is built in.
* For Mario 64, if you like, a gamepad on USB, or an N64 controller on a [4dapter](https://github.com/timville85/4dapter). The
  keyboard works too, and the menu needs it.
* The **SunFounder Pironman 5** case, if you want the front screen, the lights and the case fans. Without it, everything
  else works the same.
* For sound: a TV or monitor that plays it over HDMI, or a USB sound card. The Pi 5 has no headphone jack.

## Getting started

There is no ready-made image to download: you build it, on a Linux computer with about 15 GB of free space and
[what Buildroot needs](https://buildroot.org/downloads/manual/manual.html#requirement). The first time takes long, as it
compiles everything, the compiler included.

```bash
git clone https://github.com/ryanthomasdonald/pi-5-pc
cd pi-5-pc
git submodule update --init --depth 1
hub/build.sh
```

For Mario 64 to be in it, put your own *Super Mario 64* (North America, `.z64`) at `games/n64/mario-64/baserom.us.z64` before the last
step. It is only needed to compile the game: its pictures, sounds and music are taken out again, and aren't in the image. Without
it, the hub is built without that game.

1. Write `output-hub/images/sdcard.img` to the card with Raspberry Pi Imager ("Use custom").
2. Start the Pi with it once. That turns the rest of the card into a drive called **HUBDATA**. DOOM's shareware episode
   can be played right away.
3. Put the card into your computer and copy your games to HUBDATA:

   | Game | Folder | What goes there |
   |---|---|---|
   | DOOM | `DOOM/WADs` | `DOOM.WAD`, `DOOM2.WAD`, add-ons |
   | Quake | `Quake/CD` or `Quake/id1` | the image of your CD (`.cue` and `.bin`), or the `id1` folder |
   | Half-Life | `Half-Life/valve` | the `valve` folder, for example from Steam, saved games included |
   | Mario 64 | `Mario-64` | your *Super Mario 64*, North America, as `.z64`, `.n64` or `.v64` |

4. Put it back into the Pi and play. The menu says what a game still needs.

You can also put the games on a USB stick and let the menu copy them.

> **The image you build this way is for development.** It has SSH on, with the password `hub` for `root`. Change it in
> Settings > Network before the Pi is in a network you share with others.

## How far it is

**Tried on a real Pi 5 in the case:** DOOM, Quake and Half-Life, the front screen, lights, fans and power button, Wi-Fi, the
settings with a mouse, and DOOM against another Pi over the network.

**Only tried in an emulator so far:** Mario 64 in this menu (its own SD card runs on a real Pi 5), installing it on an SSD in the case, and copying games from a USB stick.

**Not tried yet:** PWM fans with four wires in the case (they need some soldering, see
[`docs/HUB.md`](docs/HUB.md)), and an image without a login (`HUB_RELEASE=1 hub/build.sh`).

## How it's put together

| | |
|---|---|
| [`docs/HUB.md`](docs/HUB.md) | everything in detail: what was decided, why, and what was measured |
| `hub/` | the system: the menu, the settings, the case, the image, and an emulator to test it in |
| `games/` | the games, as submodules |
| the rest | [SunFounder's software for the Pironman 5](docs/PIRONMAN5.md) for Raspberry Pi OS, which this project started from. Nothing of it runs here. |

Without a Pi, `hub/test/emulate.py` starts the real image in QEMU, presses keys, moves the mouse and takes pictures.

## Licenses

SunFounder's software and this repository are under the [GPL, version 2](LICENSE). The games are programs of their own, each with its
own license; Half-Life's game code is Valve's SDK, so an image with it in may be given away, but not sold.

DOOM and Quake belong to id Software, Half-Life to Valve, Super Mario 64 to Nintendo. This is a fan project, and has nothing to do with them, with
SunFounder or with Raspberry Pi Ltd.

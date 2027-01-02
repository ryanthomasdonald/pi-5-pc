# The game hub: plan

One Raspberry Pi 5 in a SunFounder Pironman 5 case that starts into a menu of games:
Raspberry DOOM, Raspberry Quake, Raspberry Half-Life and Super Mario 64. No desktop, no package manager.
The case's screen, lights, fans and power button belong to it.

This file says what was found out, what was decided and why, and what comes next.
**Checked** means tried or read in the source; **to check** needs the real hardware.

## In short

* **The OS is ours, built with Buildroot**, as each of the three games already is. They
  share a kernel commit, a toolchain and a hardware layer (`src/platform`), and each has
  a Buildroot tree with a name of its own, so one build can take all three.
  **Checked:** it builds, and starts in an emulator (stage 1, below).
* **Nothing of SunFounder's software goes on it.** Theirs is a Python service for
  Raspberry Pi OS, with a database and a web page. What we need from it is which pin does
  what. The kernel we already use has a driver for nearly everything.
* **The SSD can wait.** The hub runs from an SD card first, on any Pi 5, without the case.

## The hardware (base Pironman 5)

From SunFounder's documentation (the `docs` branch of their repository), `pm_auto` (their
driver library) and `overlays/sunfounder-pironman5.dtbo`.

| Part | Wired to | How the hub drives it |
|---|---|---|
| Screen, 0.96", 128x64, white, SSD1306 | I2C bus 1, address 0x3C | `hub/panel`, through `/dev/i2c-1` |
| 4 WS2812 lights | GPIO 10 (jumper J9, upper pins) | `hub/panel`, through the kernel's `/dev/leds0`: `dtoverlay=ws2812-pio,gpio=10,num_leds=64` (room for more on RGB OUT) |
| 2 case fans, on or off only | GPIO 6, together (J9, lower pins) | `hub/panel`, through the kernel's `dtoverlay=gpio-fan,gpiopin=6,temp=60000` |
| PWM fans instead of those (4 wires, any speed) | GPIO 18, to be wired: "PWM fans in the case" | `hub/panel`, through the kernel's driver for such fans: `dtoverlay=hub-rear-fans` |
| Cooler's fan, with speed control | the Pi's fan connector | `hub/panel`, by temperature, through the kernel's driver for it |
| Power button | the Pi's own (J2 pads) | `hub/panel`: an input device, `pwr_button` |
| Infrared receiver, 38 kHz | GPIO 13 (jumper J8) | kernel: `dtoverlay=gpio-ir,gpio_pin=13` |
| M.2 slot, 2230 to 2280, PCIe 2.0 x1 | the Pi's PCIe connector | kernel, built in; `dtparam=pciex1` |
| Clock battery holder, CR1220 or ML1220 | the Pi's clock connector | kernel |

* **Don't use the kernel's own driver for the screen** (`ssd130x`). It makes the screen a
  display like a monitor, always "connected", and the games take the first display that is.
* **A CR1220 must not be charged**: never set `rtc_bbat_vchg` with one fitted.
* With a battery the clock is right at power-on. Half-Life now guesses it from the newest save.
* **No sound output**: no jack, no speaker. HDMI or a USB sound card, as on any Pi 5.
* The games only take over keyboards and mice, so the hub can read the power button while
  one runs (**checked** in `input_evdev.c`).

## How it fits together

```
 firmware -> kernel -> init
                        |-- hub-menu    on the TV: pick a game. Ends when one is picked
                        |     `-- rdoom-launch | rquake-launch | rhl-launch
                        |         (the menu comes back when the game ends)
                        |-- hub-net     the network, if there is to be one
                        `-- hub-panel   always running: screen, lights, fans, power button
                              ^
              /run/hub/now    |  "menu quake", "quake", "off"
              written by the menu and hub-launch; in /run/hub/status, how the game goes;
              in /run/hub/hub.env, the settings: hub-settings changes them there
```

* **One program has the TV at a time.** Raspberry DOOM's menu and game already take turns
  like this.
* **The panel is a process of its own**, so a game that crashes can't take the power button
  with it.
* **Power button**: a short press turns the page of the front screen (or lights it, when it is
  dark). Held for 2 s, it tells the game to end the way its own menu would, and when that is done
  the hub shuts down; after 10 s it does so anyway. Held for 5 s or more it cuts the power: that is
  the Pi itself. All this works on a Pi without the case, too.

### Nothing between a game and the hardware

The rule: **a game runs on the hub exactly as it does on its own image.** The same program,
started by the same launcher, opens the display (DRM/KMS), the keyboard and mouse (evdev) and
the sound (ALSA) itself, on the same kernel. The hub starts it, and waits for it to end.

* **The menu is gone while a game runs**: it ends and gives back the screen, the inputs and its
  memory first, as Raspberry DOOM's does.
* **The panel is all that is added.** All three games use every core, so it must not get in
  their way: it runs at idle priority (`SCHED_IDLE`, as DOOM's own background work does). Ten times
  a second it looks whether a number changed; it draws five times a second at most. On a PC that is
  1 ms of one core each second; sending what changed on the screen takes up to 19 ms more, nearly all
  of it spent asleep while the I2C controller works. **To check** on the Pi.
* **Games report through shared memory** (`hub/common/hub_status.h`): after each picture they store
  a few numbers, 8 ns on a PC, without files or system calls. The panel makes the rest out of them: the
  frame rate, that the player was hurt.
* **What isn't needed is off while playing**: copying from USB sticks, a file share, the infrared
  receiver. Wi-Fi that is switched off isn't there at all: its driver isn't loaded. The case's lights
  hold still in a game, unless one wants it otherwise.

**To prove it** on the Pi, before stage 2 counts as done: the same demo with the panel running and
with it stopped, and against the game's own image (`timedemo` with vsync off; Half-Life's
`slow-frames.txt`). Both the average and the slowest frames have to match, or the panel changes.

### What goes where

```
hub/build.sh                       builds the image
hub/external.*, configs/, board/   the Buildroot tree: kernel, boot files, image
hub/menu/                          the menu on the TV
hub/setup/                         the pages about drives, and what does the work; the settings
hub/panel/                         the front of the case: screen, lights, fans, power button
hub/common/                        what several of them need: the font, settings, sensors
hub/patches/                       the few changes of the games that only the hub needs, and one to the kernel
hub/test/                          boots the image in an emulator
games/doom, quake, half-life, n64  the games' repositories, as submodules
```

Submodules pin each game to a commit, so a hub image can always be built again. The games
keep working as images of their own.

### How the games fit in unchanged

* **Their own launchers start them.** Those have `/boot` written into them, where each game's
  card has its files. While a game runs, `hub-launch` gives its folder on the data drive that name as well
  (`mount --bind`: the same files, nothing in between). The games still make it writable
  only while they save.
* **`post-build.sh` adds what each game's image adds** around its packages: launchers, versions,
  DOOM's shareware episode and soundfont.
* **`hub/patches` has the little that is changed in them for the hub alone**: DOOM's menu gets a "Quit", as it had no way
  out; all three tell the panel how the game goes; their launchers know the data drive and leave the network to the hub; and
  Half-Life's statistics get the hub's font. (Half-Life's health and ammo are its game code's business: the engine reads them
  from the messages to the HUD.)
* **All that the hub improved in the games is in their own repositories now** (1 January 2027): the HD sizes, drawing on all cores,
  32-bit colour, saving in the background, the display chip, the HUD, scenes and saves of Half-Life, and what "The picture" below
  says. The patches for them are gone from here; the history has them. Until then they were `hub/patches/quake/0003` to `0007`,
  `half-life/0003` to `0008`, `doom/0004` and `0005` and `rhl-gamecode`.
* **For all three**: Half-Life's setting for the mouse (`usbhid.mousepoll=1`), and its safer loading
  of drivers at start-up.
* **When a game ends, nothing of it stays**: `hub-launch` ends what it left running and frees the
  sounds Half-Life keeps in memory.
* **DOOM and Quake switch the network on for multiplayer, and off after it** (`rdoom-net`, `rquake-net`), as
  their own release images have none. Here it is the hub's and stays: they only add an address, for
  two Pis with nothing but a cable.
* **DOOM's multiplayer plays with the standalone Raspberry DOOM from v2.0.1 on**: the lobby compares the version of the game
  itself (`LAN_GAME_VERSION`), not of the image.
* **Mario 64** (2 January 2027) is in `games/n64`, [raspberry-64](https://github.com/ryanthomasdonald/raspberry-64), which is to have more games
  of that console. It needs no patches but for the font of its statistics: it tells the panel how it goes by itself (`src/hub.c`; his
  stars, coins and lives are where others have armour, ammo and the CD's track), and its launcher finds all it needs in `/boot`.
* **Its program has the cartridge's pictures, sounds, music and animations in it**, 8 of 14 MB. They don't go into the image: after
  compiling, `cartridge/cartridge.c` cuts them out and notes where in the cartridge each piece is from (28,000 pieces of 16 bytes or
  more). When the game starts, its launcher puts the program together again in `/tmp`, from the player's own file in
  `HUBDATA/Mario-64`: 0.2 s on a PC, and the same program to the last bit (both are checked by SHA-1). Looked for afterwards, in pieces
  of 32 bytes: of 1,300 textures, samples and tunes nothing is left. What stays is what the decompiled source has in it: code, shapes,
  which sample an instrument plays. To compile it one needs the cartridge's file as well; without it `hub/build.sh` leaves the game out.
* **The menu's titles are 480 wide** now, not 640: four have to fit. For many more it will have to look different.
* **Each game is pinned to a commit**: Quake (5a71d46) and Half-Life (0107928) to their `main`, since 1 January 2027. DOOM is still at
  470d199, on its branch `v2.0.2-display`. Keep that branch until it is merged and the hub has moved to DOOM's `main`: a commit that no
  branch has can't be fetched any more, and after a squash `main` doesn't have it. To move one on: `git -C games/doom fetch origin main && git -C games/doom checkout FETCH_HEAD`,
  build, commit. If a patch in `hub/patches` doesn't fit any more, the build stops there.

`src/platform` has drifted into three copies. DOOM's and Quake's are nearly the same;
Half-Life's `video_drm.c` has hundreds of lines more (scaling by the display chip). One copy
would be better, with Half-Life's as the start, but the hub doesn't have to wait for it.

## Building and trying it

```bash
git submodule update --init --depth 1
```

```bash
hub/build.sh
```

The result is `output-hub/images/sdcard.img`. It is a development image: root's password is `hub`,
on the serial console and over SSH. `HUB_RELEASE=1 hub/build.sh` builds one without
(not tried yet).

1. Write it to a card with Raspberry Pi Imager ("Use custom"), 4 GB or more.
2. Start the Pi with it once. That makes the rest of the card into a drive called **HUBDATA**.
   DOOM's shareware episode can be played right away.
3. Put the card in a computer, and copy your games to HUBDATA. Its README says what goes where; the
   folders are the ones on each game's own card.

The menu says what is missing from a game that can't be played yet. If something fails:
`/tmp/hub.log`, `/tmp/hub-menu.log`, `/tmp/hub-data.log` and the games' own logs.

Without a Pi: `hub/test/kernel.sh` once, then for example

```bash
hub/test/emulate.py /tmp/try "until started; wait 5; shot menu; key ret; wait 15; shot doom"
```

## Storage

The same three partitions on an SD card and on the SSD: HUBBOOT (FAT32, 256 MB: what the Pi starts
from), the system (384 MB, only ever read), and from 1 GiB to the end HUBDATA (FAT32: games, saves,
settings), made at the first start.

* **The hub finds its disk by an id**, not by a name: it is in the partition table and in
  `cmdline.txt` (`root=PARTUUID=...`). So the same image starts from a card or an SSD, and a card and
  an SSD in at the same time are not mixed up: the installer gives the copy an id of its own.
* **HUBDATA is FAT32 on the SSD too.** Any PC can read it (with a USB adapter), upper and lower case
  don't matter to the games, and being writable only while something is saved has
  kept it whole through every power cut so far.

### A folder for each game

```
HUBDATA
|-- DOOM         WADs, SoundFonts, rdoom (saves, settings), rdoom.env
|-- Quake        CD, id1 (with its saves), rquake.env
|-- Half-Life    valve (with its saves), rhl.env
`-- hub.env, wifi.conf, login, README.txt
```

`/usr/share/hub/data` in the image has it as it should be, and `hub-data` adds what is missing at every start.
Each game gets its folder as if that were its own card's drive (`hub-launch`), so one can't get in the way of
another.

Until 29 December 2026 DOOM's and Quake's were spread over the top: WADs, SoundFonts, rdoom, CD. What is found
there is moved at the next start, saves and all; what is in the new place already stays, and the other
one is `NAME.old` beside it. That also makes the folders of a game's own card fit, copied over as they are.

### Installing on the SSD

When the hub runs from a card and there is an SSD, the menu has "Install on the SSD"
(`hub-install`, with `hub-clone` and `hub-copy` from `hub/setup`).

1. It says which SSD it found and what would happen. "Back" is lit first.
2. The system is copied, then read back from the SSD and compared. Only then does the SSD get its
   partition table: one that was only half done doesn't start, and can simply be done again.
3. HUBDATA is made, and the card's games, saves and settings are copied.
4. Shut down, take the card out, switch on.

**A newer hub on the SSD** goes the same way: write it to a card, start from that, "Install on the
SSD". It finds the hub there, replaces only the system, and leaves its games and saves alone.

The Pi has to be told once to look for an SSD: see "When the parts are here".

### Games from a USB stick

An SSD in a case can't easily be put in a PC. So with a stick plugged in the menu has
"Copy games from USB" (`hub-usb`, `hub-copy`). FAT32 and exFAT, and to read only NTFS, HFS+ and
ext4. It takes, from the top of the stick:

* a `valve` folder (also `gearbox`, `bshift`), or a whole `Half-Life` folder from a PC: only the games in it;
* WADs and soundfonts, also in a folder called DOOM, with add-ons in folders of their own;
* a Quake CD image (`.cue` and `.bin`), or an `id1` folder, also in a folder called Quake;
* the folders of HUBDATA itself or of a game's own card, saves included.

What is in the hub already stays as it is, always: a save is never overwritten. Files are copied
under another name first, and get their own when they are on the disk for sure, up to 256 at a time.
When the power goes in the middle, the next try does the rest.

HUBDATA is mounted with `flush`, so that a save is on the disk at once. The kernel then waits 0.1 s after
each file that was written: 7 minutes for the 4,406 of a Half-Life folder. So while many are copied,
here and to the SSD, it is mounted without (`quick_drive` in `disks.sh`).

**The SSD**: a Samsung 980, 1 TB. SunFounder has that model and size on its list of ones that work.
PCIe 2.0 x1 is about 500 MB/s, whatever the SSD could do.

## The picture

**The TV or monitor runs at its own resolution, but a 4K one at 1080p.** The games are drawn by the Pi's CPU, in
1920x1200 at most, so 4K would only be more to send. A small kernel patch does it
(DOOM's, `buildroot/board/common/patches/linux`; the others have the same): of a 4K screen it calls 1080p the preferred mode (1920x1200 for 3840x2400), and the text console, the menu
and the games all pick that one. So the screen never changes modes on the way.

**The sizes a game can have:**

| | 4:3 | The screen's shape |
|---|---|---|
| DOOM | 320x200, or "High" 640x400 | |
| Quake | 320x200 to 1600x1200 | 960x540, 1280x720, 1600x900, 1920x1080 |
| Half-Life | 320x240 to 1600x1200 | 640x360, 960x540, 1280x720, 1600x900, 1920x1080 |

On a 16:10 screen the last column is 640x400, 960x600, 1280x800, 1600x1000, 1920x1200, and a size
saved on one kind of screen becomes the same width on the other. The first time, Quake and Half-Life take half
the screen each way (960x540, 960x600), which is an exact 2x. In Quake's wide sizes one sees more at the
sides; "fov" still means what it does in 4:3.

**Who enlarges it.** The Pi's display chip can, while it sends the picture to the screen: then only the
game's own pixels are written, and no core works on it. Half-Life came with that; `video_chip.h` and `drm_chip.h`
bring it to Quake and DOOM. By whole numbers its picture is the same, bit for bit, as the one the CPU
makes (320x200 on 1920x1200: 5 times across, 6 times down). In between it smooths, which suits Quake and Half-Life but not
DOOM's large pixels: there the CPU still does it. In a game's own size on the screen (1920x1200 on
1920x1200) there is nothing to enlarge, and drawing is all that counts.

The statistics say which it was: PRESENT is "HARDWARE" with the chip. If it isn't wanted: `RQUAKE_HW_SCALE=0` in
`Quake/rquake.env`, `RDOOM_HW_SCALE=0` in `DOOM/rdoom.env`, `RHL_HW_SCALE=0` in `Half-Life/rhl.env`.

**Quake is drawn on all four cores** (`WinQuake/r_jobs.c`). What is in view and in front is still worked
out by one, which takes a few percent of the time. What it finds is queued, and all of them light the textures and
draw the screen in strips of 16 lines, whoever is free the next one. The picture is the same as from one core, pixel
for pixel. On a PC with four cores, in 1920x1200, a whole frame takes less than half the time. `r_threads 1` in
Quake's console draws on one core, to compare.

**Quake has 32-bit colour**. It had 256 colours and 64 steps of brightness: for
each texel and brightness id's table has the nearest of the 256, and in dark places those are far apart, so walls had bands
in other tints. Now a pixel keeps the texture's colour and, separately, its brightness in 256 steps. Only when the frame
goes to the screen do the two become one of 16 million colours, by the same rule id's table was made with (twice as bright
at one end, black at the other). Textures, water, sky, fire and what glows are id's as before.

* **Options > Video Options, C** switches to "Classic (256)" and back (`vid_colors 8` or `32` in the console).
* Classic is exactly the old picture: with it, every frame of the three demos and of all 38 maps is the same.
* It costs memory, not looks: the frame and the lit textures take twice as much, and Quake reserves 128 MB, not 64.
  A 1920x1200 frame takes 6.7 to 6.9 ms on a Pi 5 instead of 5.7 to 6.0: 3 of 40,298 frames were over 16.7 ms, one at
  the start of a level and two while saving from the menu, which waited for the card (no longer: below).
* Screenshots (F12) have all the colours too.

**Quake's sky moves in every frame** (from its own repository, 41636fd). Its front clouds went on by a whole dot of the texture, 8 times a
second. The speed is id's. "Smooth Sky" in the Options turns it off.

**Blood, sparks and smoke in Quake have their right size**. id's code doubled them with every
320 pixels of width. That is right for 320 and 640, the sizes it was made for, but at 1920 they were 32 times as large
instead of 5 (a limit of 24 pixels hid the worst of it). In id's own sizes nothing changes. Half-Life never had this.

**Quake saves in the background**. The game stood still until a savegame was on the card, for about
an eighth of a second. Now it writes the save to memory, and a thread takes it to the card in the same careful way (another name first, then in its place).
Loading waits until it is there, and so does quitting. Only pulling the power in that eighth of a second loses the new save; the
old one is still there then. The files are the same, byte for byte. Half-Life does this already.

**Where the time goes** is in a file for both: `Quake/id1/slow-frames.txt` and `Half-Life/valve/slow-frames.txt`, for
each map and size. Quake writes it when a level is loaded and on quitting. `RQUAKE_SLOW_LOG=0` in
`Quake/rquake.env` turns it off.

**On a Pi 5** (30 December 2026), Half-Life:

| | Size | Average | Over 16.7 ms |
|---|---|---|---|
| The resonance cascade and around it | 1920x1080 | 8.5 to 8.7 ms | 30 of 17,444 frames |
| "Questionable Ethics" | 1920x1200 | 9.1 ms | 6 of 14,304 |
| Menus | both | 12 to 17 ms | many |

What those logs led to, and with it, in 1920x1200: "Questionable
Ethics" 8.7 ms, no stop left in the fight in the computer room, and menus 4.8 ms, not 15.3. **Quake** in 1920x1200, in 256
colours: 5.7 to 6.0 ms on average, 9.0 at most in E1M1, none of 24,700 frames over 16.7 ms.

* **Bullet holes, scorch marks and blood were read from the card when first needed**, 30 to 80 ms in the middle of a
  fight. The marks themselves are small. But without an extension the engine looked for each by listing the folder, and after
  a save Linux has forgotten the card's folders. Now it uses the list it has, unless something was written there, and all the
  marks are loaded with the level.
* **The menus were drawn anew 60 times a second**, all of the screen. The display's three buffers still have what was drawn
  in them, so each strip of 32 lines has a number for all that is in it, and is left alone when that is
  there already. What is hidden behind something else, and the transparent borders of pictures, are left out as well. On a PC,
  drawing a menu takes 0.6 ms instead of 0.9 to 1.5. The pictures are the same.
* **The yellow menu entries had steps.** They are pictures of 156x26 pixels, 389 wide on a screen of 1920x1200, and were made
  larger with hard edges. Pictures that get larger are smooth now, once: the result is kept.
* **Lightning, smoke and fades** read what is there already, and add to it. The world went to the memory
  first, everything over it read it back, and so did a fade. In the cascade that was 9 MB a frame, and a fade over all of
  the screen took 7 ms on a Pi 5. Now a strip of 16 lines that has much over it waits a moment, and is then drawn completely in
  one core's own cache: walls, monsters, lightning, the HUD, the fade. Then it is written out, once. Strips with
  little over them (as the last frame had it) are drawn early, as before. In the cascade nothing is read back any more, in
  ordinary play a tenth of what it was. The pictures are the same: 626,837 strips on 62 maps were drawn both ways. On a
  PC it makes no difference. On a Pi 5, in 1920x1200, the cascade had 40 frames over 16.7 ms and the map after it 75. Now
  they have two each: a level change, and once an autosave, once the HUD's first pictures. The averages: 7.1 ms instead of 9.4, and 6.7 instead of 10.1.
* `slow-frames.txt` has a line at the top: how long it takes to read a megabyte of the picture, and of other memory. On
  a Pi 5 that is 0.08 and 0.10 ms, for one core. "drawing" has the HUD in it when it is drawn together with the view.

**Shorter level changes in Half-Life** (and the kernel's `hub/patches/linux`).
On a Pi 5 the picture stood still for 122 to 146 ms. Three things in it were for nothing:

* Each time HUBDATA was made read-only again after saving, the kernel threw away what it knew of the drive's folders, and the next
  level waited 30 ms for the card to find its map. FAT doesn't need that. In the emulator, listing a folder after a save now reads
  nothing from the card, where it was 40 pieces. This is for all games, and for pictures and sounds that are looked for in play too.
* The size of each file of the level was looked up, for players who would have to download it. With one player nobody does.
* The map's text was read from the start for each of its doors, lifts and panes (up to 264 of them). Now once for all: the same result for
  all 11,688 of them on 125 maps.

On a PC, which has no card to wait for, that leaves 30 ms of 41. *The Pi's own numbers are still to come.*

**The HUD's digits in HD**. On large screens the engine draws the 25th anniversary's pictures, which
are twice the size, instead of the ones the game asks for. It remembered where each was loaded, but after a level change
they were gone, and something else could be there: with the first new weapon, or the first damage, the health had a 9
for its cross, or the pain's red triangle for a 1, and the sight was missing. Now they stay, they are all loaded with
the level, and none is drawn without a look at its name.

**The HUD's digits in line, and the menu's cursor**. In Half-Life's own pictures the 3 and the 7 are a
row lower than the other digits, in all sizes but the smallest, and few stand in the middle of their boxes: "70" had 6 pixels between its
digits, "07" had 14. They are put in line and in the middle when they are loaded; the files stay as they are. All boxes keep one
width, or a number would jump sideways as it changes. The cursor was a picture of 12x19 pixels, and enlarging it left black dots
around the edge: now it is made in the size it has on the screen.

**Glass doors in Half-Life** (from its own repository, 3c464b6). From farther away the bars of a door had grey bands: the glass runs
through them 2 units behind their front, and the depth buffer was too coarse there to tell. Now it is as fine at any distance.

**Saves from Steam** (the patches of its `rhl-gamecode`). The original game saves crates, barrels, rocks and the chargers on the walls
with a part less than the free game code expects, which then read nothing at all of them: everything broke like glass, had
nothing in it, and the chargers were empty. Now a missing part is no reason to stop. A save that went through
here before has lost what things are made of, so for glass the game asks the map. All 72 saves at hand, 1,086 things
that can be broken, are as the maps have them.

**Scenes** (there too). A scientist hangs at a vent (c1a1b) and is pulled in when the player comes. If
the houndeye below attacked first, its blast hit him too, his scene was over, and he hung there motionless while the rest went on
without him. That is so in the original game: such a monster may be marked "not to be interrupted", and of nine who hang
in the air for a scene, he is the only one without the mark. Now nobody who waits for a scene feels a blow that a monster meant for
somebody else, and who hangs in the air stays in his scene. A save in which he had been let go already is mended when the
scene begins. And two soldiers run out of their vehicle in the hangar (c2a5f) again, instead of standing in it.

All 544 scenes and spoken lines that start by name, in all maps, were started one by one on a PC, and those that need more by their triggers,
with their actors brought to them, or with the wall broken that is in their way. What didn't play is as the
maps have it: an actor who doesn't exist, a man who runs into a mine, or a way that isn't there. One stray blow
ended 64 scenes before, and now one: the G-Man's, whom nothing attacks where he stands. The 78 scenes that wait for the
player were also saved and loaded first.

Checked without a Pi: the emulator with a 4K, a 1440p and a 1920x1200 screen; and `hub/test/fakedrm.c`, a pretend
display that is linked with a game on a PC instead of libdrm, and enlarges pictures as the chip is told to.

## The front of the case

`hub/panel` is one program for screen, lights, fans and power button. Each part may be missing.
`/tmp/hub-panel.log` says which ones it found. How they behave is set in the menu's "Settings".

* **In the menu** the screen shows the game that is lit, and after a while the time; the lights
  breathe in the game's colour. **In a game**: health, armour, ammo, map, frame rate and time played, and
  in Quake the CD's track; before a level starts, its name. The lights hold still, but flash when the
  player is hurt, and are dark red when he is dead. The other pages are the Pi's temperatures, fan and
  SSD, and the clock.
* The marine's face comes from the WAD: worse with less
  health, and it shows when he is hit.
* **Such screens burn in**: it is dimmed after a minute without a change, and dark after ten in
  the menu.
* **The clock** shows 24 hours, or 12 with AM and PM ("Settings", Clock). It is set from the internet, once, when there is a network. The Pi keeps it as long as
  it has power, or a battery in the case's holder.
* **Fans**: `fans.c`. Once a second it looks at the processor's temperature, and the SSD's, and sets
  the cooler's fan to any speed between: up quickly, down slowly, off when it is cool. The case's go on
  and off, or, with PWM fans, have a curve of their own. The kernel, which would do it in steps, stays underneath with its thresholds moved up to 80
  degrees: should this program ever stop, the fans still go to full speed there. From 75 degrees all of
  them do, whatever is set. The Pi's own limits (slower from 80, off at 110) aren't touched.

```bash
cd hub/panel
make test
mkdir -p /tmp/pages && build/hub-panel preview /tmp/pages ../../games/doom/WADs/doom1.wad
```

`hub-panel demo` shows every page on the real screen, with example numbers (`killall hub-panel`
does not help: it is started again; put `HUB_SCREEN=0` in `hub.env` first).

### The font

One for all: the hub on the TV, the front screen, and the games' statistics. It is the owner's "Bespoke 5x5",
from Raspberry DOOM, with what was missing. **`hub/common/font.txt` has a drawing of each character**, to
be changed in any editor. Then `hub/common/font.py` makes `font.h` out of it
(`font.py --sheet font.png`: a picture of all of them).

* The capitals, the digits and most marks are the original's. `$` is drawn anew (it had pixels outside its
  five columns); `,` and `;` have a tail, to be told from `.` and `:` in a password.
* New: small letters, as names of networks and passwords need them, and `[ \ ] ^ _ { | } ~` and the backtick. Five
  rows on the line, two below it for `g j p q y`, the tails and `|`.
* Each character is as wide as its drawing, with one pixel between. The games gave five columns to all but six
  marks: that made the gap after "(".
* DOOM and Quake have it too. Half-Life's `stats.c` gets it by a patch (`hub/patches/half-life`).

### When the parts are here

1. **Once, before anything else**: start the Pi with Raspberry Pi OS from a spare card, and in
   `sudo rpi-eeprom-config --edit` set

   ```
   BOOT_ORDER=0xf461
   PCIE_PROBE=1
   POWER_OFF_ON_HALT=1
   ```

   The card first, then the SSD, then USB; look for an SSD on an adapter that doesn't announce itself; and
   turn everything off after shutting down (else the case fans can stay on).
2. **Try the hub's card on the bare Pi**, before it goes into the case: menu, picture, sound, mouse.
   The power button on the board works already.
3. **In the case**, check the jumpers: J9 has two, for the lights (upper pins) and the fans (lower).
   J8, the infrared receiver, can stay as it is.
4. Then look at `/tmp/hub-panel.log`: "screen yes, lights yes, button yes, cooler's
   fan yes, case fans yes". ("with PWM yes" is there without such fans as well.) The same can be tried in the menu, under "Settings".
5. **The SSD**: with it in the case and the hub's card in the Pi, "Install on the SSD" in the menu.
   If the menu doesn't have that, the Pi doesn't see the SSD: check its flat cable first.
   If the Pi then doesn't start without the card, it is the settings of step 1.
6. The battery holder takes a CR1220 or an ML1220. With a CR1220, never turn charging on.

## Stages

Each ends with something to try.

1. **The hub on an SD card.** One image, the menu, three games. Any Pi 5; no case needed.
   *Built. In the emulator (`hub/test`): the first start makes HUBDATA; DOOM and Quake (with
   LibreQuake's data) are played and quit back to the menu; a game that fails comes back to it as
   well; a DOOM save is there after pulling the power 2 s later; writing the image again keeps
   HUBDATA; Shut Down does. **On a real Pi 5 (end of December 2026, without the case): all three games, shutting down, and a folder
   for each game on HUBDATA.**
   In the emulator also: The Ultimate DOOM and DOOM II (1.9): played, saved and quit; on a PC all of their
   68 maps and seven demos run without a memory error. Quake from its CD image (1.06): unpacked at the first start,
   played with its music, saved, loaded; all 38 maps without a memory error on a PC. Half-Life: a "valve" folder
   that was played before (72 saves) copied from a stick, a save loaded and played; all 103 maps of the campaign
   load on a PC. Not measured yet on the Pi: frame rates, and what the panel
   costs a game.*
2. **The case.** Screen, lights, fans, power button.
   *Built. In the emulator, on the real image: the screen's pages (as pictures) and the lights follow
   the menu and the games; short presses turn the pages; the button held during DOOM, Quake, DOOM's
   menu and the hub's ends them properly and shuts down, with HUBDATA clean. `config.txt`'s settings
   merge into both Pi 5 device trees (Raspberry Pi's `dtmerge`). Not tried yet: all of the
   real hardware, and what the panel costs a game ("To prove it", above).*
3. **The games talk to the panel.** Health, ammo, map, FPS; lights that flash when hurt.
   *Built. DOOM and Quake in the emulator show what the TV shows. Half-Life on a PC: Valve's game code
   on a free Quake map, where health, suit, clips, grenades, the crowbar and dying all come through.
   With the games' own files in the emulator too: Half-Life's health, suit and clip as on the TV, and Quake's CD
   track.*
4. **The SSD.** Installs itself, takes games from a USB stick.
   *Built. In the emulator: installed on an empty SSD, also after being cut off halfway, and started
   from it without the card; an SSD with something else on it isn't touched before "Erase"; the hub on
   an SSD replaced, its own games and saves kept; games from a stick, with the power cut at 46%, and every
   file the same as on the stick afterwards. The data drive at 1 TB: made and checked on a PC. Not
   tried yet: a real SSD, and the Pi 5 starting from one.*
5. **Settings.** Everything the case can do, from the menu, and Wi-Fi.
   *Built. In the emulator: each page; the lights follow while one turns a value; what is set is still there
   after pulling the power. Wi-Fi with the kernel's pretend radios and a real access point: WPA2 and
   WPA3, a wrong password, a name and a password with special characters, connected again after a
   power cut, forgotten, switched off. A cable with a pretend router: its address, a fixed one, the clock.
   The fans through the kernel's real drivers on pretend pins (`emulate.py --fans`), from 39 to 76 degrees,
   PWM ones in the case as well; their overlay merges into both Pi 5 device trees. **On a real Pi 5 (30 December
   2026, in the case): the front screen, the lights, both fans and the power button; and Wi-Fi, WPA2 at 5 GHz, once its chip was
   set as in Raspberry Pi OS ("Network", below); since then also the mouse, the colours of one's own, the 12-hour clock, and DOOM
   against a standalone Pi over the network.***
6. **HD.** Quake and Half-Life in the screen's own resolution, at 60 frames a second.
   *Built: the sizes, true widescreen in Quake, the display chip for all three, 4K screens at 1080p, and Quake drawn on
   all four cores. On a PC, all 38 maps of Quake and all 125 of Half-Life run in 1920x1200 without a memory error. Quake's
   older sizes look as before, pixel for pixel; and every frame of its three demos, and of a look around all of its maps, is the
   same from four cores as from one, with nothing for GCC's thread checker to find. **On a real Pi 5: Half-Life in 1920x1080 at 60,
   with a few slow frames in the cascade, and Quake in 1920x1200 and 32-bit colour without one in play ("The
   picture", above).***
7. **Then:** updates that fall back to the old system if the new one doesn't start (the Pi's
   `tryboot`), a file share, a remote control, Opposing Force and Blue Shift.

## Settings

"Settings" in the menu (`hub-settings`). A change counts at once, and is written to HUBDATA when one leaves
the page. There it is `hub.env`, which can be edited on a PC as well and explains itself.

| Page | What can be set |
|---|---|
| **Cooling** | The cooler's fan: by temperature (where it starts, where it is at full speed, its slowest), or one speed. The case's: which kind they are; by temperature, on, off, or, for PWM fans, one speed. Whether the SSD counts. The temperatures and speeds of now. |
| **Lights** | Brightness; the game's colour, still, breathing, flowing, rainbow, or the temperature; the colour of all or of each one, from a list or one of six of one's own ("User 1" to "User 6"); speed; whether they move, hold still or go dark in a game; the flash when hurt; how many (RGB OUT). |
| **Front screen** | On, brightness, upside down, what it shows in a game, when it goes dark, degrees C or F, how long the power button is held. |
| **Network** | Cable and Wi-Fi: on, address (from the router, or fixed). Wi-Fi: which network, the country. The hub's name; SSH and its password. |
| **Sound** | A USB sound card if there is one, else HDMI; or always one of them. For all three games. |
| **Mouse** | How fast the pointer is in the hub's menus, left-handed. It says how often the mouse reports. |
| **Clock** | Time zone, 24 or 12 hours (AM/PM), set from the internet. |

**Colours of one's own.** Six, each with red, green and blue from 0 to 255: typed, one by one with the arrow keys, or
with the mouse. While one is open all four lights of the case show it, whatever they show otherwise. A light that is set to
"User 3" changes when User 3 does. (The lights' brightness counts as well, 40% as they come: 255 is as bright as that allows.)
In `hub.env`: `HUB_LIGHTS_USER_3=20c0ff`, and `user3` where a colour goes.

**The mouse** works in the menu, the settings and the pages for drives (`menu/pointer.c`). What it points at is lit, a
click is Enter, the right button (or the one for "back") Escape; it drags the colours and the lists' scroll bar, holds the values'
buttons for more, and the wheel turns lists. Each value is in the middle of a box, all of
them as wide, with a button for less and one for more at its ends: nothing moves while one clicks. The pointer's speed goes from 10% to 300%; at 50%, as it comes, one step of the
mouse is one dot on a screen with 1920. A key hides the pointer, and moving brings it back, where it was, from one page and
program to the next. Without a pointer the wheel and a click work as before. It comes through the games' own input layer: the
kernel asks the mouse every millisecond (`usbhid.mousepoll=1`; again after a game with another rate), all that it did since the
last picture counts, and the picture is shown at the next refresh. While only the pointer moves, only the pointer is drawn anew.

**The stats in all games** have a switch in the menu itself, at the foot: on (the whole panel) or off. `HUB_STATS` in `hub.env`.
Quake and Half-Life go by it whenever they start, whatever their own files say. DOOM does too, but its Options can set the
stats for DOOM alone, and are read last. So flipping the switch also changes such a choice (`hub-env stats`), and it can be changed
again in DOOM: whichever was last counts. DOOM's own launcher and menu know nothing of it, and nothing in them was changed.

What can't be set: the LEDs in the case's fans. On the base Pironman 5 they have no wire of their own,
and are lit while the fan runs.

### Network

`hub-net` does it: at the start, and after a change only what is different. The menu doesn't wait for
it. The cable goes before Wi-Fi. `/tmp/hub-net.log` and `/tmp/wifi.log` say what happened.

* **Wi-Fi** is off as it comes. Switched on, the driver is loaded and `wpa_supplicant` started, which
  `hub-settings` talks to (`wifi.c`). WPA2, WPA3 and open networks; not those with a user name
  (802.1X), nor WEP. DOOM's multiplayer uses it when no cable is plugged in.
* **The Pi's Wi-Fi chip** (CYW43455, driver `brcmfmac`) offers three things that get in the way, all switched off as in Raspberry
  Pi OS (`etc/modprobe.d/hub.conf`; theirs is `/usr/lib/modprobe.d/rpi-brcmfmac.conf`):
  - *How busy each channel is.* `wpa_supplicant` asks after every search. The driver then listens on all 36 or so, 90 ms each;
    meanwhile nothing connects, and `wpa_supplicant` answers nobody. The settings waited 2 seconds for it.
  - *The password's part of a connection.* `wpa_supplicant` (since 2.11) then waits for the driver to say that it has worked. The
    driver does after connecting, but not after the chip has changed to another access point: 10 seconds later the
    connection is ended.
  - *Changing to another access point by itself.*
* **A network with WPA2 and WPA3** gets WPA2 first, which this chip is better at, and WPA3 if that doesn't work.
* **`wifi-log.txt`** on HUBDATA says how it went: written when the hub is shut down with Wi-Fi on, and when connecting in the settings
  has failed. The signal, the channels, what the driver and `wpa_supplicant` said; no passwords, and of
  the access points' addresses only the end.
* **The case is made of metal**, which costs signal: people measured a fifth of the speed near the router, and more farther away.
* **The passwords** are in `wifi.conf` on HUBDATA, readable: whoever has the card or the SSD can read them, as on
  other systems for the Pi. "Forget it" removes them.
* **SSH** (development image): root's password is `hub` until one sets another. It should be, before the
  hub is in a network with strangers.
* Passwords are typed as on a keyboard with US letters. They can be seen while one types.

### PWM fans in the case

The case's own fans have two wires, and its board only switches those: on or off (GPIO 6; the
transistor, Q1, is on the minus side). Fans with four wires get their speed from a signal on one of
them. The hub makes it on GPIO 18, which the case doesn't use, for both fans together: 25 kHz, by the Pi's
own hardware for that, so it costs a game nothing.

**What to buy**

* Two 40 x 40 x 10 mm fans for **5 V** with PWM: Noctua's is called "NF-A4x10 **5V PWM**". (There is a
  "NF-A4x10 PWM" too: that one is for 12 V.) It is a millimetre or two thicker than the case's: longer screws
  may be needed. It has no light.
* One **74AHCT125** (as "SN74AHCT125N" it has legs to put in a small breadboard or to solder). The fan pulls
  its signal wire up to 3.3 or 5 V itself, and the Pi's pins are made for 3.3 V. This chip keeps the two apart.
* A 10 kOhm resistor, a 100 nF capacitor, a few jumper wires.

**How to connect it**, with the power unplugged. The names of the Pi's pins are printed on the case's board.

![Schematic: the case's pin header, the 74AHCT125 and the two fans](hub-pwm-fans.svg)

The same as a table:

| From the case's pin header | To the chip | To the fans |
|---|---|---|
| **5V** (pin 2 or 4) | 14; also 10 and 13 (switches the two unused parts off) | both yellow wires |
| **GND** (pin 6 or 14) | 7; also 1 and 4 (switches the two parts on); also 9 and 12 (unused) | both black wires |
| **18** (pin 12) | 2 and 5 | |
| | 3 | the first fan's blue wire |
| | 6 | the second fan's blue wire |

The resistor goes from GPIO 18 to GND: with it the fans stay off when the Pi is off, as 5V is still there
then. The capacitor goes from the chip's pin 14 to 7, close to it. The green wires (they tell the speed)
stay free. The case's own pins, FAN1 and FAN2, stay empty. Other makers' fans may have other colours.

**Then**, in the hub: "Settings", "Cooling", "Case fan type": "4 wires". To try it, set "Case fans" to 20% and
to full: that can be heard. When the Pi starts they may run at full speed for a few seconds.

* They always run at full speed: the signal doesn't get there (blue wires, chip).
* They don't turn at all: no power (yellow, black), or the speed is below what they need.

A fan with three wires doesn't have that signal: its third only tells its speed. In this case it would go on
and off, as the ones it comes with.

## Licences

The games are separate programs side by side, each under its own licence. Half-Life's game code
is Valve's SDK, "for free only": an image with it in can be given away, not sold. Everyone brings
their own game files; only DOOM's shareware WAD may come along.

The Wi-Fi chip's firmware is Broadcom's and Cypress's, and may be passed on as it is, as in Raspberry
Pi OS. `wpa_supplicant` is under the BSD licence, OpenSSL under Apache 2.0.

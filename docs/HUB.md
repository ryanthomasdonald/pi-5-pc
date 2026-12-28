# The game hub: plan

One Raspberry Pi 5 in a SunFounder Pironman 5 case that starts into a menu of games:
Raspberry DOOM, Raspberry Quake and Raspberry Half-Life. No desktop, no package manager.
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
| 4 WS2812 lights | GPIO 10 (jumper J9, upper pins) | `hub/panel`, through the kernel's `/dev/leds0`: `dtoverlay=ws2812-pio,gpio=10,num_leds=4` |
| 2 case fans, on or off only | GPIO 6, together (J9, lower pins) | kernel: `dtoverlay=gpio-fan,gpiopin=6,temp=60000` |
| Cooler's fan, with speed control | the Pi's fan connector | kernel, by temperature; nothing to do |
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
                        `-- hub-panel   always running: screen, lights, power button
                              ^
              /run/hub/now    |  "menu quake", "quake", "off"
              written by the menu and hub-launch; and in /run/hub/status, how the game goes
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
  receiver.

**To prove it** on the Pi, before stage 2 counts as done: the same demo with the panel running and
with it stopped, and against the game's own image (`timedemo` with vsync off; Half-Life's
`slow-frames.txt`). Both the average and the slowest frames have to match, or the panel changes.

### What goes where

```
hub/build.sh                       builds the image
hub/external.*, configs/, board/   the Buildroot tree: kernel, boot files, image
hub/menu/                          the menu on the TV
hub/setup/                         the pages about drives, and what does the work
hub/panel/                         the front of the case: screen, lights, power button
hub/patches/                       the hub's changes to the games
hub/test/                          boots the image in an emulator
games/doom, quake, half-life       the games' repositories, as submodules
```

Submodules pin each game to a commit, so a hub image can always be built again. The games
keep working as images of their own.

### How the games fit in unchanged

* **Their own launchers start them.** Those have `/boot` written into them, where each game's
  card has its files. While a game runs, `hub-launch` gives the data drive that name as well
  (`mount --bind`: the same files, nothing in between). The games still make it writable
  only while they save.
* **`post-build.sh` adds what each game's image adds** around its packages: launchers, versions,
  DOOM's shareware episode and soundfont.
* **`hub/patches` has the little that is changed in them**, all of it harmless on their own cards
  and better off in their own repositories: DOOM's menu gets a "Quit", as it had no way out; and all
  three tell the panel how the game goes. (Half-Life's health and ammo are its game code's business:
  the engine reads them from the messages to the HUD.)
* **For all three**: Half-Life's setting for the mouse (`usbhid.mousepoll=1`), and its safer loading
  of drivers at start-up. (Half-Life's own image doesn't have the second: its
  `etc/init.d/S10mdev` never got into the repository, because `*.d` in `.gitignore` matches the
  folder `init.d`.)
* **When a game ends, nothing of it stays**: `hub-launch` ends what it left running and frees the
  sounds Half-Life keeps in memory.
* Each game is pinned to its `main`. Not in there yet: the mouse fixes (`v2.0.1-mouse`,
  `claude/mouse-fix`) and Half-Life's latest (`claude/beautiful-dirac-sk4hvj`). To move one on:
  `git -C games/doom fetch origin main && git -C games/doom checkout FETCH_HEAD`, build, commit.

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
on the serial console and over SSH (Ethernet). `HUB_RELEASE=1 hub/build.sh` builds one without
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
* WADs and soundfonts;
* a Quake CD image (`.cue` and `.bin`), or an `id1` folder;
* the folders of HUBDATA itself, saves included.

What is in the hub already stays as it is, always: a save is never overwritten. Files are copied
under another name first, and when the power goes in the middle, the next try finds out and
does those again that may not have got to the disk.

**The SSD**: a Samsung 980, 1 TB. SunFounder has that model and size on its list of ones that work.
PCIe 2.0 x1 is about 500 MB/s, whatever the SSD could do.

## The front of the case

`hub/panel` is one program for screen, lights and power button. Each part may be missing. Its
settings are in `hub.env` on HUBDATA, explained there: brightness, upside down, when it goes dark,
the lights' strength, the time zone. `/tmp/hub-panel.log` says which parts it found.

* **In the menu** the screen shows the game that is lit, and after a while the time; the lights
  breathe in the game's colour. **In a game**: health, armour, ammo, map, frame rate and time played, and
  in Quake the CD's track; before a level starts, its name. The lights hold still, but flash when the
  player is hurt, and are dark red when he is dead. The other pages are the Pi's temperatures, fan and
  SSD, and the clock.
* The font is Raspberry DOOM's "Bespoke 5x5". The marine's face comes from the WAD: worse with less
  health, and it shows when he is hit.
* **Such screens burn in**: it is dimmed after a minute without a change, and dark after ten in
  the menu.
* **The clock**: a development image sets it from the internet, once. The Pi keeps it as long as it
  has power, or a battery in the case's holder.
* **Fans**: the kernel's, in `config.txt` on HUBBOOT. The case fans start at 60 degrees and stop at 50.

```bash
cd hub/panel
make test
mkdir -p /tmp/pages && build/hub-panel preview /tmp/pages ../../games/doom/WADs/doom1.wad
```

`hub-panel demo` shows every page on the real screen, with example numbers (`killall hub-panel`
does not help: it is started again; put `HUB_SCREEN=0` in `hub.env` first).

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
4. Then look at `/tmp/hub-panel.log`: "screen yes, lights yes, button yes".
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
   HUBDATA; Shut Down does. Not tried yet: a real Pi 5 (picture, sound, mouse, speed), Quake
   on one at all, unpacking a Quake CD here, and Half-Life with its game files.*
2. **The case.** Screen, lights, fans, power button.
   *Built. In the emulator, on the real image: the screen's pages (as pictures) and the lights follow
   the menu and the games; short presses turn the pages; the button held during DOOM, Quake, DOOM's
   menu and the hub's ends them properly and shuts down, with HUBDATA clean. `config.txt`'s settings
   merge into both Pi 5 device trees (Raspberry Pi's `dtmerge`). Not tried yet: all of the
   real hardware, and what the panel costs a game ("To prove it", above).*
3. **The games talk to the panel.** Health, ammo, map, FPS; lights that flash when hurt.
   *Built. DOOM and Quake in the emulator show what the TV shows. Half-Life on a PC: Valve's game code
   on a free Quake map, where health, suit, clips, grenades, the crowbar and dying all come through.
   Not tried yet: Half-Life with its own files, and Quake's CD track.*
4. **The SSD.** Installs itself, takes games from a USB stick.
   *Built. In the emulator: installed on an empty SSD, also after being cut off halfway, and started
   from it without the card; an SSD with something else on it isn't touched before "Erase"; the hub on
   an SSD replaced, its own games and saves kept; games from a stick, with the power cut at 46%, and every
   file the same as on the stick afterwards. The data drive at 1 TB: made and checked on a PC. Not
   tried yet: a real SSD, and the Pi 5 starting from one.*
5. **Settings.** Everything the case can do, from the menu. What is possible: below.
6. **Then:** updates that fall back to the old system if the new one doesn't start (the Pi's
   `tryboot`), a file share, a remote control, Opposing Force and Blue Shift.

### Settings: what is possible

Looked up in the kernel's source and SunFounder's; none of it built yet.

| What | Can it be set? |
|---|---|
| **The cooler's fan** | Any speed, at any time (`pwm1`, 0 to 255), and it reports its real speed. So a curve by temperature is possible, smooth instead of the kernel's four steps, from the processor's and the SSD's temperature. The kernel's own control stays underneath, moved up to a high temperature: if the hub's ever stops, the fan still goes to full speed, and the Pi's own limits are untouched. |
| **The two case fans** | On or off, both together: they hang on one pin (GPIO 6). When they come on can be set, also by the SSD's temperature. Slower speeds might work by switching them very fast (`dtoverlay=pwm-pio`, the Pi 5 can do that on any pin), but they weren't made for that: they may hum, or not start. **To try** on the real ones. |
| **The case fans' own LEDs** | No. On the base Pironman 5 they have no wire of their own: they are lit while the fan runs. (The Max has one, on GPIO 5.) |
| **The four lights** | Everything: colour of each one, brightness, effects (still, breathing, flowing, rainbow, by temperature), following the game or not, the flash when hurt. More of them can be connected to the case's "RGB OUT". |
| **The front screen** | On, brightness, upside down, when it dims and goes dark, which pages. |
| **Network, by cable** | Address by itself or fixed, name of the hub, SSH on or off, the clock from the internet. |
| **Wi-Fi** | The Pi 5 has it, and the kernel its driver; the hub switches it off now. It needs three more packages (firmware, `wpa_supplicant`, the rules for each country) and a page to pick a network and type its password. |
| **Sound** | Which output: HDMI 1, HDMI 2, USB; for all three games at once. |
| **Time zone** | Yes. |

Settings that only the kernel or the firmware reads (how many lights there are, the case fans' pin)
are in `config.txt` and need a restart; the others can change while one looks. All of it goes to
`hub.env` on HUBDATA, as now.

## Licences

The games are separate programs side by side, each under its own licence. Half-Life's game code
is Valve's SDK, "for free only": an image with it in can be given away, not sold. Everyone brings
their own game files; only DOOM's shareware WAD may come along.

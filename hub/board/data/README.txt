HUBDATA: your games, a folder for each

  DOOM         WADs         your WADs: DOOM.WAD, DOOM2.WAD, add-ons and their folders. The
                            shareware episode is built in.
               SoundFonts   soundfonts (.sf2), for the music
               rdoom        its settings and saved games: made by itself

  Quake        CD           the image of your CD: a .cue file and the .bin file(s) it names.
                            It is unpacked the first time you play.
               id1          the game and its saved games. If you have this folder
                            already, copy it here instead of the CD image.
               rquake.env   its settings, explained in the file

  Half-Life    valve        your "valve" folder. (In Steam: right-click Half-Life > Manage >
                            Browse local files.) Your saved games are in it.
               rhl.env      its settings, explained in the file

  Mario-64     your own Super Mario 64, the North American version, as a .z64 file (.n64 and
               .v64 will do as well). Its name doesn't matter.
               Saves        its saved games, all four files: made by itself
               rm64.env     its settings, explained in the file

DOOM has its settings in its menu, under Options.

You can also put your games on a USB stick: with it plugged in, the hub's menu copies them
("Copy games from USB").

From a game's own card (Raspberry DOOM, Quake, Half-Life, Mario 64): copy its folders to this drive as
they are. The hub moves them to where they belong at the next start, saved games as well.

hub.env has the hub's own settings: fans, lights, front screen, network, sound, clock. The
menu's "Settings" changes them as well.
wifi.conf appears when the hub knows a Wi-Fi network, and has its password in it: don't
give this drive away with it. "login" is the hub's own password, for SSH, scrambled.

This drive is the rest of the SD card or SSD, made the first time the hub started. Writing
a newer hub onto the same card leaves it as it is. (Raspberry Pi Imager on Linux can erase
the whole card first: copy this drive off before, to be safe.)

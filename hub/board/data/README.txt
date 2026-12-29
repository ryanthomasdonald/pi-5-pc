HUBDATA: your games

  WADs, SoundFonts   DOOM: your WADs (DOOM.WAD, DOOM2.WAD, add-ons and their
                     folders) and soundfonts (.sf2). The shareware episode is
                     built in.
  CD                 Quake: the image of your CD, a .cue file and the .bin
                     file(s) it names. It is unpacked into the Quake folder
                     the first time.
  Half-Life          Half-Life: your "valve" folder. (In Steam: right-click
                     Half-Life > Manage > Browse local files.)

The folders are the same as on each game's own card: to move a game here with its
settings and saved games, copy its folders over (DOOM's "rdoom" as well).

hub.env has the hub's settings: fans, lights, front screen, network, sound, clock. The
menu's "Settings" changes them as well.
wifi.conf appears when the hub knows a Wi-Fi network, and has its password in it: don't
give this drive away with it. "login" is the hub's own password, for SSH, scrambled.
rquake.env and rhl.env are Quake's and Half-Life's settings, explained in the files.
DOOM has its own in its menu, under Options.

Instead of putting this drive in a computer, you can put the games on a USB stick: with it
plugged in, the hub's menu copies them ("Copy games from USB").

This drive is the rest of the SD card or SSD, made the first time the hub started. Writing
a newer hub onto the same card leaves it as it is. (Raspberry Pi Imager on Linux can erase
the whole card first: copy this drive off before, to be safe.)

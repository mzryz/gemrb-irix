GemRB for SGI IRIX
Baldur's Gate, Baldur's Gate II, Icewind Dale and Icewind Dale II
BETA
=================================================================

This is the program only.  You need your own copy of the games for their files.

It's a beta: GemRB 0.9.6.1, a remake of the engine of these games, which isn't complete
itself.  All four games start and play, but none has been played far.  Save often, in more
than one place.

What you need
-------------
- IRIX 6.5
- a game that is already installed, for example copied from a PC: the folder that has
  the file chitin.key in it

Nothing else has to be installed.  It has been tested on two machines:
- an Octane with two 400 MHz R12000 processors, V12 graphics and IRIX 6.5.30.  There it
  draws about 45 to 50 pictures a second in a dungeon of Baldur's Gate II at 800x600 with
  OpenGL, and about 30 at 1024x768.
- an O2 with an R5000 processor, at 640x480 and 800x600 with OpenGL.

BACK UP YOUR SAVED GAMES FIRST if you have played with an older GemRB.  This one may read
them, but the older one may not be able to read what this one saves.

Playing
-------
Choose Find > Games on the Toolchest and open GemRB.  If its icon looks like any other
program, log out and in again.  Or in a terminal:

    /usr/local/bin/gemrb-launcher

The first time, press Browse... next to a game and open its folder.  You must be allowed
to write there, as the games save in it.  Then choose the settings and press Play.

- Drawing: OpenGL is the fastest with good graphics.  Software works everywhere.
- Resolution: smaller is faster, and makes everything larger.
- Texture memory, under Advanced: try 8 or 16 MB if you have little memory.

The volume is set in the options of the game itself.

The launcher keeps its settings and what the last run said in .gemrb-launcher in your
home folder.  View log shows the latter.

Removing it
-----------
    versions remove gemrb

This leaves your games, saved games and settings.

Source code and licences
------------------------
GemRB is free software under the GNU General Public License, version 2 or later.  See
the folder "licenses" for this and for the libraries that are included.
There is no warranty.

The source code, and where to report problems with this version:

    https://github.com/mzryz/gemrb-irix

Please don't report them to the GemRB project, which has nothing to do with this version.

Thanks
------
- TruHobbyist, who brought these games to IRIX before, with the GemRB 0.8.4 packages of
  January 2020, and dexter1, who made the nekoware package of 0.8.4 before that
- the GemRB project, https://gemrb.org, for remaking the engine
- SGUG-RSE and all its contributors, for the compiler and libraries it's built with:
  https://github.com/sgidevnet/sgug-rse
- Sam Lantinga and everyone who made SDL and SDL_mixer

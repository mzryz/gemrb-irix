# GemRB for SGI IRIX

*Baldur's Gate*, *Baldur's Gate II*, *Icewind Dale* and *Icewind Dale II* running natively on SGI workstations: on the
whole screen, drawn with OpenGL, and started from a launcher made for the IRIX desktop. It is based on
[GemRB](https://gemrb.org) 0.9.6.1, the open source remake of these games' engine.

<p align="center"><img src="platforms/irix/pictures/launcher.png" alt="The launcher on the desktop of an SGI Octane"></p>

**The launcher** is a native Motif program. Choose a game, the resolution, and OpenGL or software drawing, and press
Play. Its *Advanced* part has the frame rate, texture memory, several quick saves and cheat keys. It checks the games'
folders, says so when something goes wrong, and shows the log.

<p align="center"><img src="platforms/irix/pictures/opengl.png" alt="Icewind Dale II on an Octane, 1024x768, drawn with OpenGL"></p>

**The OpenGL driver** was written from scratch for this port. GemRB's own needs shaders, which these machines don't have.
This one needs only OpenGL 1.1 and no extensions, so it runs on an O2 as well as on V12 graphics. **The full screen is a
real one**: the monitor itself switches to the game's resolution, and back at the end or after a crash.

> **This is a beta.** All four games start and play, but none has been played far. GemRB itself isn't complete either.
> Save often, and please [report what goes wrong](https://github.com/mzryz/gemrb-irix/issues).

It is an unofficial fan port, not made or supported by the GemRB project, BioWare, Black Isle Studios, Interplay or
Wizards of the Coast. Please report problems here and not to them. **The games' own files aren't included**, so you need
your own copies.

The work is in the branch `irix`. GemRB's own readme is [README-GemRB.md](README-GemRB.md).

## Install the package

Get the `.tardist` file from the [releases page](https://github.com/mzryz/gemrb-irix/releases).

It needs:

- **IRIX 6.5** and an **R5000, R10000 or later** processor
- a game that is already installed, for example copied from a PC: the folder with the file `chitin.key` in it

Nothing else has to be installed: no SGUG-RSE, Freeware or other packages. Apart from what is in the package, it only uses
libraries that come with IRIX itself. It has been tested on:

| Machine | Result |
|---|---|
| Octane, two 400 MHz R12000, V12, IRIX 6.5.30 | OpenGL: about 45 to 50 pictures a second in a dungeon of Baldur's Gate II at 800x600, about 30 at 1024x768 |
| O2, R5000 | All four games play with OpenGL, at 640x480 or 800x600 |

1. **Back up your saved games** if you have played with an older GemRB. This one may read them, but the older one may not
   be able to read what this one saves.

2. Open the file with Software Manager, or install it as root with `inst -a -f` and the file's name.

3. Log out of the desktop and in again. Then choose **Find > Games** on the Toolchest and open **GemRB**, or type
   `/usr/local/bin/gemrb-launcher` in a terminal.

4. Press **Browse...** next to a game and open its folder. You must be allowed to write there, as the game saves in it.

The launcher keeps its settings and logs in `~/.gemrb-launcher`. To remove the program, type `versions remove gemrb` as
root. That leaves your games, saved games and settings.

## What was changed

- **The launcher**, in [platforms/irix/launcher](platforms/irix/launcher).
- **The OpenGL 1.1 driver**, `VideoDriver=gl`, in
  [GL11Video.cpp](gemrb/plugins/SDLVideo/GL11Video.cpp).
- **Real full screen** in SDL 1.2, with SGI's video control extension. That is in the branch
  [irix-sdl12](https://github.com/mzryz/gemrb-irix/tree/irix-sdl12).
- **Much faster software drawing** with SDL 1.2, and faster searching for files.
- **Two freezes fixed** in the sound code: one could stop any game at any time.
- **Big-endian fixes**: colours of pictures, and the sound of some films.

Not tested yet: Planescape: Torment, multiplayer, and other machines than those above.

## Build it yourself

This needs [SGUG-RSE](https://github.com/sgidevnet/sgug-rse) with GCC 9, CMake, GNU make and tar, Python 3, and the `-devel`
packages of Python 3, libpng, FreeType, libvorbis, zlib and libiconv. It also needs SGI's Motif and X11 development files.
GemRB and the changed SDL libraries have to be next to each other:

    git clone -b irix https://github.com/mzryz/gemrb-irix.git
    git clone -b irix-sdl12 --single-branch https://github.com/mzryz/gemrb-irix.git sdl12
    git clone -b irix-mixer12 --single-branch https://github.com/mzryz/gemrb-irix.git mixer12
    cd gemrb-irix
    env JOBS=2 platforms/irix/build

That takes hours. The result is in `build-irix/stage`. `platforms/irix/package/make` turns it into the package, which needs
SGI's `inst_dev`. The programs expect their libraries in `/usr/local/games/gemrb`, so install the package to play.

The published package was compiled on a Linux PC instead, with a cross-compiler of the same version, from the same source.
The script's steps have been tried on an Octane, but not yet one complete build from start to finish. Please
[say so](https://github.com/mzryz/gemrb-irix/issues) if it stops anywhere.

## Thanks

- **TruHobbyist**, who brought these games to IRIX before: their
  [GemRB 0.8.4 packages](https://forums.irixnet.org/thread-1802.html) of January 2020, with sound and everything they
  needed, are what people have played on SGI machines until now, and what led to this version.
- **dexter1**, who got GemRB 0.8.4 to compile with SGI's own compiler and made a nekoware package of it.
- The [GemRB](https://github.com/gemrb/gemrb) project, for more than twenty years of work on the engine.
- [SGUG-RSE](https://github.com/sgidevnet/sgug-rse) and all its contributors, who gave IRIX a modern compiler, Python and
  hundreds of libraries. The package includes some of them.
- Sam Lantinga and everyone who made SDL and SDL_mixer.

## Licence

GemRB and this port are free software under the [GNU General Public License](COPYING), version 2 or later. SDL is under the
LGPL and SDL_mixer under the zlib licence. The libraries in the package have their own licences, listed in
[platforms/irix/package/licenses](platforms/irix/package/licenses/README.txt).

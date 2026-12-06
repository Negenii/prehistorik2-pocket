# Prehistorik 2 Pocket

Prehistorik 2, the 1993 DOS platformer by Titus, running natively on the
Analogue Pocket through openfpgaOS. This is a port of the Prehistorik 2
engine from [blues](https://github.com/cyxx/blues) by cyxx, built with the
[openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK).

It runs at the game's own 320x200, plays the original tracker music, saves
through the Pocket's Memories and sleeps when the Pocket does.

## What you need

- An Analogue Pocket on firmware 2.2 or newer, with openFPGA enabled.
- An SD card.
- Your own copy of Prehistorik 2 for DOS. This core contains no game data.

The folder with the game must hold its `.SQZ` and `.TRK` files. The
packaging tools check for `SPRITES.SQZ`, `MOTIF.SQZ`, `ALLFONTS.SQZ`,
`MAP.SQZ` and `LEVEL1.SQZ` and refuse to build if one is missing, so a
wrong folder fails immediately rather than producing a broken image.

## Install

1. Unzip the release ZIP to the root of your Pocket's SD card. It adds
   `Cores/negenii.Prehistorik2/`, `Assets/prehistorik2/` and
   `Platforms/prehistorik2.json`; merge with the folders already there.
2. Turn your game files into `p2.iso`, as described in
   [Building the image](#building-the-image) below.
3. Copy `p2.iso` to `Assets/prehistorik2/common/` on the SD card, next to
   `prehistorik2.elf`.
4. Eject the card, boot the Pocket, and launch Prehistorik 2 from the
   openFPGA menu.

## Building the image

The Pocket loads one file per game, so the game's own files have to be
packed into a single image first. Two tools do it, and both work entirely
on your machine.

### In a browser

Open `tools/p2-iso.html`. It is one self-contained file: no install, no
server, and it works with the network switched off. Drop the game folder on
the page, or pick it with the button. The page finds the game inside
whatever you gave it, packs the 51 data files, reads the image back to
check it, and offers `p2.iso` for download.

It does its work in your browser and sends nothing anywhere, which you can
check in the source.

### In a terminal

```
tools/mkp2.sh <folder-with-your-prehistorik2-files> p2.iso
```

It uses `xorriso`, `mkisofs` or `hdiutil`, whichever it finds.

Whichever you use, the image is built from your own files and is not
something you should redistribute.

## Controls

| Pocket button | Action |
|---|---|
| D-Pad | Move |
| A | Club / confirm |
| B | Jump |
| Start | Start the game from the title menu |
| Select | Pause in a level; the level-code screen in the title menu |

## Display

320x200, as the game drew it. The Pocket letterboxes the picture by
default. "Stretch to Full Height" in the core's settings fills the panel
from top to bottom instead.

## Saves and sleep

The DOS game saves nothing: it hands out a code after each level, and the
code screen is still there. On top of that the core supports the Pocket's
own save states, so Memories work, and so does putting the Pocket to sleep
in the middle of a level.

A save state made by one version of the core is meant to load in the next:
the state stores pointers relative to fixed anchors and rejects itself if
what they point at has changed.

## Build from source

Needs Docker (the RISC-V toolchain runs in a container).

```
cd src/prehistorik2
make            # build the core into build/pocket/prehistorik2/ (with p2.iso if it sits here)
make copy       # copy to the Pocket SD card
make package    # zip a release under releases/pocket/ (no game data)
```

The bitstream and `os.bin` under `runtime/` are prebuilt from a branch of
openfpgaOS with save states, sleep and the stretch option added. Those
changes are not in upstream openfpgaOS yet.

See [docs/SDK-README.md](docs/SDK-README.md) for the SDK's own documentation.

## About this repository

This is a fork of the openfpgaOS SDK, which is how cores for that runtime
are built: the SDK sits at the top level and the port lives in
`src/prehistorik2/`.

| Path | What it holds |
|---|---|
| `src/prehistorik2/p2/` | the game engine, from blues, with save states added |
| `src/prehistorik2/of_*.c` | the openfpgaOS backend: video, input, audio |
| `src/prehistorik2/xmp/` | libxmp, which plays the game's music |
| `dist/prehistorik2/` | the core's static files: JSON, icon, platform art |
| `tools/p2-iso.html` | builds `p2.iso` in a browser, by drag and drop |
| `tools/mkp2.sh` | the same thing in a terminal |

## Licence

The engine comes from [blues](https://github.com/cyxx/blues), which carries
no licence file and no licence headers. It is used here as it is published,
with credit, in a non-commercial hobby port; if its author objects, this
repository comes down.

The rest is clearer. The openfpgaOS SDK parts of this tree are Apache-2.0,
libxmp is MIT, the two image tools in `tools/` are GPL-2.0-or-later, and the
typeface embedded in `tools/p2-iso.html` is under the SIL Open Font
License 1.1. The prebuilt runtime under `runtime/` carries the third-party
terms described in [NOTICE](NOTICE).

## Credits

- [blues](https://github.com/cyxx/blues) by Gregory Montoir (cyxx), the
  reimplementation of the Titus engines this port stands on.
- [libxmp](https://github.com/libxmp/libxmp) by Claudio Matsuoka and
  contributors, MIT.
- [openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK) by
  ThinkElastic, Apache-2.0.
- [Analogue OS font](https://github.com/AbFarid/analogue-os-font) by
  AbFarid, OFL-1.1, used in the image builder page.
- Prehistorik 2 is (c) 1993 Titus Interactive. This project is not
  affiliated with or endorsed by the rights holders, ships no game data,
  and uses the name only to say which game it plays.

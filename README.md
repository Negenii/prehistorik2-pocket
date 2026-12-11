# Prehistorik 2 for the Analogue Pocket

Prehistorik 2, a DOS platformer from 1993, on the [Analogue Pocket](https://www.analogue.co/pocket). Built on the [blues](https://github.com/cyxx/blues) engine by cyxx and the [openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK).

Original 320x200 picture and tracker music. Memories and sleep supported.

![Title screen](docs/title.png)

![The forest of the first level](docs/forest.png)

![A cave](docs/cave.png)

## What you need

- Analogue Pocket with firmware 2.2 or newer.
- Your own copy of Prehistorik 2 for DOS. No game data in this core.

## Install

1. Unzip the release to the root of the SD card, merging with the folders already there.
2. Pack your game files into `p2.iso`, see below.
3. Copy `p2.iso` to `Assets/prehistorik2/common/` on the card.
4. Start **Prehistorik 2** from the openFPGA menu.

## Packing the game files

The folder to pack: the one with the game's `.SQZ` and `.TRK` files.

In a browser: open `tools/p2-iso.html`, drop the folder on the page and download `p2.iso`. Works offline, nothing leaves your computer.

In a terminal:

```sh
tools/mkp2.sh <game-folder> p2.iso
```

Needs `xorriso`, `mkisofs` or `hdiutil`, any of them.

Please don't share the image, it's your copy of the game.

## Controls

| Button | Action |
|---|---|
| D-Pad | Move |
| A | Club |
| B | Jump |
| Start | Start the game |
| Select | Pause. In the title menu: level codes |
| L + R | In the title menu: an Easter egg |

More at the core settings menu: **Stretch to Full Height**, in case you're not keen on black bars.

## Saves

Memories and sleep at any moment of a level. Level codes from the original game still there: Select in the title menu to enter one.

## Technical guts

Engine: blues, with one more backend for openfpgaOS next to its SDL2 one. Music: the game's own tracker modules through libxmp.

Save states: the whole game state in one block, with pointers stored relative to fixed anchors. A state from one build expected to load in the next one.

Only the game lives in this repository. The SDK with the prebuilt bitstream and `os.bin`: a submodule at `sdk/`, [my branch of the openfpgaOS SDK](https://github.com/Negenii/openfpgaSDK/tree/native-savestate). Sources of that bitstream and firmware: [my branch of openfpgaOS](https://github.com/Negenii/openfpgaCore/tree/native-savestate) with save states, sleep and the stretch option. Not in upstream yet.

## Build

Only if you want to build it yourself. Docker needed, the RISC-V toolchain lives in a container.

```sh
git clone --recursive https://github.com/Negenii/prehistorik2-pocket.git
cd prehistorik2-pocket
tools/sdk-container.sh -C src make
```

Core: `sdk/build/pocket/prehistorik2/`, ready to copy to the SD card. With `p2.iso` in `src/` it gets packed in as well.

## Credits and license

Engine: [blues](https://github.com/cyxx/blues) by cyxx. No license in its repository, used here with credit in a non-commercial hobby port.

Reference for the difficulty, map and level code screens: [pre2_port](https://github.com/missingno7/pre2_port) by missingno7.

Music player: [libxmp](https://github.com/libxmp/libxmp), MIT. SDK and runtime: [openfpgaOS SDK](https://github.com/openfpgaOS/openfpgaSDK) by ThinkElastic, Apache-2.0, third-party terms in [NOTICE](NOTICE). Font on the image builder page: [Analogue OS font](https://github.com/AbFarid/analogue-os-font) by AbFarid, OFL-1.1.

Prehistorik 2 is (c) 1993 Titus. Unofficial project, not affiliated with the rights holders.

Image tools in `tools/`: GPL-2.0-or-later

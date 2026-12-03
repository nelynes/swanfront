<h1 align="center">SwanFront</h1>

<p align="center">
  <strong>Your WonderSwan games, back on the shelf.</strong><br>
  A Slot-style shelf of carts for the <a href="https://49bitcat.com/docs/nileswan/">nileswan</a> flash cart, on real hardware.
</p>

<p align="center">
  <img src=".github/resources/shelf-concept.png" alt="Three WonderSwan carts on a wooden desk above the cart slot, the middle one named Gunpey" width="672"><br>
  <em>Concept render from the build's own tiles and palettes (tools/shelf/make_art.py), not a hardware photo yet.</em>
</p>

SwanFront is [swanshell](https://github.com/asiekierka/swanshell) with one thing added: a **Shelf view**. Open a folder of games and, instead of a list of file names, you get your carts on a desk, in the style of [Slot](https://github.com/BrandonKowalski/slot) and [slotPlus](https://github.com/nelynes/slotPlus). Flick through them, and press A to watch the cart go into the slot.

Everything else is swanshell: games start through its own launch code, so saves, EEPROM, the real-time clock, settings, translations and the file browser all work as they always have. Its sister project for the EverDrive GBA is [EverFront](https://github.com/nelynes/everfront).

## Get started

1. Format the storage card as FAT16 or FAT32 (see the [nileswan quick start](https://www.49bitcat.com/docs/nileswan/user/quickstart/)).
2. Download `swanfront` from the latest [build](../../actions) or [release](../../releases) and unzip it to the root of the card, so it has a `NILESWAN` folder. This replaces swanshell's `NILESWAN/MENU.WS`; to go back, unzip swanshell over it.
3. Put your games in folders (for example `Games/`), and open one.

The shelf needs a WonderSwan Color or SwanCrystal. On the original WonderSwan, SwanFront shows swanshell's file list.

## Using the shelf

| Button | On the shelf |
| --- | --- |
| Left / Right | Previous / next cart (hold to keep going) |
| Up / Down | Jump to the previous / next first letter |
| A | Put the cart in the slot and play |
| B | Show this folder as a list, with its folders and other files |
| START | Options for this game (erase save, delete, Settings...) |

The shelf opens for any folder with `.ws`, `.wsc` or `.pc2` games in it. To get back to it from the list, leave the folder and open it again. To use lists all the time, choose a list in **Settings > Interface > File browser > View**.

`.ws` games get the WonderSwan's black cart, and `.wsc` games a smoky one.

## Labels

Out of the box, each cart shows the game's name on a plain label. For real labels, unzip the optional **swanfront-labels** download (next to SwanFront in each build and release) to the root of the card. It's built from [slotPlus-art](https://github.com/nelynes/slotPlus-art), and its carts find their labels by their No-Intro file names, like `Final Fantasy IV (Japan).wsc`. The label art belongs to the games' publishers and isn't part of SwanFront or its licence.

To build the same pack yourself, with your own games matched by checksum whatever they're called:

    tools/shelf/build_labels.sh out --roms /path/to/your/games

Or build a pack from your own pictures and copy it to `NILESWAN/SHELF/LABELS.BIN` on the card:

    python3 tools/shelf/make_pack.py --labels Labels/WS --roms /path/to/your/games -o LABELS.BIN

- Name each picture (PNG or JPEG, any size) after its game's file, without the extension: `Gunpey (Japan).png` is the label for `Gunpey (Japan).ws`. slotPlus's `Labels/WS` folder works as it is.
- Each picture is scaled to cover the 104x40 label, cropped, and cut down to 15 colours.
- With `--roms`, a label also finds its game by the game's own footer, so it keeps working if you rename the file.
- You need Python 3 and Pillow (`pip install pillow`). The script is also in the release, in `NILESWAN/SHELF/`.

It also reads art sets laid out like [slotPlus-art](https://github.com/nelynes/slotPlus-art), where each picture is named by its game's CRC32 (`WS/support-texture/<CRC32>.png`). Give it libretro's No-Intro lists for the names, and your games to match them by checksum, whatever they're called:

    python3 tools/shelf/make_pack.py --art-set slotPlus-art/WS \
        --dat "Bandai - WonderSwan.dat" --dat "Bandai - WonderSwan Color.dat" \
        --roms /path/to/your/games -o LABELS.BIN

The `.dat` files are in [libretro-database](https://github.com/libretro/libretro-database/tree/master/metadat/no-intro). Without `--roms`, carts find their labels only when the files keep their No-Intro names.

## How it works

- `src/menu/ui/ui_shelf.c` is the Shelf view. It takes over the file browser's video memory while it's open: the desk and slot on screen 1, the carts on screen 2 (double-buffered maps, rewritten as the carts move, with the fine scroll register for the last few pixels), and a line interrupt that holds the game's name still below them. Four label slots of 13x5 tiles are loaded from the pack as carts come into view.
- `tools/shelf/make_art.py` turns the art in `assets/shelf/` into tiles, maps and palettes at build time. `tools/shelf/fetch_art.py` refreshes that art from a slotPlus checkout.
- `tools/shelf/make_pack.py` builds label packs. Its format is described at the top of the script.
- When you press A, the shelf hands the file to swanshell's `launch_router_file()`, exactly as the file list does.

## Building

The easy way is GitHub Actions: every push builds `MENU.WS` and the rest of `dist/`, and the zip is attached to the run as `swanfront`. Pushing a `v*` tag also drafts a release.

To build on your own computer you need:

- [Wonderful Toolchain](https://wonderful.asie.pl/wiki/doku.php?id=getting_started)
  - `wf-pacman -S target-wswan wf-superfamiconv wf-zx0-salvador`
- Python >= 3.11 + uv, and Pillow

Then:

    make        # NILESWAN/MENU.WS
    make dist   # everything that goes on the card

`python3 tools/shelf/test_shelf_tools.py` checks the art converter and the label pack tools.

To try a build without the cart, use 49bitcat's [nileswan-mesem](https://github.com/49bitcat/nileswan-mesem/releases) emulator (see the [emulator guide](https://www.49bitcat.com/docs/nileswan/developer/emulator/)) and copy `NILESWAN/` into its card image.

## Credits and licence

SwanFront is free software under the GNU GPL v3 or later, like swanshell. See [NOTICE.md](NOTICE.md) for the art and everyone else's parts.

---

# About swanshell

[![Translation status](https://weblate.asie.pl/widget/49bitcat/swanshell/svg-badge.svg)](https://weblate.asie.pl/engage/49bitcat/)

The primary and official file selector/launcher program for [nileswan](https://49bitcat.com/docs/nileswan/).

The name is a reference to homebrew-friendly launchers that came past and which this project was inspired by: PogoShell and MoonShell.

Documentation is available [here](https://docs.asie.pl/swanshell/).

## Building

### Requirements

- [Wonderful Toolchain](https://wonderful.asie.pl/wiki/doku.php?id=getting_started)
  - `wf-pacman -S target-wswan wf-superfamiconv wf-zx0-salvador`
- Python >= 3.11 + uv

### Instructions

    make

To build auxilliary files as well:

    make dist

To force a font rebuild:

    make -B fonts

## Contributing

### Translations

Translations are maintained using [Weblate](https://weblate.asie.pl/projects/49bitcat/swanshell/).

## License

- `docs/`: CC BY-SA 4.0
- `src/`: GPLv3

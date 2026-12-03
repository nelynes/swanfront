# Changelog

## Unreleased

The first version of SwanFront: swanshell with a Shelf view.

- **Shelf view.** A folder with WonderSwan games opens as a row of carts on a desk, over the WonderSwan's cart slot. Left and Right move along the shelf, Up and Down jump by first letter, and A puts the cart in the slot and starts the game. B shows the folder as a list, and START opens the game's options.
- **Carts:** black for `.ws` games, smoky for `.wsc` games, with the board and contacts at the bottom. The carts either side of the middle one are dimmed.
- **Labels:** from a label pack (`NILESWAN/SHELF/LABELS.BIN`), built with `tools/shelf/make_pack.py` from pictures named after the games. Games without a label get a plain one with their name.
- **Label pack download:** every build also makes `swanfront-labels`, a ready-made pack of WonderSwan labels from slotPlus-art (`tools/shelf/build_labels.sh`). `make_pack.py` reads slotPlus-art style art sets, and matches your games by checksum with `--roms`.
- **Settings:** File browser > View has a new choice, Shelf, which is the default. A list is still one setting away.
- Colour consoles only. The original WonderSwan keeps swanshell's file list.
- Builds on GitHub Actions for every push. A `v*` tag drafts a release.

Tested on a SwanCrystal: the shelf shows a folder's games, and a cart picked from it starts and plays.

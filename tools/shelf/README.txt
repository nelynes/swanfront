SwanFront - the Shelf view
==========================

Open a folder that has WonderSwan games in it and SwanFront shows them as
carts on a shelf. It works on the WonderSwan Color and SwanCrystal. On the
original WonderSwan, you get the normal file list instead.

Controls
  Left / Right    previous / next cart (hold to keep going)
  Up / Down       jump to the previous / next first letter
  A               put the cart in the slot and play
  B               show this folder as a list (folders, other files)
  START           options for this game (erase save, delete, ...)

To get back to the shelf from the list, leave the folder and open it again.
To turn the shelf off, press START, pick Settings, then Interface > File
browser > View, and choose a list.

Labels
  Without labels, each cart shows the game's name. To give carts their real
  labels, build a label pack on your computer and copy it here, as
  NILESWAN/SHELF/LABELS.BIN:

    python3 make_pack.py --labels <pictures folder> --roms <games folder> -o LABELS.BIN

  Needs Python 3 and Pillow (pip install pillow).
  Name each picture after its game file, without the extension:
  "Gunpey (Japan).png" is the label for "Gunpey (Japan).ws". slotPlus's
  Labels/WS folder works as it is. With --roms, labels also follow a game
  if you rename its file.

SwanFront is free software under the GNU GPL v3 or later. It is based on
swanshell by Adrian "asie" Siekierka. https://github.com/nelynes/swanfront

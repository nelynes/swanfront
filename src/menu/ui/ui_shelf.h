/**
 * Copyright (c) 2026 Nelynes
 *
 * This file is part of SwanFront, a fork of swanshell.
 *
 * SwanFront is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * SwanFront is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with SwanFront. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef UI_SHELF_H_
#define UI_SHELF_H_

#include <stdbool.h>
#include <stdint.h>
#include <wonderful.h>
#include <nilefs.h>

// What the file selector should do once the shelf closes.
#define UI_SHELF_FILES  0 // show this folder as a list (B was pressed)
#define UI_SHELF_RESCAN 1 // something on the card changed; rescan, then shelf again

/**
 * Is this file one the shelf shows as a cart (.ws, .wsc, .pc2)?
 */
bool ui_shelf_is_cart(const FILINFO __far *fno, uint8_t extension_loc);

/**
 * Can the shelf be shown for the scanned folder? Needs a colour console and
 * at least one cart among the first @p count entries.
 */
bool ui_shelf_available(uint16_t count);

/**
 * Show the folder that ui_file_selector_scan_directory() scanned last as a
 * shelf of carts. Launches games itself.
 *
 * @param offset In: the list entry to start on. Out: the entry last selected.
 * @param count Number of scanned entries.
 * @return UI_SHELF_FILES or UI_SHELF_RESCAN.
 */
uint16_t ui_shelf(uint16_t *offset, uint16_t count);

#endif /* UI_SHELF_H_ */

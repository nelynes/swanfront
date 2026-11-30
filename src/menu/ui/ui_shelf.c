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

/*
 * The Shelf view: the folder's games as a row of carts on a desk, in the
 * style of Slot (https://github.com/BrandonKowalski/slot) and slotPlus.
 *
 * Colour consoles only. The view borrows the file browser's video memory
 * while it is open and gives it back (ui_init) when it closes:
 *
 *   0x2800, 0x3000  screen 2 maps, double-buffered (carts and text)
 *   0x3800          screen 1 map (desk and cart slot), as in the browser
 *   0x4000-0x7FFF   bank 0 tiles: blank, cart frame, text, 4 label slots
 *   0x8000-0xBFFF   bank 1 tiles: desk and cart slot
 *
 * Carts move by rewriting screen 2's map every frame they move, with the
 * fine scroll register covering the last 0-7 pixels. A line interrupt puts
 * the scroll back to 0 below the carts, so the game's name stays still.
 *
 * Palettes: 0-1 desk and slot, 2-5 cart shells (ws, wsc, dimmed ws, dimmed
 * wsc), 6-9 the same for the board strip, 10-13 label slots, 14 name, 15 strip
 * text.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ws.h>
#include <ws/display.h>
#include <ws/system.h>
#include <nilefs.h>
#include "bitmap.h"
#include "launch/launch_router.h"
#include "main.h"
#include "settings.h"
#include "strings.h"
#include "ui.h"
#include "ui_dialog.h"
#include "ui_file_selector.h"
#include "ui_shelf.h"
#include "util/file.h"
#include "util/input.h"
#include "lang.h"
#include "lang_gen.h"
#include "shelf_art.h"

// --- Layout ---------------------------------------------------------------

#define MAP_W 32
#define MAP_A ((uint16_t ws_iram*) 0x2800)
#define MAP_B ((uint16_t ws_iram*) 0x3000)

#define CART_ROW 3          // screen row of the top of a cart's stamp
#define NAME_ROW 13
#define STATUS_ROW 16
#define LINE_SPLIT 100      // below the carts, above the name
#define VISIBLE_COLS 29     // 28 columns, plus one for the fine scroll

#define REST_X 52           // screen x of the selected cart at rest
#define PITCH 128           // px from one cart to the next (16 tiles)
#define PITCH_TILES 16
#define NEAR 3              // carts tracked either side of the selection
#define OFFSET_MAX (2 * PITCH)

#define DROP_SEATED 64      // px the cart goes down into the slot
#define SEATED_FRAMES 24

// --- Tiles and palettes -------------------------------------------------------

#define T_BLANK 0
#define T_FRAME 1
#define T_NAME (T_FRAME + SHELF_FRAME_TILE_COUNT)
#define NAME_W 28
#define TEXT_H 2
#define T_COUNT (T_NAME + NAME_W * TEXT_H)
#define COUNT_W 8
#define COUNT_COL 1
#define T_FOLDER (T_COUNT + COUNT_W * TEXT_H)
#define FOLDER_W 10
#define FOLDER_COL 17
#define T_LABEL (T_FOLDER + FOLDER_W * TEXT_H)
#define SLOTS 4
#define T_BG 512

_Static_assert(T_LABEL + SLOTS * SHELF_LABEL_TILES <= 512, "shelf tiles do not fit in bank 0");
_Static_assert(SHELF_BG_TILE_COUNT <= 512, "desk tiles do not fit in bank 1");

#define PAL_CART 2
#define PAL_DECAL 6
#define PAL_LABEL 10
#define PAL_NAME 14
#define PAL_STATUS 15

#define LABEL_PX_W (SHELF_LABEL_W * 8)
#define LABEL_PX_H (SHELF_LABEL_H * 8)
#define LABEL_BYTES (SHELF_LABEL_TILES * 32)

// A label with no picture: cream paper, blue bands, dark ink (index 1 and 5).
static const uint16_t __far plain_label_palette[16] = {
    0x000, 0x223, 0x000, 0x000, 0xEEC, 0x223, 0x46A, 0xFFF,
    0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000
};
// Name over the desk: 1 = text, 2 = shadow, 3 = text over shadow.
static const uint16_t __far name_palette[4] = { 0x000, 0xEED, 0x211, 0xEED };
// Text on the cart slot.
static const uint16_t __far status_palette[4] = { 0x000, 0x445, 0xFFF, 0x445 };

DEFINE_STRING_LOCAL(s_shelf_pack_path, "/NILESWAN/SHELF/LABELS.BIN");
DEFINE_STRING_LOCAL(s_shelf_counter, "%u/%u");

// --- State ------------------------------------------------------------------

static uint16_t entry_count;
static uint16_t sel;                 // list position of the selected cart
static int16_t nbr[2 * NEAR + 1];   // carts around it (sel at NEAR), -1 = none
static uint16_t cart_total, cart_ordinal;
static int16_t offset;               // how far the shelf is from rest, px
static bool dirty;
static bool map_b_front;
static uint8_t fine_x;

static uint16_t slot_cart[SLOTS];    // list position in each label slot
static uint8_t slot_shell[SLOTS];    // 0 = .ws, 1 = .wsc
static int8_t slot_lit[SLOTS];       // palette now in VRAM: 1 bright, 0 dim, -1 none
static uint16_t slot_pal[SLOTS][16];

static bool pack_ok;
static uint16_t pack_keys;
static uint32_t pack_first;

static bool saved_force_horizontal;

// --- Files --------------------------------------------------------------------

bool ui_shelf_is_cart(const FILINFO __far *fno, uint8_t extension_loc) {
    if (fno->fattrib & AM_DIR || extension_loc == 255)
        return false;
    const char __far *ext = fno->fname + extension_loc;
    return !strcasecmp(ext, s_file_ext_ws)
        || !strcasecmp(ext, s_file_ext_wsc)
        || !strcasecmp(ext, s_file_ext_pc2);
}

static bool entry_is_cart(uint16_t pos) {
    file_selector_entry_t __far *e = ui_file_selector_open_fno(pos);
    return ui_shelf_is_cart(&e->fno, e->extension_loc);
}

static int16_t find_cart(int16_t pos, int16_t dir) {
    while (pos >= 0 && pos < (int16_t) entry_count) {
        if (entry_is_cart(pos))
            return pos;
        pos += dir;
    }
    return -1;
}

DEFINE_STRING_LOCAL(s_shelf_system_dir, "/NILESWAN");

// The menu's own folder (MENU.WS, fonts, ...) is never a shelf.
static bool in_system_dir(void) {
    char path[FF_LFN_BUF + 1];
    if (f_getcwd(path, sizeof(path)) != FR_OK)
        return false;
    uint8_t n = sizeof("/NILESWAN") - 1;
    if (strncasecmp(path, s_shelf_system_dir, n))
        return false;
    return path[n] == 0 || path[n] == '/';
}

bool ui_shelf_available(uint16_t count) {
    if (!ws_system_is_color_active() || in_system_dir())
        return false;
    entry_count = count;
    return find_cart(0, 1) >= 0;
}

// Copies the entry's name to buf, and returns where its extension starts.
static uint8_t entry_name(uint16_t pos, char *buf, uint16_t size) {
    file_selector_entry_t __far *e = ui_file_selector_open_fno(pos);
    strncpy(buf, e->fno.fname, size - 1);
    buf[size - 1] = 0;
    uint8_t ext = e->extension_loc;
    return ext >= size ? size - 1 : ext;
}

// The name to show: no extension, and no " (Japan)" or " [!]" tags.
static void title_of(char *name, uint8_t ext) {
    name[ext] = 0;
    for (char *p = name; *p; p++) {
        if (p != name && p[-1] == ' ' && (*p == '(' || *p == '[')) {
            p[-1] = 0;
            break;
        }
    }
}

static void refresh_near(void) {
    nbr[NEAR] = sel;
    for (int i = 1; i <= NEAR; i++) {
        int16_t r = nbr[NEAR + i - 1];
        int16_t l = nbr[NEAR - i + 1];
        nbr[NEAR + i] = r < 0 ? -1 : find_cart(r + 1, 1);
        nbr[NEAR - i] = l < 0 ? -1 : find_cart(l - 1, -1);
    }
}

static void count_carts(void) {
    cart_total = 0;
    cart_ordinal = 0;
    for (uint16_t i = 0; i < entry_count; i++) {
        if (entry_is_cart(i)) {
            if (i < sel)
                cart_ordinal++;
            cart_total++;
        }
    }
}

// --- Label pack -----------------------------------------------------------------

static uint32_t crc32_add(uint32_t crc, const uint8_t __far *data, uint16_t len, bool lower) {
    while (len--) {
        uint8_t c = *(data++);
        if (lower && c >= 'A' && c <= 'Z')
            c += 32;
        crc ^= c;
        for (uint8_t k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320UL & -(crc & 1));
    }
    return crc;
}

static void pack_check(void) {
    FIL fp;
    uint8_t header[16];
    unsigned int br;

    pack_ok = false;
    if (f_open_far(&fp, s_shelf_pack_path, FA_OPEN_EXISTING | FA_READ) != FR_OK)
        return;
    if (f_read(&fp, header, 16, &br) == FR_OK && br == 16
        && header[0] == 'S' && header[1] == 'W' && header[2] == 'F' && header[3] == 'L'
        && header[4] == 1 && header[5] == 0
        && header[8] == SHELF_LABEL_W && header[9] == SHELF_LABEL_H) {
        pack_keys = header[6] | ((uint16_t) header[7] << 8);
        pack_first = *((uint32_t*) (header + 12));
        pack_ok = true;
    }
    f_close(&fp);
}

// Finds a key in the pack's sorted key table; returns its label, or -1.
static int32_t pack_find(FIL *fp, uint32_t key) {
    uint16_t lo = 0, hi = pack_keys;
    uint32_t entry[2];
    unsigned int br;

    while (lo < hi) {
        uint16_t mid = (lo + hi) >> 1;
        if (f_lseek(fp, 16 + ((uint32_t) mid << 3)) != FR_OK)
            return -1;
        if (f_read(fp, entry, 8, &br) != FR_OK || br != 8)
            return -1;
        if (entry[0] == key)
            return entry[1];
        if (entry[0] < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return -1;
}

// The game's footer key: the crc32 of its last 16 bytes, top bit clear.
__attribute__((noinline))
static uint32_t footer_key(const char *name) {
    FIL fp;
    uint8_t footer[16];
    unsigned int br;
    uint32_t key = 0xFFFFFFFF;

    if (f_open(&fp, name, FA_OPEN_EXISTING | FA_READ) != FR_OK)
        return key;
    if (f_size(&fp) >= 16
        && f_lseek(&fp, f_size(&fp) - 16) == FR_OK
        && f_read(&fp, footer, 16, &br) == FR_OK && br == 16
        && footer[0] == 0xEA) {
        key = ~crc32_add(0xFFFFFFFF, footer, 16, false) & 0x7FFFFFFF;
    }
    f_close(&fp);
    return key;
}

// Reads the pack's label for this game into a slot. False if it has none.
__attribute__((noinline))
static bool pack_load(uint8_t slot, const char *name, uint8_t ext) {
    FIL fp;
    unsigned int br;
    bool ok = false;

    uint32_t fkey = footer_key(name);
    uint32_t nkey = ~crc32_add(0xFFFFFFFF, (const uint8_t*) name, ext, true) | 0x80000000;

    if (f_open_far(&fp, s_shelf_pack_path, FA_OPEN_EXISTING | FA_READ) != FR_OK)
        return false;
    int32_t n = -1;
    if (fkey != 0xFFFFFFFF)
        n = pack_find(&fp, fkey);
    if (n < 0)
        n = pack_find(&fp, nkey);
    if (n >= 0
        && f_lseek(&fp, pack_first + (uint32_t) n * (32 + LABEL_BYTES)) == FR_OK
        && f_read(&fp, slot_pal[slot], 32, &br) == FR_OK && br == 32
        && f_read(&fp, WS_TILE_4BPP_MEM(T_LABEL + slot * SHELF_LABEL_TILES), LABEL_BYTES, &br) == FR_OK
        && br == LABEL_BYTES) {
        ok = true;
    }
    f_close(&fp);
    return ok;
}

// --- Drawing ------------------------------------------------------------------

static inline bitmap_t text_bitmap(uint16_t tile, uint8_t width) {
    return BITMAP(WS_TILE_4BPP_MEM(tile), width, TEXT_H, 4);
}

// A label with the game's name on it, for games the pack doesn't have.
static void plain_label(uint8_t slot, char *title) {
    bitmap_t bm = BITMAP(WS_TILE_4BPP_MEM(T_LABEL + slot * SHELF_LABEL_TILES), SHELF_LABEL_W, SHELF_LABEL_H, 4);
    bitmap_rect_fill(&bm, 0, 0, LABEL_PX_W, LABEL_PX_H, BITMAP_COLOR_4BPP(4));
    bitmap_rect_fill(&bm, 0, 0, LABEL_PX_W, 4, BITMAP_COLOR_4BPP(6));
    bitmap_rect_fill(&bm, 0, LABEL_PX_H - 4, LABEL_PX_W, 4, BITMAP_COLOR_4BPP(6));

    bitmapfont_set_active_font(font8_bitmap);
    uint16_t w, h;
    uint16_t cut = strlen(title);
    // Shorten long names until they fit on the label: "A very long na..".
    while (true) {
        w = LABEL_PX_W - 8;
        bitmapfont_get_string_box(title, &w, &h, 0);
        if (h <= LABEL_PX_H - 10 || cut < 2)
            break;
        do {
            cut--;
        } while (cut > 0 && (title[cut] & 0xC0) == 0x80);
        title[cut] = '.';
        title[cut + 1] = '.';
        title[cut + 2] = 0;
    }
    for (uint8_t i = 0; i < 16; i++)
        slot_pal[slot][i] = plain_label_palette[i];
    if (h > LABEL_PX_H - 10)
        return;
    bitmapfont_draw_string_box(&bm, 4, (LABEL_PX_H - h) >> 1, title, LABEL_PX_W - 8, 0, BITMAPFONT_BOX_CENTERED);
}

static void load_slot(uint8_t slot, uint16_t pos) {
    char name[FF_LFN_BUF + 1];
    uint8_t ext = entry_name(pos, name, sizeof(name));

    slot_cart[slot] = pos;
    slot_lit[slot] = -1;
    slot_shell[slot] = (ext < sizeof(name) - 1 && !strcasecmp(name + ext, s_file_ext_wsc)) ? 1 : 0;

    if (pack_ok && pack_load(slot, name, ext))
        return;
    title_of(name, ext);
    plain_label(slot, name);
}

static bool on_screen(int16_t sx) {
    return sx > -(SHELF_STAMP_W * 8) && sx < WS_DISPLAY_WIDTH_PIXELS;
}

static uint8_t slot_of(uint16_t pos) {
    for (uint8_t i = 0; i < SLOTS; i++) {
        if (slot_cart[i] == pos)
            return i;
    }
    return 0xFF;
}

// Makes sure every cart on screen has its label loaded.
static void load_visible(void) {
    for (int8_t j = -NEAR; j <= NEAR; j++) {
        int16_t pos = nbr[NEAR + j];
        if (pos < 0 || !on_screen(REST_X + offset + j * PITCH) || slot_of(pos) != 0xFF)
            continue;
        // Reuse a slot whose cart is off screen.
        uint8_t victim = 0;
        for (uint8_t s = 0; s < SLOTS; s++) {
            bool used = false;
            for (int8_t k = -NEAR; k <= NEAR; k++) {
                if (nbr[NEAR + k] >= 0 && slot_cart[s] == (uint16_t) nbr[NEAR + k]
                    && on_screen(REST_X + offset + k * PITCH)) {
                    used = true;
                    break;
                }
            }
            if (!used) {
                victim = s;
                break;
            }
        }
        load_slot(victim, pos);
    }
}

static int8_t centre_cart(void) {
    return (int8_t) ((-offset + (PITCH / 2)) >> 7);
}

// Writes the carts into a screen 2 map.
static void compose(uint16_t ws_iram *map, bool only_selected) {
    int16_t base = REST_X + offset;
    fine_x = (-base) & 7;
    int16_t col0 = (base + fine_x) >> 3;
    int8_t centre = centre_cart();

    for (int16_t c = 0; c < VISIBLE_COLS; c++) {
        int16_t rel = c - col0;
        int16_t j = rel >> 4;           // arithmetic: floor for negatives too
        uint8_t sc = rel & (PITCH_TILES - 1);
        uint16_t ws_iram *dst = map + CART_ROW * MAP_W + c;
        int16_t pos = (j >= -NEAR && j <= NEAR) ? nbr[NEAR + j] : -1;
        uint8_t slot = 0xFF;

        if (pos >= 0 && sc < SHELF_STAMP_W && (!only_selected || j == 0))
            slot = slot_of(pos);
        if (slot == 0xFF) {
            for (uint8_t r = 0; r < SHELF_STAMP_H; r++, dst += MAP_W)
                *dst = T_BLANK;
            continue;
        }

        uint8_t shell = slot_shell[slot] + (j == centre ? 0 : 2);
        const uint16_t __far *src = shelf_cart_map + sc;
        for (uint8_t r = 0; r < SHELF_STAMP_H; r++, dst += MAP_W, src += SHELF_STAMP_W) {
            uint16_t e = *src;
            if (e == SHELF_CELL_EMPTY) {
                *dst = T_BLANK;
            } else if (e == SHELF_CELL_LABEL) {
                *dst = (T_LABEL + slot * SHELF_LABEL_TILES
                        + (sc - SHELF_LABEL_COL) * SHELF_LABEL_H + (r - SHELF_LABEL_ROW))
                     | WS_SCREEN_ATTR_PALETTE(PAL_LABEL + slot);
            } else {
                *dst = (T_FRAME + (e & 0x1FF))
                     | WS_SCREEN_ATTR_PALETTE(((e & SHELF_CELL_DECAL) ? PAL_DECAL : PAL_CART) + shell)
                     | (e & SHELF_CELL_FLIP);
            }
        }
    }
}

static uint16_t dim(uint16_t c) {
    return ((((c >> 8) & 0xF) * 10 >> 4) << 8)
         | ((((c >> 4) & 0xF) * 10 >> 4) << 4)
         | ((c & 0xF) * 10 >> 4);
}

static void update_label_palettes(void) {
    int8_t centre = centre_cart();
    int16_t lit_pos = nbr[NEAR + centre];
    for (uint8_t s = 0; s < SLOTS; s++) {
        int8_t lit = (lit_pos >= 0 && slot_cart[s] == (uint16_t) lit_pos) ? 1 : 0;
        if (slot_lit[s] == lit)
            continue;
        uint16_t ws_iram *pal = WS_DISPLAY_COLOR_MEM(PAL_LABEL + s);
        for (uint8_t i = 1; i < 16; i++)
            pal[i] = lit ? slot_pal[s][i] : dim(slot_pal[s][i]);
        slot_lit[s] = lit;
    }
}

static void draw_name(void) {
    char name[FF_LFN_BUF + 1];
    uint8_t ext = entry_name(sel, name, sizeof(name));
    title_of(name, ext);

    bitmap_t bm = text_bitmap(T_NAME, NAME_W);
    bitmap_t shadow = bm;
    shadow.start = ((uint8_t ws_iram*) bm.start) + 1;

    bitmap_rect_fill(&bm, 0, 0, NAME_W * 8, TEXT_H * 8, BITMAP_COLOR_4BPP(0));
    bitmapfont_set_active_font(font16_bitmap);
    uint16_t max = NAME_W * 8 - 6;
    uint16_t w = bitmapfont_get_string_width(name, max);
    uint16_t h = bitmapfont_get_font_height();
    uint16_t x = (NAME_W * 8 - w) >> 1;
    uint16_t y = h < TEXT_H * 8 - 1 ? (TEXT_H * 8 - 1 - h) >> 1 : 0;
    // The shadow sits one pixel down and right, if there's room for it.
    if (y + 1 + h <= TEXT_H * 8)
        bitmapfont_draw_string(&shadow, x + 1, y + 1, name, max);
    bitmapfont_draw_string(&bm, x, y, name, max);
}

static void draw_counter(void) {
    char buf[16];

    bitmapfont_set_active_font(font8_bitmap);
    bitmap_t bm = text_bitmap(T_COUNT, COUNT_W);
    bitmap_rect_fill(&bm, 0, 0, COUNT_W * 8, TEXT_H * 8, BITMAP_COLOR_4BPP(0));
    sprintf(buf, s_shelf_counter, cart_ordinal + 1, cart_total);
    bitmapfont_draw_string(&bm, 0, 4, buf, COUNT_W * 8);
}

static void draw_folder(void) {
    char buf[FF_LFN_BUF + 1];

    bitmapfont_set_active_font(font8_bitmap);
    bitmap_t bm = text_bitmap(T_FOLDER, FOLDER_W);
    bitmap_rect_fill(&bm, 0, 0, FOLDER_W * 8, TEXT_H * 8, BITMAP_COLOR_4BPP(0));
    if (f_getcwd(buf, sizeof(buf)) == FR_OK) {
        // The last part of the path ("/" shows nothing).
        char *folder = buf;
        for (char *p = buf; *p; p++) {
            if (*p == '/')
                folder = p + 1;
        }
        uint16_t w = bitmapfont_get_string_width(folder, FOLDER_W * 8);
        bitmapfont_draw_string(&bm, FOLDER_W * 8 - w, 4, folder, FOLDER_W * 8);
    }
}

// Points a text area's cells at its tiles (column by column) in both maps.
static void place_text(uint16_t tile, uint8_t col, uint8_t row, uint8_t width, uint8_t pal) {
    for (uint8_t x = 0; x < width; x++) {
        for (uint8_t y = 0; y < TEXT_H; y++) {
            uint16_t v = (tile + x * TEXT_H + y) | WS_SCREEN_ATTR_PALETTE(pal);
            MAP_A[(row + y) * MAP_W + col + x] = v;
            MAP_B[(row + y) * MAP_W + col + x] = v;
        }
    }
}

static void clear_text(uint8_t row) {
    for (uint8_t y = 0; y < TEXT_H; y++) {
        memset(MAP_A + (row + y) * MAP_W, 0, MAP_W * 2);
        memset(MAP_B + (row + y) * MAP_W, 0, MAP_W * 2);
    }
}

// --- Display ------------------------------------------------------------------

__attribute__((assume_ss_data, interrupt))
static void __far shelf_line_handler(void) {
    // Below the carts: put screen 2 back, so the name doesn't move with them.
    outportw(WS_SCR2_SCRL_X_PORT, 0);
    ws_int_ack(WS_INT_ACK_LINE_MATCH);
}

static void present(uint8_t drop) {
    uint16_t ws_iram *front = map_b_front ? MAP_B : MAP_A;
    outportb(WS_SCR_BASE_PORT, WS_SCR_BASE_ADDR1(ui_screen_bg) | WS_SCR_BASE_ADDR2(front));
    outportb(WS_SCR2_SCRL_X_PORT, fine_x);
    outportb(WS_SCR2_SCRL_Y_PORT, (uint8_t) -drop);
}

static void shelf_enter(void) {
    ui_hide();
    ui_hide_icons();
    saved_force_horizontal = (bitmap_rotation & 2) != 0;
    bitmap_set_screen_force_horizontal(true);
    signal_display_orientation(WS_LCD_ICON_ORIENT_H);

    // Tiles.
    memset(WS_TILE_4BPP_MEM(T_BLANK), 0, 32);
    ws_gdma_copyp(WS_TILE_4BPP_MEM(T_FRAME), shelf_frame_tiles, sizeof(shelf_frame_tiles));
    ws_gdma_copyp(WS_TILE_4BPP_MEM(T_BG), shelf_bg_tiles, sizeof(shelf_bg_tiles));

    // Palettes.
    ws_gdma_copyp(WS_DISPLAY_COLOR_MEM(0), shelf_bg_palettes, sizeof(shelf_bg_palettes));
    ws_gdma_copyp(WS_DISPLAY_COLOR_MEM(PAL_CART), shelf_cart_palettes, sizeof(shelf_cart_palettes));
    for (uint8_t i = 0; i < 4; i++) {
        WS_DISPLAY_COLOR_MEM(PAL_NAME)[i] = name_palette[i];
        WS_DISPLAY_COLOR_MEM(PAL_STATUS)[i] = status_palette[i];
    }
    outportb(WS_DISPLAY_BACK_PORT, 0);

    // Screen 1: the desk and the slot, from bank 1.
    for (uint8_t y = 0; y < WS_DISPLAY_HEIGHT_TILES; y++) {
        for (uint8_t x = 0; x < WS_DISPLAY_WIDTH_TILES; x++) {
            ui_screen_bg[y * MAP_W + x] = shelf_bg_map[y * WS_DISPLAY_WIDTH_TILES + x] | WS_SCREEN_ATTR_BANK(1);
        }
    }
    outportw(WS_SCR1_SCRL_X_PORT, 0);

    // Screen 2: blank, then the text areas.
    memset(MAP_A, 0, MAP_W * MAP_W * 2);
    memset(MAP_B, 0, MAP_W * MAP_W * 2);
    place_text(T_NAME, 0, NAME_ROW, NAME_W, PAL_NAME);
    place_text(T_COUNT, COUNT_COL, STATUS_ROW, COUNT_W, PAL_STATUS);
    place_text(T_FOLDER, FOLDER_COL, STATUS_ROW, FOLDER_W, PAL_STATUS);

    for (uint8_t s = 0; s < SLOTS; s++) {
        slot_cart[s] = 0xFFFF;
        slot_lit[s] = -1;
    }

    ws_int_set_handler(WS_INT_LINE_MATCH, shelf_line_handler);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, LINE_SPLIT);
    ws_int_ack(WS_INT_ACK_LINE_MATCH);
    ws_int_enable(WS_INT_ENABLE_LINE_MATCH);
}

static void shelf_leave(void) {
    ws_int_disable(WS_INT_ENABLE_LINE_MATCH);
    ui_hide();
    bitmap_set_screen_force_horizontal(saved_force_horizontal);
    ui_init();
    ui_layout_bars();
    ui_draw_titlebar(NULL);
}

static void show_frame(uint8_t drop, bool only_selected) {
    load_visible();
    compose(map_b_front ? MAP_A : MAP_B, only_selected);
    idle_until_vblank();
    map_b_front = !map_b_front;
    present(drop);
    update_label_palettes();
}

// --- Actions --------------------------------------------------------------------

static void select_cart(int16_t pos, int16_t slide) {
    sel = pos;
    offset += slide;
    if (offset > OFFSET_MAX) offset = OFFSET_MAX;
    if (offset < -OFFSET_MAX) offset = -OFFSET_MAX;
    refresh_near();
    draw_name();
    draw_counter();
    dirty = true;
}

static void step(int8_t dir) {
    int16_t pos = nbr[NEAR + dir];
    if (pos < 0)
        return;
    cart_ordinal += dir;
    select_cart(pos, dir * PITCH);
}

static char initial(uint16_t pos) {
    file_selector_entry_t __far *e = ui_file_selector_open_fno(pos);
    char c = e->fno.fname[0];
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

// Up and down jump to the next or previous first letter.
static void jump(int8_t dir) {
    char from = initial(sel);
    int16_t pos = sel;
    int16_t next;
    while ((next = find_cart(pos + dir, dir)) >= 0) {
        pos = next;
        if (initial(pos) != from)
            break;
    }
    if (pos == sel)
        return;
    if (dir < 0) {
        // Land on the first game of that letter.
        char to = initial(pos);
        while ((next = find_cart(pos - 1, -1)) >= 0 && initial(next) == to)
            pos = next;
    }
    sel = pos;
    count_carts();
    offset = 0;
    select_cart(pos, dir * PITCH);
}

static void insert_and_launch(void) {
    char name[FF_LFN_BUF + 1];

    // Only the selected cart moves; it goes down into the slot.
    clear_text(NAME_ROW);
    clear_text(STATUS_ROW);
    ws_int_disable(WS_INT_ENABLE_LINE_MATCH);
    ws_display_set_screen2_window(0, 0, WS_DISPLAY_WIDTH_PIXELS, STATUS_ROW * 8);
    outportb(WS_DISPLAY_CTRL_PORT, WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SCR2_ENABLE | WS_DISPLAY_CTRL_SCR2_WIN_INSIDE);

    offset = 0;
    uint8_t drop = 0, speed = 1;
    while (drop < DROP_SEATED) {
        drop += speed++;
        if (drop > DROP_SEATED) drop = DROP_SEATED;
        show_frame(drop, true);
    }
    for (uint8_t i = 0; i < SEATED_FRAMES; i++)
        idle_until_vblank();

    uint8_t ext = entry_name(sel, name, sizeof(name));
    shelf_leave();
    ui_draw_statusbar(lang_keys[LK_UI_STATUS_LOADING]);
    ui_show();

    int16_t result = launch_router_file(name, name + ext, 0);
    // Only back here if the game didn't start.
    if (result && result != LAUNCH_ROUTER_OK_SRAM_UNCHANGED)
        ui_dialog_error_check(result, NULL, 0);
}

static bool options(void) {
    char name[FF_LFN_BUF + 1];
    entry_name(sel, name, sizeof(name));
    uint8_t attrib = ui_file_selector_open_fno(sel)->fno.fattrib;

    shelf_leave();
    ui_draw_statusbar(NULL);
    ui_show();
    return ui_file_selector_options(name, attrib);
}

// --- Main loop ----------------------------------------------------------------

uint16_t ui_shelf(uint16_t *offset_io, uint16_t count) {
    entry_count = count;
    int16_t start = *offset_io < count ? find_cart(*offset_io, 1) : -1;
    if (start < 0)
        start = find_cart(count - 1, -1);
    if (start < 0)
        return UI_SHELF_FILES;

    pack_check();

enter:
    sel = start;
    offset = 0;
    count_carts();
    shelf_enter();
    refresh_near();
    draw_name();
    draw_counter();
    draw_folder();

    // Draw into both maps, then turn the display on.
    map_b_front = false;
    load_visible();
    compose(MAP_A, false);
    compose(MAP_B, false);
    present(0);
    update_label_palettes();
    outportb(WS_DISPLAY_CTRL_PORT, WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SCR2_ENABLE);
    dirty = false;
    input_wait_clear();

    while (true) {
        if (dirty) {
            show_frame(0, false);
            dirty = false;
        } else {
            idle_until_vblank();
            // The line interrupt zeroed it for the name; put it back for the carts.
            outportb(WS_SCR2_SCRL_X_PORT, fine_x);
        }

        input_update();
        uint16_t keys = input_pressed;

        if (keys & (KEY_RIGHT | KEY_ARIGHT)) step(1);
        else if (keys & (KEY_LEFT | KEY_ALEFT)) step(-1);
        else if (keys & (KEY_DOWN | KEY_ADOWN)) jump(1);
        else if (keys & (KEY_UP | KEY_AUP)) jump(-1);

        if (keys & WS_KEY_A) {
            *offset_io = sel;
            insert_and_launch();
            return UI_SHELF_RESCAN;
        }
        if (keys & WS_KEY_B) {
            *offset_io = sel;
            shelf_leave();
            return UI_SHELF_FILES;
        }
        if (keys & WS_KEY_START) {
            *offset_io = sel;
            // Back to the file browser if the files changed, or the view was
            // switched to a list in Settings.
            if (options() || settings.file_view != SETTING_FILE_VIEW_SHELF)
                return UI_SHELF_RESCAN;
            start = sel;
            goto enter;
        }

        // Ease the shelf back to rest.
        if (offset) {
            int16_t d = offset / 4;
            if (!d) d = offset > 0 ? 1 : -1;
            offset -= d;
            dirty = true;
        }
    }
}

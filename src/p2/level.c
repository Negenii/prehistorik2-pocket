
/* level main loop */

#include "../plat_savestate.h"
#include "game.h"
#include "mixer.h"
#include "resource.h"
#include "savestate.h"
#include "sys.h"
#include "util.h"

/* A landmark for saved states: pointers into this file's tables are measured from it. */
const uint8_t level_anchor[8] = { 'L', 1, 2, 3, 4, 5, 6, 7 };

static const bool _score_8_digits = true; /* maximum score 99.999.999 */

static const bool _demo_inputs = false;

/* The engine hard-coded expert. The original asks the player, so the choice
 * now comes from the difficulty screen. */
extern bool g_mode_expert;
#define _expert g_mode_expert

static const bool _redraw_panel = true;

static const uint16_t _undefined = 0x55AA;

static void level_completed_bonuses_animation();
static void level_player_death_animation();

static const uint8_t next_level_tbl[] = { 0xFF, 0x0C, 0x0B, 0x0A, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0x0E };

static void set_level_palette() {
	if (g_options.hybrid_color && g_vars.level_num == 2) {
		uint8_t palette[16 * 3];
		memcpy(palette, palettes_tbl[2], 16 * 3);
		palette[4] = 0x05;
		palette[5] = 0x32;
		g_sys.set_screen_palette(palette, 0, 16, 6);
		return;
	}
	g_sys.set_screen_palette(palettes_tbl[g_vars.level_num], 0, 16, 6);
}

static int load_level_data_get_tilemap_size(int num, const uint8_t *lev, const uint8_t *uni) {
	static const uint8_t level_height_tbl[] = { 0x31, 0x68, 0x31, 0x2D, 0x80, 0x80, 0x80, 0x56, 0x6E, 0x0C, 0x18, 0x33, 0x33, 0x26, 0xAD, 0x54 };
	g_vars.tilemap.h = level_height_tbl[num];
	const int tilemap_size = level_height_tbl[num] << 8;
	g_vars.tilemap.size = tilemap_size;
	int offset = 0;
	for (int i = 0; i < 512; i += 2) {
		const uint16_t num = READ_LE_UINT16(lev + tilemap_size + i);
		if (num == 0xFFFF) {
			continue;
		}
		if (num < 0x100) {
			offset += 128;
		} else {
			/* 'UNION' tile */
		}
	}
	return tilemap_size + 512 + offset;
}

static bool level_check_tilemap_offset(uint16_t offset) {
	const uint8_t x = offset & 255;
	const uint8_t y = offset >> 8;
	if (y >= g_vars.tilemap.h) {
		print_debug(DBG_GAME, "invalid tilemap offset %d (%d,%d)", (int16_t)offset, x, y);
		return false;
	}
	return true;
}

uint8_t level_get_tile(uint16_t offset) {
	if (level_check_tilemap_offset(offset)) {
		return g_res.leveldat[offset];
	}
	return 0;
}

/* Rooms are drawn for a 176-row view. A taller screen sees past what the room
 * holds — below its last row, and below the last drawn tile of a column inside
 * it — and those read as empty, which is the black band under the cave floor.
 *
 * For DRAWING only, a column continues downwards with whatever it ended with:
 * more cave under the cave, more ground under the ground. The lowest non-empty
 * tile of each column is found once per room and cached. Collision still reads
 * the room as it really is, so nothing about play changes.
 */
static void level_set_tile(uint16_t offset, uint8_t tile_num) {
	if (level_check_tilemap_offset(offset)) {
		g_res.leveldat[offset] = tile_num;
	}
}

/* [6BB9] in the original: "an animated tile may be on screen". The tile animation clock only
 * runs while it is set, so the frame the water or lava shows depends on exactly when it is
 * raised and dropped. Raised when a scroll brings in a row or column holding such a tile
 * (34A8, 352D) and when a tile on screen is replaced (65A3, 8C02); recomputed from the 20 by
 * 11 tiles on screen each time the clock ticks (368F). */
static uint8_t animated_tiles_flag;
static uint8_t tile_has_colour0[256];   /* [4DF4] != 0: the tile lets the background through */

static void level_animated_flag_scan(uint16_t offset, int count, int step) {
	for (int i = 0; i < count; ++i) {
		if (level_check_tilemap_offset(offset)) {
			animated_tiles_flag |= g_vars.animated_tile_flag_tbl[g_res.leveldat[offset]];
		}
		offset += step;
	}
}

/* 6544: a tile was replaced; if it is one of the 20 by 12 on screen it gets redrawn */
static void level_tile_replaced(uint16_t offset) {
	const uint8_t dx = (offset & 0xFF) - (uint8_t)g_vars.tilemap.x;
	const uint8_t dy = (offset >> 8) - (uint8_t)g_vars.tilemap.y;
	if (dx < 20 && dy < 12) {
		animated_tiles_flag = 1;
	}
}

static void load_level_data_init_animated_tiles() {
	for (int i = 0; i < 256; ++i) {
		if ((g_res.level.tile_attributes2[i] & 0x80) == 0) { /* not animated */
			g_vars.tile_tbl1[i] = i;
			g_vars.tile_tbl2[i] = i;
			g_vars.tile_tbl3[i] = i;
			g_vars.animated_tile_flag_tbl[i] = 0;
		} else {
			int j = i;
			g_vars.tile_tbl1[i] = j;
			g_vars.tile_tbl2[i + 2] = j;
			g_vars.tile_tbl3[i + 1] = j;
			++j;
			g_vars.tile_tbl1[i + 1] = j;
			g_vars.tile_tbl2[i] = j;
			g_vars.tile_tbl3[i + 2] = j;
			++j;
			g_vars.tile_tbl1[i + 2] = j;
			g_vars.tile_tbl2[i + 1] = j;
			g_vars.tile_tbl3[i] = j;

			g_vars.animated_tile_flag_tbl[i] = 1;
			g_vars.animated_tile_flag_tbl[i + 1] = 1;
			g_vars.animated_tile_flag_tbl[i + 2] = 1;

			i += 2;
		}
	}
	g_vars.level_animated_tiles_current_tbl = g_vars.tile_tbl1;
	animated_tiles_flag = 0;   /* 42F2: set if the level has any animated tile at all */
	for (int i = 0; i < 256; ++i) {
		animated_tiles_flag |= g_vars.animated_tile_flag_tbl[i];
	}
}

static void load_level_data_init_transparent_tiles() {
	const int tiles_offset = g_vars.tilemap.size + 512;
	const int tiles_count = (g_res.levellen - tiles_offset) / 128;
	int count = 1;
	for (int i = 0; i < tiles_count; ++i) {
		const uint8_t num = i;
		const uint8_t *tiledat = g_res.leveldat + tiles_offset + num * 128;
		uint8_t mask_opaque = 0xFF;
		uint8_t mask_transparent = 0;
		for (int j = 0; j < 128; ++j) {
			mask_opaque &= tiledat[j];
			mask_transparent |= tiledat[j];
		}
		/* the tiles are two pixels a byte by now; 4241 asks the card which pixels are colour 0 */
		bool colour0 = false;
		for (int j = 0; j < 128; ++j) {
			colour0 |= (tiledat[j] & 0xF0) == 0 || (tiledat[j] & 0x0F) == 0;
		}
		if (i < 256) {
			tile_has_colour0[i] = colour0;
		}
		if (mask_transparent == 0) {
		} else if (mask_opaque == 0xFF) {
			g_vars.tilemap.redraw_flag2 = 1;
		} else {
			++count;
			g_vars.tilemap.redraw_flag2 = 1;
		}
	}
}

static void load_level_data_fix_items_spr_num() {
	const int16_t offset = g_res.level.items_spr_num_offset;
	for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
		const uint16_t num = g_res.level.items_tbl[i].spr_num;
		if (num != 0xFFFF) {
			g_res.level.items_tbl[i].spr_num = num - offset + 53;
		}
	}
	for (int i = 0; i < MAX_LEVEL_PLATFORMS; ++i) {
		const uint16_t num = g_res.level.platforms_tbl[i].spr_num;
		if (num != 0xFFFF) {
			g_res.level.platforms_tbl[i].spr_num = num - offset + 53;
		}
	}
}

static void load_level_data_fix_monsters_spr_num() {
	if (g_res.level.items_spr_num_offset != 0xFFFF) {
		for (int i = 0; i < g_res.level.monsters_count; ++i) {
			uint16_t num = g_res.level.monsters_tbl[i].spr_num;
			if (num != 0xFFFF) {
				if (num >= g_res.level.monsters_spr_num_offset) {
					num -= g_res.level.monsters_spr_num_offset;
					num += g_res.spr_monsters_offset;
					g_res.level.monsters_tbl[i].spr_num = num;
				} else if (num >= g_res.level.items_spr_num_offset) {
					num -= g_res.level.items_spr_num_offset;
					num += 53;
					g_res.level.monsters_tbl[i].spr_num = num;
				}
			}
		}
	}
	g_res.level.items_spr_num_offset = 53;
	g_res.level.monsters_spr_num_offset = g_res.spr_monsters_offset;
}

static void load_level_data_init_secret_bonus_tiles() {
	int count = 0;
	for (int i = 0; i < MAX_LEVEL_BONUSES; ++i) {
		struct level_bonus_t *bonus = &g_res.level.bonuses_tbl[i];
		const uint16_t offset = bonus->pos;
		if (offset != 0xFFFF) {
			const uint8_t tile_num = level_get_tile(offset);
			level_set_tile(offset, bonus->tile_num0);
			bonus->tile_num1 = tile_num;
			++count;
		}
	}
	g_vars.level_complete_secrets_count = count;
}

static int compare_level_item_x_pos(const void *item1, const void *item2) {
	return ((const struct level_item_t *)item1)->x_pos < ((const struct level_item_t *)item2)->x_pos;
}

static void load_level_data_init_password_items() {
	struct level_item_t *items_ptr_tbl[MAX_LEVEL_ITEMS];
	int count = 0;
	for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
		struct level_item_t *item = &g_res.level.items_tbl[i];
		const uint16_t num = item->spr_num - 283;
		if (num > 15) { /* not 0-9A-F */
			continue;
		}
		items_ptr_tbl[count++] = item;
	}
	if (count == 0 || (count & 3) != 0) {
		return;
	}
	qsort(items_ptr_tbl, count, sizeof(struct level_item_t *), compare_level_item_x_pos);
	/* level password */
	const uint16_t r = random_get_number3(g_vars.level_num + (_expert ? 10 : 0));
	for (int j = 0; j < count; j += 4) {
		for (int i = 0; i < 4; ++i) {
			struct level_item_t *item = items_ptr_tbl[j + i];
			const int num = r >> ((3 - i) * 4);
			item->spr_num = 283 + (num & 15);
		}
	}
}

static void load_level_data_init_columns() {
	uint8_t *p = g_vars.columns_tiles_buf;
	for (int i = 0; i < MAX_LEVEL_COLUMNS; ++i) {
		struct level_column_t *column = &g_res.level.columns_tbl[i];
		if (column->tilemap_pos == 0xFFFF) {
			continue;
		}
		uint16_t offset = column->tilemap_pos - (column->y_target << 8);
		const int h = column->y_target + column->h;
		const int w = column->w;
		WRITE_LE_UINT16(p, offset); p += 2;
		*p++ = h;
		*p++ = w;
		for (int y = 0; y < h; ++y) {
			memcpy(p, g_res.leveldat + offset, w); p += w;
			offset += 0x100;
		}
		column->tiles_offset_buf = p - g_vars.columns_tiles_buf - w;
	}
	WRITE_LE_UINT16(p, 0xFFFF); p += 2;
	assert(p - g_vars.columns_tiles_buf <= sizeof(g_vars.columns_tiles_buf));
}

static void level_reset_columns_tiles() {
	const uint8_t *p = g_vars.columns_tiles_buf;
	while (1) {
		uint16_t offset = READ_LE_UINT16(p); p += 2;
		if (offset == 0xFFFF) {
			break;
		}
		const int h = *p++;
		const int w = *p++;
		for (int y = 0; y < h; ++y) {
			memcpy(g_res.leveldat + offset, p, w); p += w;
			offset += 0x100;
		}
	}
}

static void load_level_data(int num) {
	static const uint8_t num_tbl[] = { 0, 0, 0, 1, 1, 1, 2, 3, 3, 0, 4, 4, 4, 5, 0, 2 };
	char name[16];
	snprintf(name, sizeof(name), "BACK%d.SQZ", num_tbl[num]);
	uint8_t *data = load_file(name);
	if (data) {
		video_copy_img(data);
		free(data);
	}
	memset(&g_vars.objects_tbl[0], 0, sizeof(struct object_t) * OBJECTS_COUNT);
	const int level = (num < 9) ? ('1' + num) : ('A' + num - 9);
	snprintf(name, sizeof(name), "LEVEL%c.SQZ", level);
	free(g_res.leveldat);
	g_res.leveldat = load_file(name);
	g_res.levellen = g_uncompressed_size;
	const int offset = load_level_data_get_tilemap_size(num, g_res.leveldat, data);
	print_debug(DBG_GAME, "tilemap offset %d", offset);
	load_leveldat(g_res.leveldat + offset, 0);
	video_convert_tiles(g_res.leveldat + g_vars.tilemap.size + 512, offset - (g_vars.tilemap.size + 512));
	print_debug(DBG_GAME, "start_pos %d,%d", g_res.level.start_x_pos, g_res.level.start_y_pos);
	load_level_data_init_animated_tiles();
	load_level_data_init_transparent_tiles();
	g_vars.snow.pattern = (g_vars.level_num != 15) ? snow_pattern1_data : snow_pattern2_data;
	g_vars.snow.counter = 0;
	g_vars.tilemap_start_x_pos = g_res.level.start_x_pos;
	g_vars.tilemap_start_y_pos = g_res.level.start_y_pos;
	load_level_data_fix_items_spr_num();
	load_level_data_fix_monsters_spr_num();
	load_level_data_init_secret_bonus_tiles();
	load_level_data_init_password_items();
	g_res.restart = g_res.level;
	load_level_data_init_columns();
	int count = 0;
	for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
		struct level_item_t *item = &g_res.level.items_tbl[i];
		const uint16_t spr_num = item->spr_num;
		if (spr_num >= 110 && spr_num <= 219) {
			if (spr_num >= 128 || spr_num <= 117) {
				++count;
			}
		}
	}
	g_vars.level_complete_bonuses_count = count;
	if (g_vars.level_num < 10 && next_level_tbl[g_vars.level_num] != 0xFF) {
		g_vars.level_complete_bonuses_count *= 2;
		g_vars.level_complete_secrets_count *= 2;
	}
}

static void level_draw_tile(int tile_num, int x, int y) {
	const int num = READ_LE_UINT16(g_res.leveldat + g_vars.tilemap.size + tile_num * 2);
	const uint8_t *tiledat;
	if (num < 0x100) {
		tiledat = g_res.leveldat + g_vars.tilemap.size + 512 + num * 128;
	} else {
		tiledat = g_res.uniondat + (num - 256) * 128;
	}
	video_draw_tile(tiledat, x * 16 - g_vars.tilemap.scroll_dx, y * 16 - g_vars.tilemap.scroll_dy);
}

static void level_update_animated_tiles();
static void level_draw_tilemap();

static void level_update_tilemap() {
	level_update_animated_tiles();
	level_draw_tilemap();
}

/* 3649 */
static void level_update_animated_tiles() {
	if (animated_tiles_flag == 0) {
		return;
	}
	const uint8_t mask = (g_vars.snow.value >= 20) ? 1 : 3;
	++g_vars.level_animated_tiles_counter;
	if ((g_vars.level_animated_tiles_counter & mask) == 0) {
		animated_tiles_flag = 0;
		for (int y = 0; y < 11; ++y) {
			level_animated_flag_scan(((g_vars.tilemap.y + y) << 8) | g_vars.tilemap.x, 20, 1);
		}
		if (g_vars.level_animated_tiles_current_tbl == g_vars.tile_tbl1) {
			g_vars.level_animated_tiles_current_tbl = g_vars.tile_tbl2;
		} else if (g_vars.level_animated_tiles_current_tbl == g_vars.tile_tbl2) {
			g_vars.level_animated_tiles_current_tbl = g_vars.tile_tbl3;
		} else if (g_vars.level_animated_tiles_current_tbl == g_vars.tile_tbl3) {
			g_vars.level_animated_tiles_current_tbl = g_vars.tile_tbl1;
		}
	}
}

/* 3582 */
static void level_draw_tilemap() {
	video_copy_background();
	g_vars.tile_attr2_flags = 0;
	uint16_t offset = (g_vars.tilemap.y << 8) | g_vars.tilemap.x;
	int tilemap_w = ((TILEMAP_SCREEN_W + 15) / 16) + 1;
	/* One row beyond the screen covers the scroll offset, but only if the
	 * division rounds up: a playfield that is not a whole number of tiles high
	 * otherwise leaves a strip at the bottom undrawn while scrolling. */
	int tilemap_h = ((TILEMAP_SCREEN_H + 15) / 16) + 1;
	if (g_vars.level_num == 9) { /* minotaur boss expects original screen resolution */
		offset = 0;
		tilemap_w = 320 / 16;
		tilemap_h = (200 - PANEL_H) / 16;
	}
	for (int y = 0; y < tilemap_h; ++y) {
		for (int x = 0; x < tilemap_w; ++x) {
			const uint8_t tile_num = level_get_tile(offset + (y << 8) + x);
			g_vars.tile_attr2_flags |= g_res.level.tile_attributes2[tile_num];
			const uint8_t num = g_vars.level_animated_tiles_current_tbl[tile_num];
			level_draw_tile(num, x, y);
		}
	}
}

static bool level_adjust_hscroll_left() {
	if (g_vars.tilemap.x == 0) {
		return true;
	}
	--g_vars.tilemap.x;
	level_animated_flag_scan((g_vars.tilemap.y << 8) | g_vars.tilemap.x, 12, 0x100);   /* the column that comes in (3456) */
	return false;
}

static uint16_t tilemap_end_xpos() {
	int x;
	if ((g_vars.objects_tbl[1].x_pos >> 4) > g_res.level.tilemap_w + 20) {
		x = 256; /* gate */
	} else {
		x = g_res.level.tilemap_w + 20;
	}
	return x - (TILEMAP_SCREEN_W / 16);
}

static bool level_adjust_hscroll_right() {
	if (g_vars.tilemap.x >= tilemap_end_xpos()) {
		return true;
	}
	++g_vars.tilemap.x;
	level_animated_flag_scan(((g_vars.tilemap.y << 8) | g_vars.tilemap.x) + 19, 12, 0x100);
	return false;
}

static void level_adjust_x_scroll() {
	if (!g_options.dos_scrolling && g_vars.tilemap_noscroll_flag == 0) {
		const int x1 = TILEMAP_SCROLL_W * 2;
		const int x2 = TILEMAP_SCREEN_W - TILEMAP_SCROLL_W * 2;
		int tilemap_xpos = (g_vars.tilemap.x << 4) + g_vars.tilemap.scroll_dx;
		const int player_xpos = g_vars.objects_tbl[1].x_pos - tilemap_xpos;
		if (player_xpos > x2) {
			tilemap_xpos += (player_xpos - x2);
			const int tilemap_xend = tilemap_end_xpos() << 4;
			if (tilemap_xpos > tilemap_xend) {
				tilemap_xpos = tilemap_xend;
			}
		} else if (player_xpos < x1) {
			tilemap_xpos += (player_xpos - x1);
			if (tilemap_xpos < 0) {
				tilemap_xpos = 0;
			}
		}
		g_vars.tilemap.x = (tilemap_xpos >> 4);
		g_vars.tilemap.scroll_dx = (tilemap_xpos & 15);
		g_vars.tilemap.scroll_dx &= ~1;
		g_vars.level_xscroll_center_flag = 0;
		return;
	}

	const int x_pos = (g_vars.objects_tbl[1].x_pos >> 4) - g_vars.tilemap.x;
	if (x_pos >= (TILEMAP_SCREEN_W / 16) || g_vars.level_force_x_scroll_flag != 0 || g_vars.objects_tbl[1].x_velocity != 0) {
		if (g_vars.level_xscroll_center_flag != 0) {
			if (g_vars.level_xscroll_center_flag != 1) {
				if (x_pos < 15) {
					if (!level_adjust_hscroll_left()) {
						return;
					}
				}
			} else {
				if (x_pos > 5) {
					if (!level_adjust_hscroll_right()) {
						return;
					}
				}
			}
			g_vars.level_xscroll_center_flag = 0;
		} else {
			if (g_vars.objects_tbl[1].x_velocity != 0) {
				if (g_vars.objects_tbl[1].x_velocity < 0) {
					if (x_pos <= 4) {
						g_vars.level_xscroll_center_flag = 2;
					}
				} else {
					if (x_pos >= 16) {
						g_vars.level_xscroll_center_flag = 1;
					}
				}
			} else {
				if (x_pos < 10) {
					if (x_pos <= 4) {
						g_vars.level_xscroll_center_flag = 2;
					}
				} else {
					if (x_pos >= 16) {
						g_vars.level_xscroll_center_flag = 1;
					}
				}
			}
		}
	} else {
		g_vars.level_xscroll_center_flag = 0;
	}
}

/* The step of the vertical scroll comes from a 132-entry table indexed by how far the player
 * is from where the camera wants him. The original does not check the index: further away
 * than the table is long, or on the wrong side of the target, it reads whatever the data
 * segment holds around the table (78C2), and the camera moves by that. Upstream left the
 * camera where it was. These are the bytes from 7500 to 7CFF; entry 0 of the table is at
 * VSCROLL_TABLE_BASE. */
#define VSCROLL_TABLE_BASE (0x78C2 - 0x7500)
static const uint8_t vscroll_memory[] = {
	0x18,0x17,0x20,0x17,0x18,0x18,0x20,0x18,0x20,0x18,0x20,0x17,0x20,0x1B,0x20,0x1B,
	0x20,0x18,0x18,0x18,0x20,0x14,0x30,0x1C,0x40,0x1C,0x30,0x1F,0x30,0x26,0x28,0x22,
	0x20,0x1A,0x30,0x17,0x00,0x00,0x14,0x00,0x10,0x00,0x0C,0x00,0x10,0xFE,0x10,0x00,
	0x10,0x00,0x0F,0x00,0x10,0x00,0x0F,0x00,0x0F,0x00,0x0C,0x00,0x10,0x00,0x14,0x00,
	0x18,0x00,0x10,0x00,0x10,0x00,0x0C,0x00,0x14,0x00,0x14,0x00,0x14,0x00,0x10,0x00,
	0x0C,0x00,0x10,0x00,0x0C,0x00,0x0C,0x00,0x14,0x00,0x10,0x00,0x10,0x00,0x10,0x00,
	0x14,0x00,0x14,0x00,0x14,0x00,0x14,0x00,0x18,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,
	0x10,0x00,0x0C,0x00,0x0E,0x00,0x09,0x00,0x0E,0x00,0x0F,0xFE,0x09,0x00,0x0A,0x00,
	0x0C,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,0x10,0x00,
	0x04,0x00,0x04,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x11,0x09,0x0E,0x06,
	0x07,0x0F,0x08,0x00,0x08,0x00,0x08,0xFD,0x08,0x00,0x0B,0x00,0x0C,0x00,0x0C,0x00,
	0x0C,0x00,0x0C,0x00,0x0C,0x00,0x0B,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,
	0x0C,0x00,0x14,0x00,0x17,0x00,0x16,0x00,0x17,0x00,0x1B,0x00,0x0E,0x0E,0x07,0x00,
	0x07,0x00,0x07,0x00,0x07,0x00,0x07,0x00,0x06,0x00,0x0F,0x00,0x0B,0x00,0x0B,0x00,
	0x0B,0x00,0x06,0x00,0x0B,0x00,0x0B,0x00,0x0B,0x00,0x0B,0x00,0x0B,0x00,0x0B,0x00,
	0x0B,0x00,0x19,0x00,0x16,0x00,0x16,0x00,0x13,0x00,0x10,0x00,0x13,0x00,0x11,0x00,
	0x14,0x00,0x18,0x00,0x18,0x00,0x18,0x00,0x0C,0x00,0x0C,0x00,0x09,0x00,0x09,0x00,
	0x0F,0x00,0x0C,0x00,0x0C,0x03,0x0C,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,
	0x0C,0x00,0x0C,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x0C,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,
	0x0C,0x00,0x0C,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x04,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x10,0x00,0x0C,0x00,0x0C,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x04,0x00,
	0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x0C,0x00,0x10,0x00,0x10,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,
	0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,
	0x0C,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x10,0x00,0x14,0x00,
	0x14,0x00,0x14,0x00,0x10,0x00,0x10,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x10,0x00,
	0x10,0x00,0x0C,0x00,0x14,0x00,0x18,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x04,0x00,
	0x08,0x00,0x04,0x00,0x04,0x00,0x04,0x00,0x08,0x00,0x18,0x00,0x1C,0x00,0x18,0x00,
	0x10,0x00,0x22,0x00,0x13,0x00,0x0D,0x01,0x19,0x00,0x1C,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x10,0x00,0x04,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x20,0x00,0x10,0x00,0x04,0x00,0x18,0x00,0x07,0x01,
	0x04,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,0x18,0x00,
	0x10,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x08,0x00,
	0x08,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x10,0x00,0x11,0x00,0x0C,0x00,
	0x0C,0xFF,0x10,0x00,0x14,0x00,0x14,0x03,0x0C,0x00,0x0F,0x00,0x0C,0x00,0x08,0x00,
	0x08,0x00,0x04,0x00,0x08,0x00,0x08,0x00,0x0C,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,
	0x14,0x00,0x10,0x00,0x10,0x00,0x14,0x00,0x14,0x00,0x14,0x00,0x0C,0x00,0x0F,0x00,
	0x0D,0x00,0x10,0x00,0x02,0x00,0x01,0x00,0xFF,0x00,0xFF,0x00,0x10,0x00,0x10,0xFE,
	0x0C,0x00,0x04,0x00,0x0C,0x00,0x10,0x00,0x10,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,
	0x10,0x00,0x0C,0x00,0x14,0x00,0x10,0x00,0x10,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,
	0x0C,0x00,0x18,0x00,0x18,0x00,0x18,0x00,0x18,0x00,0x10,0x00,0x10,0x00,0x14,0x00,
	0x18,0x00,0x1B,0x01,0x20,0x00,0x1E,0x00,0x20,0x00,0x21,0x00,0x18,0x00,0x18,0x00,
	0x15,0x00,0x18,0x00,0x20,0x00,0x1C,0x00,0x14,0x00,0x20,0x00,0x20,0x00,0x1C,0x00,
	0x10,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x18,0x00,0x18,0x00,0x1C,0x00,0x14,0x00,
	0x14,0x00,0x1C,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x1C,0x00,0x20,0x00,0x20,0xEC,
	0x28,0xFB,0x20,0xF8,0x14,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x18,0x00,0x28,0x00,
	0x14,0x00,0x14,0x00,0x14,0x00,0x1C,0xFD,0x1C,0xFF,0x1C,0xFE,0x14,0x00,0x14,0x00,
	0x10,0x00,0x34,0x00,0x08,0x00,0x0C,0x00,0x0C,0x00,0x0C,0x00,0x10,0x00,0x0C,0x00,
	0x10,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x0C,0x00,0x10,0x00,
	0x19,0x00,0x20,0x01,0x18,0x02,0x18,0x00,0x14,0x00,0x10,0x00,0x17,0x00,0x00,0x00,
	0xC2,0x78,0x01,0x01,0x01,0x01,0x01,0x01,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,
	0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x03,0x03,0x03,0x03,0x03,0x03,
	0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,0x03,
	0x03,0x03,0x03,0x03,0x03,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x05,0x05,0x05,0x05,0x05,0x05,0x05,0x05,0x05,0x06,0x06,0x06,0x06,0x06,
	0x06,0x06,0x07,0x07,0x07,0x07,0x07,0x07,0x08,0x08,0x08,0x09,0x09,0x09,0x0A,0x0A,
	0x0B,0x0B,0x0C,0x0D,0x0E,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,
	0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,
	0x10,0x10,0x10,0x10,0x10,0x10,0x01,0x01,0x01,0x01,0x02,0x02,0x02,0x02,0x03,0x03,
	0x04,0x04,0x05,0x06,0x07,0x08,0x09,0x09,0x09,0x09,0x0A,0x0A,0x0A,0x0A,0x0A,0x0A,
	0x0A,0x0B,0x0B,0x0B,0x0B,0x0B,0x0B,0x0B,0x0B,0x0B,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,
	0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,
	0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0D,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,
	0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,0x0E,
	0x0F,0x0F,0x0F,0x0F,0x0F,0x0F,0x0F,0x0F,0x0F,0x0F,0x10,0x10,0x10,0x10,0x10,0x10,
	0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,
	0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0xBF,0xFF,0xCD,0xFF,0xDD,0xFF,
	0xEC,0xFF,0xF6,0xFF,0xFB,0xFF,0xFE,0xFF,0xFF,0xFF,0x00,0x00,0x10,0x00,0x60,0x00,
	0x80,0x00,0xB0,0x00,0x00,0x01,0x00,0x02,0x79,0x62,0x7E,0x62,0x22,0x00,0x3A,0x00,
	0x0B,0x00,0x10,0x00,0x23,0x00,0x3B,0x00,0x07,0x00,0x19,0x00,0x24,0x00,0x3C,0x00,
	0xE9,0xFF,0x02,0x00,0x25,0x00,0x3D,0x00,0x0B,0x00,0x03,0x00,0x26,0x00,0x3E,0x00,
	0x08,0x00,0x15,0x00,0x0E,0x00,0x3F,0x00,0xEE,0xFF,0x1B,0x00,0x0F,0x00,0x40,0x00,
	0x08,0x00,0x12,0x00,0x10,0x00,0x41,0x00,0xF7,0xFF,0xF6,0xFF,0xAA,0x55,0x22,0x00,
	0xEB,0x00,0x0F,0x00,0x1F,0x00,0x23,0x00,0xEC,0x00,0xFA,0xFF,0x0F,0x00,0x24,0x00,
	0xF0,0x00,0xE6,0xFF,0xF6,0xFF,0x25,0x00,0xEE,0x00,0x14,0x00,0x00,0x00,0x26,0x00,
	0xEC,0x00,0xFA,0xFF,0x0F,0x00,0x0E,0x00,0xEF,0x00,0xE7,0xFF,0x14,0x00,0x0F,0x00,
	0xEB,0x00,0x0E,0x00,0x1F,0x00,0x10,0x00,0xED,0x00,0xEE,0xFF,0xEB,0xFF,0xAA,0x55,
	0x22,0x00,0x43,0x00,0x08,0x00,0x27,0x00,0x23,0x00,0x43,0x00,0x02,0x00,0x1E,0x00,
	0x24,0x00,0x44,0x00,0xF4,0xFF,0x0D,0x00,0x25,0x00,0x44,0x00,0x02,0x00,0x1E,0x00,
	0x0E,0x00,0x44,0x00,0x00,0x00,0x20,0x00,0x0F,0x00,0x43,0x00,0x08,0x00,0x25,0x00,
	0x10,0x00,0x44,0x00,0xFA,0xFF,0x03,0x00,0xAA,0x55,0xD0,0x00,0xC0,0xFF,0x43,0x00,
	0x44,0x00,0x45,0x00,0x5B,0x00,0xF8,0xFF,0x22,0x00,0x12,0x01,0x08,0x00,0x13,0x00,
	0x23,0x00,0x13,0x01,0x02,0x00,0x0A,0x00,0x24,0x00,0x14,0x01,0xF4,0xFF,0xFD,0xFF,
	0x25,0x00,0x15,0x01,0x02,0x00,0x0A,0x00,0x0E,0x00,0x14,0x01,0x00,0x00,0x0C,0x00,
	0x0F,0x00,0x12,0x01,0x08,0x00,0x11,0x00,0x10,0x00,0x12,0x01,0xFA,0xFF,0xEF,0xFF,
	0xAA,0x55,0xD0,0x00,0xE0,0xFF,0x12,0x01,0x13,0x01,0x14,0x01,0x15,0x01,0xF8,0xFF,
	0xEC,0x79,0x02,0x19,0x00,0x2E,0x7A,0x06,0x1E,0x00,0x70,0x7A,0x06,0x14,0x01,0xB8,
	0x7A,0x0C,0x1E,0x03,0x00,0x19,0x03,0x7C,0x00,0x7B,0x00,0x7A,0x00,0x79,0x00,0x7D,
	0x00,0x7E,0x00,0x7F,0x00,0x27,0x00,0x77,0x00,0xFE,0xEF,0x28,0x00,0x77,0x00,0x00,
	0xF0,0x29,0x00,0x77,0x00,0x00,0xEF,0x2A,0x00,0x77,0x00,0x01,0xF0,0x2B,0x00,0x77,
	0x00,0x00,0xF1,0x2C,0x00,0x77,0x00,0xFE,0xF1,0x2D,0x00,0x77,0x00,0x01,0xF2,0x2E,
	0x00,0x77,0x00,0xFF,0xF5,0x2F,0x00,0x77,0x00,0x02,0xF0,0x30,0x00,0x79,0x00,0xFA,
	0xE7,0x31,0x00,0x79,0x00,0xF7,0xE1,0x32,0x00,0x79,0x00,0xF5,0xDF,0x33,0x00,0x79,
	0x00,0xF3,0xE1,0x34,0x00,0x79,0x00,0xF3,0xE1,0x00,0x00,0x00,0x03,0x05,0x07,0x02,
	0x06,0x00,0x00,0x01,0x03,0x04,0x07,0x02,0x06,0x01,0x00,0x01,0x03,0x04,0x07,0x02,
	0x06,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x09,0x00,0xFE,0xFF,0x2F,
	0x00,0xFE,0xFF,0x00,0x00,0x00,0x00,0x01,0x00,0x01,0x00,0x02,0x00,0x02,0x00,0x03,
	0x00,0x03,0x00,0x04,0x00,0x04,0x00,0x05,0x00,0x05,0x00,0xE8,0xFF,0x27,0x00,0x27,
	0x00,0x28,0x00,0x28,0x00,0x29,0x00,0x29,0x00,0x2A,0x00,0x2A,0x00,0x2B,0x00,0x2B,
	0x00,0x2C,0x00,0x2C,0x00,0xE8,0xFF,0x0B,0x00,0x0B,0x00,0x0B,0x00,0x0B,0x00,0x0C,
	0x00,0xFE,0xFF,0x22,0x00,0x22,0x00,0x23,0x00,0x23,0x00,0x24,0x00,0x24,0x00,0x24,
	0x40,0xF2,0xFF,0x15,0x00,0x15,0x00,0x15,0x00,0x15,0x00,0x16,0x00,0x16,0x00,0x16,
	0x00,0x16,0x00,0x17,0x00,0x17,0x00,0x17,0x00,0x17,0x00,0x18,0x00,0x18,0x00,0x18,
	0x00,0x18,0x00,0x13,0x00,0x13,0x00,0x13,0x00,0x13,0x00,0x14,0x00,0x14,0x00,0x14,
	0x00,0x14,0x00,0xD0,0xFF,0x12,0x00,0x12,0x00,0x12,0x00,0x12,0x00,0x12,0x00,0x11,
	0x00,0x11,0x00,0x11,0x00,0x11,0x00,0x11,0x00,0xEC,0xFF,0x25,0x00,0x25,0x00,0x25,
	0x00,0x26,0x00,0x26,0x00,0x26,0x00,0x0E,0x00,0x0E,0x00,0x0E,0x40,0xEE,0xFF,0x0F,
	0x00,0x0F,0x00,0x0F,0x00,0x23,0x00,0x23,0x00,0x23,0x00,0x10,0x00,0x10,0x00,0x10,
	0x40,0xEE,0xFF,0x21,0x00,0xFE,0xFF,0x19,0x00,0x19,0x00,0x1A,0x00,0x1A,0x00,0x1B,
	0x00,0x1B,0x00,0x1C,0x00,0x1C,0x00,0xF8,0xFF,0x06,0x00,0x06,0x00,0x06,0x00,0x07,
	0x00,0x07,0x00,0x07,0x00,0x06,0x00,0x06,0x00,0x06,0x00,0x06,0x00,0x07,0x00,0x07,
	0x00,0x07,0x00,0x07,0x00,0x06,0x00,0x06,0x00,0x06,0x00,0x06,0x00,0x06,0x00,0x07,
	0x00,0x07,0x00,0x07,0x00,0x07,0x00,0x07,0x00,0xEC,0xFF,0x09,0x00,0x09,0x00,0x09,
	0x00,0x09,0x00,0x0A,0x00,0x0A,0x00,0x0A,0x00,0x0A,0x00,0x09,0x00,0x09,0x00,0x09,
	0x00,0x09,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0x08,0x00,0xE0,0xFF,0x1D,0x00,0x1D,
	0x00,0x1D,0x00,0x1F,0x00,0x1F,0x00,0x1F,0x00,0xF4,0xFF,0x9B,0x7B,0xA3,0x7B,0xD7,
	0x7B,0xE3,0x7B,0xF3,0x7B,0x25,0x7C,0x3B,0x7C,0x4F,0x7C,0x63,0x7C,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x79,0x7C,0xAB,0x7C,0x67,
};

static bool vscroll_step(int index, int *dl) {
	index += VSCROLL_TABLE_BASE;
	if (index < 0 || index >= (int)sizeof(vscroll_memory)) {
		print_debug(DBG_GAME, "Invalid scroll delta %d", index - VSCROLL_TABLE_BASE);
		return false;
	}
	*dl = vscroll_memory[index];
	return true;
}

static bool level_adjust_vscroll_down(int dl) {
	const int end_y = g_vars.tilemap.h - (TILEMAP_SCREEN_H / 16);
	if (g_vars.tilemap.y >= end_y) {
		return false;
	}
	++g_vars.tilemap.redraw_flag1;
	g_vars.tilemap.scroll_dy += dl;
	if ((uint8_t)g_vars.tilemap.scroll_dy < 16) {   /* 33AD compares it as an unsigned byte */
		return true;
	}
	g_vars.tilemap.scroll_dy -= 16;
	++g_vars.tilemap.y;
	if (g_vars.tilemap.y >= end_y) {
		g_vars.tilemap.scroll_dy = 0;
	}
	level_animated_flag_scan(((g_vars.tilemap.y + 11) << 8) | g_vars.tilemap.x, 20, 1);   /* the row that comes in (33E6) */
	return true;
}

static bool level_adjust_vscroll_up(int dl) {
	if (g_vars.tilemap.y == 0) {
		return false;
	}
	++g_vars.tilemap.redraw_flag1;
	g_vars.tilemap.scroll_dy -= dl;
	if (g_vars.tilemap.scroll_dy >= 0) {
		return true;
	}
	g_vars.tilemap.scroll_dy += 16;
	--g_vars.tilemap.y;
	level_animated_flag_scan((g_vars.tilemap.y << 8) | g_vars.tilemap.x, 20, 1);
	return true;
}

static void level_adjust_y_scroll() {
	if (!g_vars.tilemap_adjust_player_pos_flag && (g_res.level.scrolling_mask & 4) != 0) {
		level_adjust_vscroll_down(1);
		return;
	}
	if (g_vars.objects_tbl[1].data.p.y_velocity == 0) {
		g_vars.level_yscroll_center_flag = 0;
	}
	const int player_yorigin_diff = (g_vars.objects_tbl[1].y_pos >> 4) - g_vars.tilemap.y;
	if (g_vars.objects_tbl[1].data.p.y_velocity != 0) {
		if (player_yorigin_diff >= 9) {
			g_vars.tilemap_yscroll_diff = 3;
			++g_vars.level_yscroll_center_flag;
		} else if (player_yorigin_diff <= 2) {
			g_vars.tilemap_yscroll_diff = 8;
			++g_vars.level_yscroll_center_flag;
		}
	} else {
		if ((g_res.level.scrolling_mask & 1) == 0) {
			if (player_yorigin_diff >= 10) {
				g_vars.tilemap_yscroll_diff = 9;
				++g_vars.level_yscroll_center_flag;
			} else if (player_yorigin_diff <= 3) {
				g_vars.tilemap_yscroll_diff = 8;
				++g_vars.level_yscroll_center_flag;
			}
		} else {
			if (player_yorigin_diff >= 8) {
				g_vars.tilemap_yscroll_diff = 7;
				++g_vars.level_yscroll_center_flag;
			} else if (player_yorigin_diff <= 5) {
				g_vars.tilemap_yscroll_diff = 6;
				++g_vars.level_yscroll_center_flag;
			}
		}
	}
	if (g_vars.level_yscroll_center_flag == 0) {
		return;
	}
	const int bottom = (g_res.level.scrolling_top + (TILEMAP_SCREEN_H / 16)) << 4;
	if (g_vars.objects_tbl[1].y_pos > bottom || g_res.level.scrolling_top >= g_vars.tilemap.y - 1) {
		if (g_vars.level_yscroll_center_flag == 0) {
			return;
		}
		if (g_vars.tilemap_yscroll_diff == player_yorigin_diff) {
			g_vars.level_yscroll_center_flag = 0;
			return;
		}
		if (g_vars.tilemap_yscroll_diff < player_yorigin_diff) {
			if (g_vars.objects_tbl[1].y_pos <= bottom && g_vars.tilemap.y > g_res.level.scrolling_top) {
				g_vars.level_yscroll_center_flag = 0;
				return;
			}
			int dl = 16;
			if (!g_vars.tilemap_adjust_player_pos_flag) {
				const int dy = g_vars.objects_tbl[1].y_pos - (uint8_t)g_vars.tilemap.scroll_dy;   /* 574B */
				const int index = (int16_t)(dy - ((g_vars.tilemap.y + g_vars.tilemap_yscroll_diff) << 4));
				if (!vscroll_step(index, &dl)) {
					return;
				}
			}
			if (!level_adjust_vscroll_down(dl)) {
				g_vars.level_yscroll_center_flag = 0;
			}
			return;
		}
	}
	int dl = 16;
	if (!g_vars.tilemap_adjust_player_pos_flag) {
		const int dy = g_vars.objects_tbl[1].y_pos - (uint8_t)g_vars.tilemap.scroll_dy;
		const int index = (int16_t)(((g_vars.tilemap.y + g_vars.tilemap_yscroll_diff) << 4) - dy);
		if (!vscroll_step(index, &dl)) {
			return;
		}
	}
	if (!level_adjust_vscroll_up(dl)) {
		g_vars.level_yscroll_center_flag = 0;
	}
}

static void level_update_scrolling() {
	if (g_vars.tilemap_noscroll_flag != 0) {
		return;
	}
	if ((g_res.level.scrolling_mask & 2) == 0) {
		level_adjust_x_scroll();
	}
	level_adjust_y_scroll();
}

static void level_init_tilemap() {
	video_transition_close();
	g_vars.tilemap.x = 0;
	g_vars.tilemap.y = 0;
	g_vars.tilemap.scroll_dx = 0;
	g_vars.tilemap.scroll_dy = 0;
	g_vars.level_animated_tiles_current_tbl = g_vars.tile_tbl1;
	do {
		g_vars.tilemap_adjust_player_pos_flag = true;
		level_update_scrolling();
		g_vars.tilemap_adjust_player_pos_flag = false;
	} while ((g_vars.level_yscroll_center_flag | g_vars.level_xscroll_center_flag) != 0);
	print_debug(DBG_GAME, "init_tilemap x_pos %d y_pos %d scrolling 0x%x", g_vars.tilemap.x, g_vars.tilemap.y, g_res.level.scrolling_mask);
	if ((g_res.level.scrolling_mask & 2) == 0) {
		const int x = (g_vars.objects_tbl[1].x_pos >> 4) - g_vars.tilemap.x;
		if (x >= 12) {
			for (int i = 0; i < 10; ++i) {
				level_adjust_hscroll_right();
			}
		}
	}
	g_vars.tilemap.redraw_flag2 = 1;
	g_vars.tilemap.prev_x = _undefined;
	g_vars.tilemap.prev_y = _undefined;
	video_transition_open();
}

void level_player_die() {
	/* 65BA: dying twice before the restart costs one life, and with none left the game ends
	 * without a restart being scheduled */
	if (g_vars.restart_level_flag != 0) {
		return;
	}
	if (g_vars.player_lifes != 0) {
		if ((g_options.cheats & CHEATS_UNLIMITED_LIFES) == 0) {
			--g_vars.player_lifes;
			g_vars.player_energy = 0;
		}
		g_vars.restart_level_flag = 2;
	} else {
		g_vars.player_death_flag = 1;
	}
}

static void level_player_reset() {
	if (g_vars.player_nojump_counter > 0) {
		--g_vars.player_nojump_counter;
	}
	g_vars.player_anim2_counter = 0;
	g_vars.player_tile_flags = 2;
	g_vars.player_prev_y_pos = g_vars.objects_tbl[1].y_pos;
}

static void level_init_object_hit_from_player_pos() {
	struct object_t *obj = g_vars.current_hit_object;
	obj->x_pos = g_vars.objects_tbl[1].x_pos;
	obj->y_pos = g_vars.objects_tbl[1].y_pos;
	obj->spr_num = 53;
	--obj;
	if (obj < &g_vars.objects_tbl[6]) {
		obj = &g_vars.objects_tbl[10];
	}
	g_vars.current_hit_object = obj;
}

static void level_init_object_hit_from_xy_pos(int16_t x_pos, int16_t y_pos) {
	struct object_t *obj = g_vars.current_hit_object;
	obj->x_pos = x_pos;
	obj->y_pos = y_pos;
	obj->spr_num = 53;
	--obj;
	if (obj < &g_vars.objects_tbl[6]) {
		obj = &g_vars.objects_tbl[10];
	}
	g_vars.current_hit_object = obj;
}

static void level_update_tile_type_2(bool tile_flag) {
	if (g_vars.level_num == 14) {
		g_vars.player_death_flag = 0xFF;
		return;
	}
	if (tile_flag && (g_options.cheats & CHEATS_NO_HIT) != 0) {
		return;
	}
	level_player_die();
}

static int level_get_tile_player_offset(uint8_t attr) {
	if ((attr & 0x30) == 0) {
		return attr;
	}
	int x = (g_vars.objects_tbl[1].x_pos & 15) / 3;
	if (attr & 0x10) {
		x = (attr & 15) + x;
	} else {
		x = (attr & 15) - x;
	}
	return x;
}

static void level_update_tile_attr1_helper(uint16_t offset) {
	g_vars.objects_tbl[1].x_friction = 0;
	if (g_vars.objects_tbl[1].data.p.y_velocity < 0) {
		g_vars.player_tile_flags |= 1;
		return;
	}
	g_vars.player_gravity_flag = 0;
	g_vars.objects_tbl[1].y_pos &= ~15;
	uint8_t al = level_get_tile(offset);
	al = g_res.level.tile_attributes3[al];
	if (al != 0) {
		int dy = level_get_tile_player_offset(al);
		int bx = g_vars.objects_tbl[1].data.p.y_velocity >> 4;
		if (bx > 0 && dy >= bx) {
			dy = bx;
		}
		g_vars.objects_tbl[1].y_pos += dy;
	} else {
		al = level_get_tile(offset - 0x100);
		al = g_res.level.tile_attributes3[al];
		if (al != 0) {
			int ax = level_get_tile_player_offset(al);
			if (ax < 16) {
				ax -= 16;
				g_vars.objects_tbl[1].y_pos += ax;
			}
		}
	}
	if (g_vars.player_jumping_counter > 4) {
		level_init_object_hit_from_player_pos();
		const int dy = g_vars.objects_tbl[1].y_pos - g_vars.player_prev_y_pos;
		if (dy >= 32 && g_vars.objects_tbl[1].data.p.y_velocity >= 80) {
			g_vars.player_prev_y_pos = g_vars.objects_tbl[1].y_pos;
			if (g_vars.player_jumping_counter >= 20 && g_vars.objects_tbl[1].data.p.y_velocity > 160) {
				g_vars.shake_screen_counter = 8;
			}
			if (g_vars.player_jumping_counter > 10) {
				if ((g_res.level.scrolling_mask & 1) == 0) {
					g_vars.objects_tbl[1].data.p.y_velocity = -32;
				}
				g_vars.objects_tbl[1].spr_num = (g_vars.objects_tbl[1].spr_num & 0xE000) | 12;
				g_vars.player_jumping_counter = 0;
				return;
			}
		}
	}
	g_vars.objects_tbl[1].data.p.y_velocity = 0;
	level_player_reset();
}

static void level_update_tile_attr1_type_1(uint16_t offset) {
	level_update_tile_attr1_helper(offset);
}

static void level_update_tile_attr1_type_2(uint16_t offset) {
	level_update_tile_attr1_helper(offset);
	g_vars.objects_tbl[1].x_friction = 1;
}

static void level_update_tile_attr1_type_3(uint16_t offset) {
	level_update_tile_attr1_helper(offset);
	g_vars.objects_tbl[1].x_friction = 2;
}

static void level_update_tile_attr1_type_4(uint16_t offset) {
	level_update_tile_attr1_helper(offset);
	g_vars.objects_tbl[1].x_friction = 3;
}

static void level_update_tile_attr1_type_5(uint16_t offset) {
	g_vars.objects_tbl[1].x_friction = 0;
	if (g_vars.player_action_counter == 0) {
		level_update_tile_attr1_helper(offset);
	} else {
		g_vars.player_tile_flags |= 1;
	}
}

static void level_update_tile_attr1_type_0(uint16_t offset) {
	if (g_vars.objects_tbl[1].data.p.y_velocity == 0) {
		uint8_t al = level_get_tile(offset + 0x100);
		al = g_res.level.tile_attributes3[al];
		if (al != 0 && level_get_tile_player_offset(al) < 16) {
			offset += 0x100;
			g_vars.objects_tbl[1].y_pos += 16;
			level_update_tile_attr1_type_1(offset);
			return;
		}
	}
	g_vars.player_tile_flags |= 1;
}

static void level_update_tile_attr2_type1() {
	if (g_vars.objects_tbl[1].data.p.y_velocity != 0) {
		g_vars.objects_tbl[1].data.p.y_velocity = 0;
		g_vars.objects_tbl[1].y_pos &= ~15;
		g_vars.objects_tbl[1].y_pos += 16;
		return;
	}
	const uint8_t spr_num = g_vars.objects_tbl[1].spr_num;
	if (spr_num == 10 || spr_num == 21) {
		return;
	}
	static int16_t data[6];
	const uint8_t bh = (data[1] >> 4) & 255;
	const uint8_t bl = (data[0] >> 4) & 255;
	uint16_t offset = (bh << 8) | bl;
	uint8_t tile_num = level_get_tile(offset);
	if (g_res.level.tile_attributes0[tile_num] & 1) {
		int dx = 16;
		tile_num = level_get_tile(offset - 1);
		if ((g_res.level.tile_attributes0[tile_num] & 1) == 0) {
			dx = -dx;
		}
		data[0] += dx;
	}
}

static void level_update_player_jump();

/* The original keeps the player's height in DH while it walks the tiles up his body, and the
 * nudge at the end of the routine below (5C54) reuses DX for its direction without saving
 * it. After a nudge to the left the "height" is 255 and fifteen rows above the head are
 * tested for deadly tiles; after one to the right it is 0 and none are. Ceiling icicles kill
 * from far below because of it. -1: DX was left alone. */
static int tile0_height_override;

/* [8AF0] the step counter at the last bonus pickup that counted, so a second hit within six steps
 * does not count again. Part of the saved state. */
static uint16_t bonus_draw_counter;

static void level_update_tile0(uint16_t offset) {
	tile0_height_override = -1;
	if (g_vars.objects_tbl[1].y_pos <= -1) {
		level_update_player_jump();
		g_vars.player_tile_flags = 0xFF;
		return;
	}
	const uint16_t offset_nextline = offset + 0x100;
	int tile_num = level_get_tile(offset_nextline);
	const uint8_t attr1 = g_res.level.tile_attributes1[tile_num];
	if (g_vars.decor_tile0_offset != offset_nextline) {
		/* update tiles below the player */
		if (g_vars.decor_tile0_offset != _undefined) {
			tile_num = level_get_tile(g_vars.decor_tile0_offset);
			while (1) {
				--tile_num;
				if ((g_res.level.tile_attributes2[tile_num] & 0x20) == 0) {
					g_vars.decor_tile0_offset = _undefined;
					break;
				}
				level_set_tile(g_vars.decor_tile0_offset, tile_num);
				if (!tile_has_colour0[tile_num]) {   /* 5C8B */
					level_tile_replaced(g_vars.decor_tile0_offset);
				}
			}
		}
		tile_num = level_get_tile(offset_nextline);
		if (g_res.level.tile_attributes2[tile_num] & 0x20) {
			g_vars.decor_tile0_offset = offset_nextline;
			++tile_num;
			level_set_tile(g_vars.decor_tile0_offset, tile_num);
			if (!tile_has_colour0[tile_num]) {
				level_tile_replaced(g_vars.decor_tile0_offset);
			}
		}
	}
	switch (attr1) {
	case 0:
		level_update_tile_attr1_type_0(offset_nextline);
		break;
	case 1:
		level_update_tile_attr1_type_1(offset_nextline);
		break;
	case 2:
		level_update_tile_attr1_type_2(offset_nextline);
		break;
	case 3:
		level_update_tile_attr1_type_3(offset_nextline);
		break;
	case 4:
		level_update_tile_attr1_type_4(offset_nextline);
		break;
	case 5:
		level_update_tile_attr1_type_5(offset_nextline);
		break;
	case 6:
		/* spikes */
		level_update_tile_type_2(1);
		break;
	default:
		print_warning("Unhandled level_update_tile0 attr1 %d", attr1);
		break;
	}
	/* 5C1F is "jg": only a downward speed skips the check below, standing still does not */
	if (offset < 0x100 || g_vars.objects_tbl[1].data.p.y_velocity > 0) {
		return;
	}
	offset -= 0x100;
	uint8_t ah = level_get_tile(offset);
	uint8_t al = level_get_tile(offset + 0x100);
	al = g_res.level.tile_attributes0[al];
	SWAP(ah, al);
	al = g_res.level.tile_attributes2[al] & 15;
	switch (al) {
	case 0:
		break;
	case 1:
		level_update_tile_attr2_type1();
		break;
	case 2:
		level_update_tile_type_2(1);
		break;
	default:
		print_warning("Unhandled level_update_tile0 attr2 %d", al);
		break;
	}
	if ((ah & 1) == 0 || g_vars.objects_tbl[1].y_pos <= 0) {
		return;
	}
	int dx = (g_vars.objects_tbl[1].x_velocity > 0) ? -1 : 1;
	offset += dx;
	al = level_get_tile(offset + 0x100);
	al = g_res.level.tile_attributes0[al];
	if (al != 0) {
		dx = -dx;
		offset += 2 * dx;
		al = level_get_tile(offset + 0x100);
		al = g_res.level.tile_attributes0[al];
		if (al != 0) {
			tile0_height_override = (dx < 0) ? 0xFF : 0;
			return;
		}
	}
	g_vars.objects_tbl[1].x_pos += 2 * dx;
	tile0_height_override = (dx < 0) ? 0xFF : 0;
}

static void level_update_tile_type_0(uint16_t offset) {
	const int tile_num = level_get_tile(offset);
	if ((g_res.level.tile_attributes2[tile_num] & 0x10) == 0) {
		return;
	}
	for (int i = 0; i < 20; ++i) {
		struct fly_t *p = &g_vars.fly_tbl[i];
		if (p->x_pos != _undefined) {
			continue;
		}
		p->x_pos = g_vars.objects_tbl[1].x_pos << 3;
		p->y_pos = g_vars.objects_tbl[1].y_pos << 3;
		p->x_delta = 0;
		p->y_delta = 0;
		p->unk7 = 0;
		break;
	}
}

static void level_update_tile_type_1(uint16_t offset) {
	g_vars.objects_tbl[1].x_pos -= g_vars.objects_tbl[1].x_velocity >> 4;
	g_vars.objects_tbl[1].x_velocity = 0;
}

static void level_update_tile1(uint16_t offset) {
	const int tile_num = level_get_tile(offset);
	const uint8_t type = g_res.level.tile_attributes0[tile_num];
	switch (type) {
	case 0:
		level_update_tile_type_0(offset);
		break;
	case 1:
		level_update_tile_type_1(offset);
		break;
	case 2:
		level_update_tile_type_2(1);
		break;
	default:
		print_warning("Unhandled level_update_tile1 type %d", type);
		break;
	}
}

static void level_update_tile2(uint16_t offset) {
	const int tile_num = level_get_tile(offset);
	const uint8_t type = g_res.level.tile_attributes0[tile_num];
	if (type == 2 || type == 4) {
		switch (type) {
		case 2:
			level_update_tile_type_2(1);
			break;
		default:
			print_warning("Unhandled level_update_tile2 type %d", type);
			break;
		}
	}
}

static void level_reset_objects() {
	memset(&g_vars.objects_tbl[1], 0, sizeof(struct object_t) * (OBJECTS_COUNT - 1));
	for (int i = 0; i < OBJECTS_COUNT; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[i];
		obj->spr_num = 0xFFFF;
		obj->hit_counter = 0;
	}
	g_vars.objects_tbl[1].x_pos = (g_options.start_xpos16 < 0) ? g_res.level.start_x_pos : (g_options.start_xpos16 << 4);
	g_vars.objects_tbl[1].y_pos = (g_options.start_ypos16 < 0) ? g_res.level.start_y_pos : (g_options.start_ypos16 << 4);
}

/* What the original does at 5225 before anything else: it clears the 72 bytes of play state at
 * 6BC0..6C07 and copies the level's tables (monsters, items, bonuses, gates, platforms) back
 * from the snapshot taken at load. Upstream took the snapshot and never used it, and reset a
 * handful of the variables by name; a swing in progress survived a death and crashed, the
 * step counter kept its parity, killed monsters stayed dead. */
static void level_reset_state() {
	uint16_t column_offsets[MAX_LEVEL_COLUMNS];
	for (int i = 0; i < MAX_LEVEL_COLUMNS; ++i) {
		column_offsets[i] = g_res.level.columns_tbl[i].tiles_offset_buf;
	}
	g_res.level = g_res.restart;
	for (int i = 0; i < MAX_LEVEL_COLUMNS; ++i) {
		g_res.level.columns_tbl[i].tiles_offset_buf = column_offsets[i];
	}
	g_vars.tilemap.scroll_dy = 0;
	g_vars.player_flying_flag = false;
	g_vars.player_flying_counter = 0;
	g_vars.player_flying_anim_index = 0;
	g_vars.player_gravity_flag = 0;
	g_vars.player_runup_counter = 0;
	g_vars.player_prev_y_pos = 0;
	g_vars.monster.type0_hdir = 0;
	g_vars.player_club_anim_duration = 0;
	g_vars.player_club_powerup_duration = 0;
	g_vars.player_current_anim_type = 0;
	g_vars.player_anim_0x40_flag = 0;
	g_vars.player_anim2_counter = 0;
	g_vars.player_jumping_counter = 0;
	g_vars.player_moving_counter = 0;
	g_vars.level_animated_tiles_counter = 0;
	g_vars.level_draw_counter = 0;
	g_vars.input.key_hdir = 0;
	g_vars.input.key_vdir = 0;
	g_vars.player_hit_monster_counter = 0;
	g_vars.shake_screen_counter = 0;
	g_vars.shake_screen_voffset = 0;
	g_vars.level_xscroll_center_flag = 0;
	g_vars.level_yscroll_center_flag = 0;
	g_vars.player_tile_flags = 0;
	g_vars.snow.value = 0;
	g_vars.level_force_x_scroll_flag = 0;
	g_vars.player_bonus_letters_blinking_counter = 0;
	g_vars.bonus_energy_counter = 0;   /* 6BC5: food eaten towards the next heart */
	g_vars.snow.counter = 0;           /* 52D2 */
	g_vars.snow.pattern = (g_vars.level_num != 15) ? snow_pattern1_data : snow_pattern2_data;   /* 52CF: the storm starts over after a death */
	g_vars.player_update_counter = 0;
	g_vars.light.state = 0;
	g_vars.light.palette_counter = 0;
}

static void level_reset() {
	level_reset_state();
	g_vars.tilemap_noscroll_flag = 0;
	g_vars.player_nojump_counter = 0;
	g_vars.player_action_counter = 0;
	g_vars.restart_level_flag = 0;
	g_vars.player_death_flag = 0;
	g_vars.level_completed_flag = 0;
	g_vars.light.palette_flag1 = 0;
	g_vars.light.palette_flag2 = 0;
	g_vars.player_flying_flag = false;
	g_vars.player_gravity_flag = 0;

	g_vars.objects_tbl[1].data.p.special_anim_num = 0;
	g_vars.tilemap.prev_x = _undefined;
	g_vars.current_hit_object = &g_vars.objects_tbl[6];
	level_reset_objects();
	set_level_palette();
	for (int i = 0; i < 256; ++i) {
		/* const uint8_t dh = */ random_get_number();
		const uint8_t al = random_get_number();
		/* this matches disassembly but is likely a typo and should rather be '(dh << 8) | al' */
		g_vars.snow.random_tbl[i] = (al << 8) | al;
	}
	for (int i = 0; i < 20; ++i) {
		/* 5275 fills the whole table with the 55AA marker. A new fly does not set its own
		 * counter, so what the fill leaves there decides its first step. */
		struct fly_t *p = &g_vars.fly_tbl[i];
		p->x_pos = _undefined;
		p->y_pos = _undefined;
		p->x_delta = (int8_t)0xAA;
		p->y_delta = 0x55;
		p->unk6 = 0xAA;
		p->unk7 = 0x55;
	}
	level_reset_columns_tiles();
	for (int i = 0; i < 20; ++i) {
		g_vars.orb_tbl[i].x_pos = 0xFFFF;
	}
	memset(g_vars.boss_level5.leaf_tbl, 0xFF, sizeof(g_vars.boss_level5.leaf_tbl));
	g_vars.player_energy = 3;
	memset(&g_vars.boss_level9, 0, sizeof(g_vars.boss_level9));

	g_vars.decor_tile0_offset = _undefined;
	g_vars.tilemap_yscroll_diff = 0;
}

static uint16_t level_get_player_tile_pos() {
	const int y = (g_vars.objects_tbl[1].y_pos) >> 4;
	const int x = (g_vars.objects_tbl[1].x_pos) >> 4;
	return (y << 8) | x;
}

static struct object_t *level_add_object75_score(struct object_t *ref_obj, int num) {
	const int score_index = num - 74;
	if (score_index >= 0 && score_index <= 16) {
		g_vars.score += score_tbl[score_index];
	}
	for (int i = 0; i < 16; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[75 + i];
		if (obj->spr_num == 0xFFFF) {
			obj->spr_num = num;
			obj->x_pos = ref_obj->x_pos;
			obj->y_pos = ref_obj->y_pos;
			obj->data.t.counter = 44;
			if (ref_obj >= &g_vars.objects_tbl[23]) {
				struct level_item_t *item = ref_obj->data.t.ref;
				if (item) {
					assert(item >= &g_res.level.items_tbl[0] && item < &g_res.level.items_tbl[MAX_LEVEL_ITEMS]);
					item->spr_num = 0xFFFF;
				}
			}
			return obj;
		}
	}
	return 0;
}

static void level_update_object_anim(const uint8_t *anim) {
	int16_t num = READ_LE_UINT16(anim);
	if (num < 0) {
		anim += num;
		num = READ_LE_UINT16(anim);
	}
	g_vars.player_current_anim_type = num >> 8;
	g_vars.objects_tbl[1].spr_num = (num & 0x1FFF) | ((g_vars.objects_tbl[1].data.p.hdir < 0) ? 0x8000 : 0);
	g_vars.objects_tbl[1].data.p.anim = anim + 2;
}

static void level_update_objects_hit_animation() {
	struct object_t *obj = g_vars.current_hit_object;
	for (int i = 0; i < 5; ++i) {
		const int num = (obj->spr_num & 0x1FFF) + 1;
		--obj->y_pos;
		if (num < 58) {
			obj->spr_num = num;
		} else {
			obj->spr_num = 0xFFFF;
		}
		--obj;
		if (obj < &g_vars.objects_tbl[6]) {
			obj = &g_vars.objects_tbl[10];
		}
	}
}

void level_add_object23_bonus(int x_vel, int y_vel, int count) {
	int counter = 0;
	for (int i = 0; i < 32; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[23 + i];
		if (obj->spr_num == 0xFFFF) {
			obj->spr_num = g_vars.current_bonus.spr_num;
			obj->hit_counter = 0;
			obj->data.t.counter = 198;
			obj->x_pos = g_vars.current_bonus.x_pos;
			obj->y_pos = g_vars.current_bonus.y_pos;
			obj->x_velocity = x_vel;
			obj->data.t.y_velocity = y_vel;
			obj->data.t.ref = 0;
			x_vel = -x_vel;
			++counter;
			if ((counter & 1) == 0) {
				if (counter > 12) {
					x_vel = 0;
				}
				x_vel -= 16;
				y_vel -= 16;
			}
			--count;
			if (count == 0) {
				return;
			}
		}
	}
}

bool level_objects_collide(const struct object_t *si, const struct object_t *di) {
	/* 8DAB clears this on every call. Upstream never cleared it, so after the first monster
	 * was jumped on, every later touch counted as a jump and monsters stopped hurting. */
	g_vars.player_jump_monster_flag = 0;
	const int dx = abs(si->x_pos - di->x_pos);
	if (dx >= 64) {
		return false;
        }
	const int dy = abs(si->y_pos - di->y_pos);
	if (dy >= 70) {
		return false;
	}
	int num = si->spr_num;
	int a = si->y_pos;
	int d = di->y_pos;
	if (a < d) {
		num = di->spr_num;
		SWAP(a, d);
		SWAP(si, di);
	}
	num &= 0x1FFF;
	int b = spr_size_tbl[num * 2 + 1];
	a -= b;
	if (a >= d) {
		return false;
	}
	if (!g_vars.player_using_club_flag) {
		d -= a;
		if (g_vars.objects_tbl[1].data.p.y_velocity >= 128 || (d <= (b >> 1) && si != &g_vars.objects_tbl[1])) {
			++g_vars.player_jump_monster_flag;
			g_vars.monster.collide_y_dist = d;
		}
	}
	d = si->x_pos - spr_offs_tbl[(si->spr_num & 0x1FFF) * 2];
	a = di->x_pos - spr_offs_tbl[(di->spr_num & 0x1FFF) * 2];
	b = spr_size_tbl[(di->spr_num & 0x1FFF) * 2];
	if (a >= d) {
		SWAP(a, d);
		b = spr_size_tbl[(si->spr_num & 0x1FFF) * 2];
	}
	if (!g_vars.player_using_club_flag) {
		b >>= 1;
	}
	return (a + b > d);
}

static void level_monster_update_anim(struct object_t *obj) {
	const uint8_t *p = obj->data.m.anim;
	do {
		p += 2;
	} while (READ_LE_UINT16(p) != 0x7D00);
	obj->data.m.anim = p + 2;
}

static void level_monster_die(struct object_t *obj, struct level_monster_t *m, struct object_t *obj_player) {
	const int num = m->score + 74;
	static const uint8_t data[] = { 1, 2, 3, 4, 6, 8 };
	int count = data[(obj->data.m.hit_jump_counter >> 3) & 7];
	const int x_pos = obj->x_pos;
	const int y_pos = obj->y_pos;
	do {
		struct object_t *score_obj = level_add_object75_score(obj, num);
		if (score_obj) {
			score_obj->data.t.counter -= count << 2;   /* 8CCC subtracts; upstream assigned, and the score flashed for 3 steps instead of 40 */
		}
		obj->y_pos += 7;
		obj->x_pos += 9;
	} while (--count != 0);
	obj->x_pos = x_pos;
	obj->y_pos = y_pos;
	obj->data.m.state = 0xFF;
	if ((m->flags & 1) == 0) {
		g_vars.current_bonus.x_pos = obj->x_pos;
		g_vars.current_bonus.y_pos = obj->y_pos;
		g_vars.current_bonus.spr_num = 0x2046; /* bones */
		level_add_object23_bonus(48, -128, 6);
	} else {
		level_monster_update_anim(obj);
		if ((m->flags & ~0x37) != 0x88) {
			m->flags &= ~8;
		}
		int dy = MIN(g_vars.player_club_power, 25);
		dy = (-dy) << 3;
		obj->data.m.y_velocity = dy;
		int dx = dy >> 1;
		if ((obj_player->spr_num & 0x8000) == 0) {
			dx = -dx;
		}
		obj->data.m.x_velocity = dx;
	}
}

static bool level_collide_axe_monsters(struct object_t *axe_obj) {
	for (int i = 0; i < MONSTERS_COUNT; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[11 + i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		if (obj->data.m.state == 0xFF) {
			continue;
		}
		struct level_monster_t *m = obj->data.m.ref;
		if (m->flags & 0x10) {
			continue;
		}
		if (!level_objects_collide(axe_obj, obj)) {
			continue;
		}
		obj->spr_num |= 0x4000;   /* flash; byte 5 is the sprite word, see monsters.c */
		obj->data.m.energy -= g_vars.player_club_power;
		if (obj->data.m.energy < 0) {
			play_sound(2);
			level_monster_die(obj, m, axe_obj);
		} else {
			obj->x_pos -= obj->data.m.x_velocity >> 2;
		}
		axe_obj->spr_num = 0xFFFF;
		return true;
	}
	return false;
}

static uint16_t level_get_random_bonus_spr_num() {
	uint8_t num;
	while (1) {
		num = random_get_number() & 0x7F;
		if (num < 0x5F) {
			break;
		}
	}
	return 0x2080 + num;
}

void level_add_bonuses_4x() {
	int x_vel = 32;
	int y_vel = -160;
	for (int i = 0; i < 4; ++i) {
		g_vars.current_bonus.spr_num = level_get_random_bonus_spr_num();
		level_add_object23_bonus(x_vel, y_vel, 1);   /* one each (952A); upstream made four of every one */
		x_vel = -x_vel;
		if (x_vel >= 0) {
			x_vel -= 16;
			y_vel -= 16;
		}
	}
}

static bool level_update_found_bonus_tile(struct level_bonus_t *bonus) {
	const uint16_t pos = bonus->pos;
	++g_vars.level_current_secrets_count;   /* every tile uncovered counts (8BA1) */
	bonus->pos = 0xFFFF;
	level_set_tile(pos, bonus->tile_num1);
	int8_t al = (pos & 0xFF) - g_vars.tilemap.x;
	if (al < 0 || al >= (TILEMAP_SCREEN_W / 16)) {
		return false;
	}
	int8_t ah = (pos >> 8) - g_vars.tilemap.y;
	if (ah < 0 || ah >= (TILEMAP_SCREEN_H / 16) + 1) {
		return false;
	}
	animated_tiles_flag = 1;   /* 8C02 */
	return false;
}

static bool level_handle_bonuses_found(struct object_t *obj, struct level_bonus_t *bonus) {
	const uint16_t pos = bonus->pos;
	/* 8A9D: 8 across and 12 down inside the tile; upstream had the two swapped */
	const int y_pos = ((pos >> 8)   << 4) + 12;
	const int x_pos = ((pos & 0xFF) << 4) + 8;
	level_init_object_hit_from_xy_pos(x_pos, y_pos);
	if (bonus->count & 0x80) {
		--bonus->count;
		if (bonus->count & 0x80) {
			return false;
		}
		g_vars.current_bonus.x_pos = (pos & 0xFF) << 4;
		g_vars.current_bonus.y_pos = (pos >> 8)   << 4;
		int num = 0;
		while (1) {
			num = random_get_number() & 7;
			if (num != 0) {
				break;
			}
		}
		g_vars.current_bonus.spr_num = 110 + num;
		g_vars.current_bonus.y_pos -= 112;
		level_add_object23_bonus(0, 0, 1);
	} else {
		const int diff = abs((int16_t)(g_vars.level_draw_counter - bonus_draw_counter));
		if (diff < 6) {
			return true;
		}
		bonus_draw_counter = g_vars.level_draw_counter;   /* only a hit that counts moves it (8AF0) */
		g_vars.current_bonus.x_pos = (pos & 0xFF) << 4;
		g_vars.current_bonus.y_pos = (pos >> 8)   << 4;
		int x_vel, count = 1;
		if (bonus->count & 0x40) {
			if (bonus->count == 64) {
				bonus->count = 0;
				if (g_vars.level_num == 3) {
					g_vars.current_bonus.spr_num = 306;
				} else if (g_vars.level_num == 7 || g_vars.level_num == 6) {
					g_vars.current_bonus.spr_num = 300;
				} else {
					g_vars.current_bonus.spr_num = 308;
				}
				level_add_object23_bonus(32, -48, 2);
				if (g_vars.level_num == 8) {
					g_vars.current_bonus.spr_num = 310;
					count = 2;
				} else {
					g_vars.current_bonus.spr_num = 229;
					count = 4;
				}
			} else {
				if (g_vars.level_num == 3) {
					g_vars.current_bonus.spr_num = 306;
				} else if (g_vars.level_num == 7 || g_vars.level_num == 6) {
					g_vars.current_bonus.spr_num = 300;
				} else {
					g_vars.current_bonus.spr_num = 308;
				}
				level_add_object23_bonus(48, -96, 4);
				goto decrement_bonus;
			}
		} else {
			g_vars.current_bonus.spr_num = level_get_random_bonus_spr_num();
		}
		x_vel = 48;
		if (obj < &g_vars.objects_tbl[1]) {
			if (g_vars.objects_tbl[1].data.p.hdir >= 0) {
				x_vel = -x_vel;
			}
		} else if (obj->x_velocity >= 0) {
			x_vel = -x_vel;
		}
		level_add_object23_bonus(x_vel, -112, count);
decrement_bonus:
		--bonus->count;
		if ((bonus->count & 0x80) == 0) {
			return true;
		}
	}
	return level_update_found_bonus_tile(bonus);
}

static bool level_collide_axe_bonuses(struct object_t *obj) {
	const int obj_x = obj->x_pos >> 4;
	const int obj_y = obj->y_pos - 16;
	for (int i = 0; i < MAX_LEVEL_BONUSES; ++i) {
		struct level_bonus_t *bonus = &g_res.level.bonuses_tbl[i];
		if (bonus->pos == 0xFFFF) {
			continue;
		}
		/* the columns are compared as bytes (89E6), so column -1 at the level's left edge is
		 * column 255 and finds what is hidden at the far right of the map */
		const int bonus_x = bonus->pos & 0xFF;
		if (abs((int8_t)(bonus_x - obj_x)) > 1) {
			continue;
		}
		const int bonus_y = bonus->pos >> 8;
		if (abs((bonus_y << 4) - obj_y) >= 16) {
			continue;
		}
		obj->spr_num = 0xFFFF;
		uint16_t center = bonus->pos;
		if (level_handle_bonuses_found(obj, bonus)) {
			continue;
		}
		/* 8A1A: everything hidden next to the tile is uncovered with it, and next to those in
		 * turn. Upstream only counted the neighbours and went on with the outer loop, so a
		 * block of hidden tiles opened one at a time and the hit never bounced the player. */
		uint16_t stack[MAX_LEVEL_BONUSES];
		int sp = 0;
		memset(g_vars.level_bonuses_count_tbl, 0, 80);
		while (1) {
			for (int j = 0; j < MAX_LEVEL_BONUSES; ++j) {
				struct level_bonus_t *bonus2 = &g_res.level.bonuses_tbl[j];
				const uint16_t pos2 = bonus2->pos;
				if (pos2 == 0xFFFF || pos2 == center) {
					continue;
				}
				uint8_t dx = (pos2 & 0xFF) - (center & 0xFF);
				if (dx & 0x80) {
					dx = -dx;
				}
				if (dx > 1) {
					continue;
				}
				uint8_t dy = (pos2 >> 8) - (center >> 8);
				if (dy & 0x80) {
					dy = -dy;
				}
				if (dy > 1) {
					continue;
				}
				if (g_vars.level_bonuses_count_tbl[j] == 0) {
					++g_vars.level_bonuses_count_tbl[j];
					stack[sp++] = pos2;
					level_update_found_bonus_tile(bonus2);
				}
			}
			if (sp == 0) {
				break;
			}
			center = stack[--sp];
		}
		return true;
	}
	return false;
}

static void level_update_objects_axe() {
	g_vars.player_using_club_flag = true;
	for (int i = 0; i < 4; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[2 + i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		if (level_collide_axe_monsters(obj) || level_collide_axe_bonuses(obj)) {
			continue;
		}
	}
	if (!g_vars.player_flying_flag) {
		struct object_t *obj = &g_vars.objects_tbl[0];
		if (obj->spr_num != 0xFFFF) {
			if (level_collide_axe_monsters(obj) || level_collide_axe_bonuses(obj)) {
				if (g_vars.objects_tbl[1].data.p.y_velocity != 0) {
					g_vars.objects_tbl[1].data.p.y_velocity = -80;
				}
			}
		}
	}
	g_vars.player_using_club_flag = false;   /* cleared whether flying or not (8946) */
}


static int level_get_tile_monster_offset(uint8_t tile_num, struct object_t *obj) {
	const uint8_t attr = g_res.level.tile_attributes3[tile_num];
	if ((attr & 0x30) == 0) {
		return attr;
	}
	int x = (obj->x_pos & 15) / 3;
	if (attr & 0x10) {
		x = (attr & 15) + x;
	} else {
		x = (attr & 15) - x;
	}
	return x;
}

static void level_update_monster_pos(struct object_t *obj, struct level_monster_t *m) {
	/* the column is a byte: a monster that has walked off the left edge reads the far end of
	 * the same row, it does not drop out of the map */
	const uint16_t pos = ((obj->y_pos >> 4) << 8) | ((obj->x_pos >> 4) & 0xFF);
	uint8_t dl = level_get_tile(pos);
	uint8_t dh = level_get_tile(pos - 0x100);
	int x_vel = obj->data.m.x_velocity;
	if (x_vel != 0) {
		x_vel = (x_vel < 0) ? -1 : 1;
	}
	uint8_t al = level_get_tile(pos + x_vel - 0x100);
	al = g_res.level.tile_attributes0[al];
	if ((m->flags & 0x40) != 0 && (m->flags & 0x80) != 0) {
		if (al != 0) {
			obj->x_pos -= obj->data.m.x_velocity >> 4;
		} else {
			monster_change_prev_anim(obj);
			obj->data.m.y_velocity = 0;
			m->flags &= ~0x80;
			obj->y_pos -= 16;
		}
	} else {
		if (al != 0) {
			if (m->flags & 0x40) {
				monster_change_next_anim(obj);
				m->flags |= 0x80;
				obj->data.m.y_velocity = -16;
				obj->x_pos += obj->data.m.x_velocity >> 2;
				return;
			}
			obj->data.m.x_velocity = -obj->data.m.x_velocity;
			obj->x_pos += obj->data.m.x_velocity >> 4;
		}
		obj->y_pos -= 16;
		SWAP(dl, dh);
		al = g_res.level.tile_attributes1[dl];
		if (al == 0) {
			obj->y_pos += 16;
			dl = dh;
			al = g_res.level.tile_attributes1[dl];
			if (al == 0) {
				if (obj->data.m.y_velocity < 256) {
					obj->data.m.y_velocity += 16;
				}
				return;
			}
		}
		const int dy = level_get_tile_monster_offset(dl, obj);
		obj->y_pos &= ~15;
		obj->y_pos += dy;
		if ((m->flags & 0x20) == 0) {
			int y_vel = (-obj->data.m.y_velocity) >> 1;
			if (abs(y_vel) <= 32) {
				y_vel = 0;
			}
			obj->data.m.y_velocity = y_vel;
		} else {
			obj->data.m.y_velocity = 0;
		}
	}
}

extern void boss_update();

extern void monster_func1(int type, struct object_t *obj); /* update */
extern bool monster_func2(int type, struct level_monster_t *m); /* init */

static void level_update_objects_monsters() {
	boss_update();
	for (int i = 0; i < MONSTERS_COUNT; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[11 + i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		print_debug(DBG_GAME, "monster #%d pos %d,%d spr %d", i, obj->x_pos, obj->y_pos, obj->spr_num);
		obj->y_pos += obj->data.m.y_velocity >> 4;
		if (obj->data.m.x_velocity != -1) {
			obj->x_pos += obj->data.m.x_velocity >> 4;
		}
		struct level_monster_t *m = obj->data.m.ref;
		if (m->flags & 8) {
			level_update_monster_pos(obj, m);
		}
		const uint8_t *p = obj->data.m.anim;
		int16_t num;
		while (1) {
			num = READ_LE_UINT16(p);
			if (num >= 0) {
				break;
			}
			p += num;
		}
		uint16_t dx = g_res.spr_monsters_offset + (num & 0x1FFF);
		g_vars.monster.hit_mask = ((num >> 8) & 0xE0) | (g_vars.player_hit_monster_counter & 0xFF);
		if (g_vars.player_hit_monster_counter == 0) {
			obj->data.m.anim = p + 2;
		} else {
			if (g_vars.player_hit_monster_counter == 7) {
				g_vars.shake_screen_counter = 9;
			}
			const uint16_t *q = monster_spr_tbl;
			const uint16_t *end = &monster_spr_tbl[48];
			dx &= 0x1FFF;
			while (q < end) {
				if (dx < q[0]) {
					obj->data.m.anim = p + 2;
					break;
				}
				if (dx <= q[1]) {
					dx = q[2] + 53;
					break;
				}
				q += 3;
			}
			if (q >= end) {
				print_warning("level_update_objects_monsters spr %d hit %d not found", dx, g_vars.player_hit_monster_counter);
				continue;
			}
		}
		dx &= 0x1FFF;
		if (obj->data.m.x_velocity < 0) {
			dx |= 0x8000;
		}
		obj->spr_num &= 0x6000;
		obj->spr_num |= dx;
		const int type = (m->type & 0x7F);
		monster_func1(type, obj);
	}
	for (int i = 0; i < g_res.level.monsters_count; ++i) {
		struct level_monster_t *m = &g_res.level.monsters_tbl[i];
		if (m->spr_num != 0xFFFF && (m->flags & 4) == 0 && (_expert || (m->type & 0x80) == 0)) {
			const int type = m->type & 0x7F;
			if (!monster_func2(type, m)) {
				continue;
			}
			/* monster type */
			const uint8_t *p = monster_anim_tbl;
			const uint8_t *end = &monster_anim_tbl[1100];
			do {
				p += 2;
			} while (p < end && (READ_LE_UINT16(p) != 0x7D01 || READ_LE_UINT16(p + 2) != type));
			p += 4;
			/* monster sprite */
			const int spr_num = m->spr_num - g_res.spr_monsters_offset;
			while (p < end && READ_LE_UINT16(p) != spr_num) {
				p += 2;
			}
			if (p >= end) {
				print_warning("level_update_objects_monsters type %d spr %d not found", type, spr_num);
				continue;
			}
			g_vars.monster.current_object->data.m.anim = p;
		}
	}
}

static void level_update_objects_club_projectiles() {
	for (int i = 0; i < 4; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[2 + i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		if ((obj->spr_num & 0x2000) == 0) {
			obj->spr_num = 0xFFFF;
			continue;
		}
		obj->x_pos += obj->x_velocity >> 4;
		obj->y_pos += obj->data.c.y_velocity >> 4;
		const uint8_t *anim = obj->data.c.anim;
		int16_t num = READ_LE_UINT16(anim);
		if (num < 0) {
			anim += num;
			num = READ_LE_UINT16(anim);
		}
		obj->data.c.anim = anim + 2;
		obj->spr_num = num | ((obj->x_velocity < 0) ? 0x8000 : 0);
		switch (obj->x_friction) {
		case 0:
			obj->data.c.y_velocity += 32;
			break;
		case 1:
			obj->data.c.y_velocity -= 16;
			break;
		default:
			print_warning("Unhandled level_update_objects_club_projectiles type %d", obj->x_friction);
			break;
		}
	}
}

static void level_update_objects_bonuses() {
	for (int i = 0; i < 32; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[23 + i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		--obj->data.t.counter;
		if (obj->data.t.counter == 0) {
			obj->hit_counter = 15;
			continue;
		}
		if (obj->data.t.counter < 0) {
			if (obj->hit_counter == 0) {
				obj->spr_num = 0xFFFF;
			}
			continue;
		}
		obj->x_pos += obj->x_velocity >> 4;
		if (obj->x_pos < 0) {
			obj->x_pos = 0;
			obj->x_velocity = -obj->x_velocity;
		}
		const int y_step = obj->data.t.y_velocity >> 4;
		obj->y_pos += y_step;
		const int dy = obj->data.t.y_velocity + 9;
		if (dy < 256) {
			obj->data.t.y_velocity = dy;
		}
		const int num = obj->spr_num & 0x1FFF;
		if (num == 229) {
			continue;
		}
		if (num == 300 || num == 306 || num == 308 || num == 310) {
			if (obj->data.t.counter > 50) {
				obj->data.t.counter = 50;
			}
			continue;
		}
		const uint16_t pos = ((obj->y_pos >> 4) << 8) | ((obj->x_pos >> 4) & 0xFF);
		if (y_step > 0) {   /* the step just taken (61A0), not the speed after gravity */
			const int tile_num = level_get_tile(pos);
			uint8_t al = g_res.level.tile_attributes1[tile_num];
			if (al != 0) {
				/* bounce on the ground */
				obj->data.t.y_velocity = -obj->data.t.y_velocity;
				obj->data.t.y_velocity >>= 1;
				const uint8_t x_hi = (uint16_t)obj->x_velocity >> 8;
				const int dx = (obj->x_velocity < 0) ? -8 : 8;
				obj->x_velocity -= dx;
				if (x_hi != (uint8_t)((uint16_t)obj->x_velocity >> 8)) {   /* 61C7 compares the high bytes */
					obj->x_velocity = 0;
				}
			}
		} else {
			const int tile_num = level_get_tile(pos - 0x100);
			uint8_t al = g_res.level.tile_attributes0[tile_num];
			if (al != 0) {
				obj->x_velocity = -obj->x_velocity;
				obj->x_pos += obj->x_velocity >> 4;
			}
		}
		if (g_vars.level_draw_counter & 1) {
			continue;
		}
		if (obj->x_velocity == 0) {
			continue;
		}
		if (num < 73) {
			obj->spr_num += 1;   /* the flag bits stay (61FA) */
		} else if (num == 73) {
			obj->spr_num = 70;
		}
	}
}

static void level_update_objects_bonus_scores() {
	for (int i = 0; i < 16; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[75 + i];
		if (obj->spr_num != 0xFFFF) {
			--obj->y_pos;
			--obj->data.t.counter;
			if (obj->data.t.counter == 0) {
				obj->spr_num = 0xFFFF;
			}
		}
	}
}

static bool level_update_objects_decors_helper(struct object_t *obj) {
	if (g_vars.level_force_x_scroll_flag != 0) {
		return false;
	}
	if (obj->y_pos <= g_vars.objects_tbl[1].y_pos) {
		return false;
	}
	const int prev_y_pos = g_vars.objects_tbl[1].y_pos;
	if (g_vars.current_platform_dy >= 0) {
		g_vars.objects_tbl[1].y_pos += g_vars.current_platform_dy;
	}
	const int prev_spr_num = g_vars.objects_tbl[1].spr_num;
	g_vars.objects_tbl[1].spr_num = 7;
	const bool ret = level_objects_collide(&g_vars.objects_tbl[1], obj);
	g_vars.objects_tbl[1].y_pos = prev_y_pos;
	g_vars.objects_tbl[1].spr_num = prev_spr_num;
	if (!ret) {
		return false;
	}
	g_vars.level_force_x_scroll_flag = 1;
	g_vars.objects_tbl[1].x_friction = 0;
	g_vars.objects_tbl[1].x_pos += g_vars.current_platform_dx;
	level_player_reset();
	const int y = obj->y_pos - spr_size_tbl[(obj->spr_num & 0x1FFF) * 2 + 1];
	if (g_vars.objects_tbl[1].y_pos > y) {
		g_vars.objects_tbl[1].y_pos = y + 1;
		g_vars.objects_tbl[1].data.p.y_velocity = 1;
	} else {
		g_vars.objects_tbl[1].data.p.y_velocity = g_vars.current_platform_dy << 4;
	}
	return true;
}

static void level_update_objects_decors() {
	g_vars.level_force_x_scroll_flag = 0;
	int count = 7;
	struct object_t *obj = &g_vars.objects_tbl[91];
	for (int i = 0; i < MAX_LEVEL_PLATFORMS; ++i) {
		struct level_platform_t *platform = &g_res.level.platforms_tbl[i];
		if (platform->spr_num == 0xFFFF) {
			continue;
		}
		if ((platform->flags & 15) == 8) {
			g_vars.current_platform_dx = 0;
			platform->y_pos -= platform->type8.y_delta;
			if (platform->type8.state == 0) {
				int a = platform->type8.y_delta - 8;
				if (a < 0) {
					a = 0;
					platform->type8.y_velocity = 0;
				}
				platform->type8.y_delta = a;
				if (platform->flags & 0x40) { /* player on the platform */
					if (platform->type8.y_velocity != 0 || --platform->type8.counter == 0) {
						platform->type8.state = 1;
						platform->type8.y_velocity = 0;
					}
				}
			} else if (platform->type8.state == 1) {
				int y = platform->type8.y_velocity;
				if (y < 192) {
					platform->type8.y_velocity += 8;
				}
				y >>= 4;
				g_vars.current_platform_dy = y;
				platform->type8.y_delta += y;
				const int tile_x =  platform->x_pos >> 4;
				const int tile_y = (platform->y_pos + platform->type8.y_delta) >> 4;
				const int y2 = g_vars.tilemap.h - 1 - tile_y;
				if (y2 < 0) {
					if ((-y2) >= 3) {
						platform->type8.state = 2;
						platform->type8.counter = 22;
					}
				} else {
					const uint8_t tile_num = level_get_tile((tile_y << 8) | tile_x);
					const uint8_t tile_attr1 = g_res.level.tile_attributes1[tile_num];
					if (tile_attr1 != 0 && tile_attr1 != 6) {
						platform->type8.state = 2;
						platform->type8.counter = 22;
					}
				}
			} else if (platform->type8.state == 2) {
				if ((platform->flags & 0x40) == 0 && --platform->type8.counter == 0) {
					platform->type8.state = 0;
					platform->type8.counter = platform->type8.unk9;
				}
			}
			platform->y_pos += platform->type8.y_delta;
		} else {
			g_vars.current_platform_dx = 0;
			g_vars.current_platform_dy = 0;
			if (platform->other.velocity != 0 || platform->other.max_velocity < 0 || (platform->flags & 0xC0) != 0) {
				if (platform->other.max_velocity > platform->other.velocity) {
					++platform->other.velocity;
				} else if (platform->other.max_velocity < platform->other.velocity) {
					--platform->other.velocity;
				}
				int al = platform->other.velocity;
				int ah = platform->other.velocity;
				const int type = platform->flags & 7;
				if (type == 0) {
					al = 0;
					ah = -ah;
				} else if (type == 1) {
					ah = -ah;
				} else if (type == 2) {
					ah = 0;
				} else if (type == 4) {
					al = 0;
				} else if (type == 5) {
					al = -al;
				} else if (type == 6) {
					al = -al;
					ah = 0;
				} else if (type == 7) {
					al = -al;
					ah = -ah;
				}
				g_vars.current_platform_dx = al;
				platform->x_pos += al;
				g_vars.current_platform_dy = ah;
				platform->y_pos += ah;
				if (platform->other.max_velocity == platform->other.velocity) {
					uint16_t ax = platform->other.counter + 1;
					if (platform->other.unkA == ax) {
						platform->other.max_velocity = -platform->other.max_velocity;
						ax = 0;
					}
					platform->other.counter = ax;
				}
			}
		}
		const int x_pos = platform->x_pos - (g_vars.tilemap.x << 4);
		if (x_pos >= TILEMAP_SCREEN_W + 32 || x_pos <= -32) {
			continue;
		}
		const int y_pos = platform->y_pos - (g_vars.tilemap.y << 4);
		if (y_pos >= TILEMAP_SCREEN_H + 32 || y_pos <= -32) {
			continue;
		}
		obj->x_pos = platform->x_pos;
		obj->y_pos = platform->y_pos;
		obj->spr_num = platform->spr_num;
		obj->data.t.ref = platform;
		if (g_vars.objects_tbl[1].data.p.y_velocity > -16) {
			platform->flags |= 0x40;
			if (level_update_objects_decors_helper(obj)) {
				++obj;
				--count;
				if (count == 0) {
					return;
				}
				continue;
			}
		}
		platform->flags &= ~0x40;
		obj->y_pos -= 2;
		++obj;
		--count;
		if (count == 0) {
			return;
		}
	}
	do {
		obj->spr_num = 0xFFFF;
		++obj;
	} while (--count != 0);
}

static void level_update_player_x_velocity() {
	bool left = false;
	int x_vel = g_vars.objects_tbl[1].x_velocity;
	if (x_vel < 0) {
		x_vel = -x_vel;
		left = true;
	}
	x_vel -= 12 >> g_vars.objects_tbl[1].x_friction;
	if (x_vel < 0) {
		x_vel = 0;
	}
	if (left) {
		x_vel = -x_vel;
	}
	g_vars.objects_tbl[1].x_velocity = x_vel;
}

static void level_update_player_hdir_x_velocity(int x_vel) {
	int16_t f = 0;
	if (g_vars.input.key_hdir) {
		f = g_vars.objects_tbl[1].data.p.hdir << 4;
	}
	f >>= g_vars.objects_tbl[1].x_friction;
	const int16_t dx = g_vars.objects_tbl[1].x_velocity + f;
	if (dx < x_vel) {
		x_vel = -x_vel;
		if (dx > x_vel) {
			x_vel = dx;
		}
	}
	g_vars.objects_tbl[1].x_velocity = x_vel;
}

static void level_update_screen_x_velocity() {
	if ((g_options.cheats & CHEATS_NO_WIND) == 0) {
		g_vars.objects_tbl[1].x_velocity -= g_vars.snow.value >> 3;
	}
	if (g_vars.objects_tbl[1].x_velocity < -96) {
		g_vars.objects_tbl[1].x_velocity = -96;
	}
}

static void level_update_player_y_velocity(int y_vel) {
	int f = 16;
	if (g_vars.player_gravity_flag == 1) {
		f = 4;
		y_vel >>= 3;
	}
	const int y = g_vars.objects_tbl[1].data.p.y_velocity + f;
	if (y < y_vel) {
		y_vel = y;
	}
	g_vars.objects_tbl[1].data.p.y_velocity = y_vel;
}

static void level_update_player_jump() {
	level_update_player_hdir_x_velocity(80);
	level_update_player_y_velocity(192);
	uint8_t num;
	if (g_vars.player_flying_flag) {
		num = 45;
		if (g_vars.objects_tbl[1].data.p.y_velocity >= 0) {
			++num;
		}
	} else {
		if (g_vars.objects_tbl[1].data.p.y_velocity <= 0) {
			return;
		}
		g_vars.player_nojump_counter = 6;
		if (g_vars.player_anim_0x40_flag != 0) {
			return;
		}
		num = 12;
		if (g_vars.player_jumping_counter >= 12) {
			++num;
		}
	}
	g_vars.objects_tbl[1].spr_num = num | ((g_vars.objects_tbl[1].data.p.hdir < 0) ? 0x8000 : 0);
}

static const uint8_t *level_update_player_anim1_num(uint8_t num, uint16_t anim) {
	assert((anim & 1) == 0);
	assert(anim == num * 2);
	if (g_vars.objects_tbl[1].data.p.special_anim_num != num) {
		g_vars.objects_tbl[1].data.p.special_anim_num = num;
		g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[anim / 2];
	}
	return g_vars.objects_tbl[1].data.p.anim;
}

static const uint8_t *level_update_player_anim2_num(uint8_t num, uint16_t anim) {
	assert((anim & 1) == 0);
	assert(anim == num * 2);
	if (g_vars.objects_tbl[1].data.p.current_anim_num != num) {
		g_vars.objects_tbl[1].data.p.current_anim_num = num;
		g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[anim / 2];
	}
	return g_vars.objects_tbl[1].data.p.anim;
}

static struct object_t *level_find_object_club_projectile() {
	for (int i = 0; i < 4; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[2 + i];
		if (obj->spr_num == 0xFFFF) {
			return obj;
		}
	}
	return 0;
}

static void level_update_player_anim_3_6_7(uint8_t al) {
	const uint8_t *p = level_update_player_anim2_num(al, al * 2);
	level_update_object_anim(p);
	level_update_player_x_velocity();
	if (g_vars.player_moving_counter < UCHAR_MAX) {
		++g_vars.player_moving_counter;
	}
	al = club_anim_tbl[g_vars.player_club_type].power;
	if (g_vars.player_club_powerup_duration != 0) {
		al <<= 2;
	}
	g_vars.player_club_power = al;
	g_vars.player_anim_0x40_flag = (g_vars.player_current_anim_type & 0x40) ^ 0x40;
	if (g_vars.player_anim_0x40_flag == 0) {
		g_vars.player_club_anim_duration = club_anim_tbl[g_vars.player_club_type].a;
		if (g_vars.player_club_type == 0) {
			play_sound(5);
		} else if (g_vars.player_club_type == 1) {
			play_sound(0);
		} else {
			play_sound(10);
		}
		int16_t dy = 0;
		al = g_vars.objects_tbl[1].data.p.current_anim_num;
		if (al != 6) {
			dy = -32;
			if (al != 3) {
				dy = -48;
				/* every fourth step only (5E21); upstream had the test inverted */
				if ((g_vars.level_draw_counter & 3) == 0) {
					level_init_object_hit_from_player_pos();
				}
			}
		}
		if (g_vars.level_force_x_scroll_flag == 0) {
			/* off the ground when using the club */
			g_vars.objects_tbl[1].data.p.y_velocity += dy;
		}
		al = club_anim_tbl[g_vars.player_club_type].c;
		if (al & 1) {
			/* club with projectile */
			struct object_t *obj = level_find_object_club_projectile();
			if (obj) {
				obj->x_friction = (al >> 1) & 3;
				const uint8_t *p = club_anim_tbl[g_vars.player_club_type].anim;
				do {
					p += 2;
				} while (READ_LE_UINT16(p) != 0x55AA);
				p += 6;
				obj->data.c.anim = p;
				int num = READ_LE_UINT16(p);
				int16_t y_vel = READ_LE_UINT16(p - 2);
				int16_t x_vel = READ_LE_UINT16(p - 4);

				obj->data.c.y_velocity = y_vel;
				if (g_vars.objects_tbl[1].data.p.hdir < 0) {
					num |= 0x8000;
					x_vel = -x_vel;
				}
				obj->spr_num = num;
				obj->x_velocity = x_vel;
				/* thrown from where the club is (slot 0, 6061), not from the player's feet */
				obj->x_pos = g_vars.objects_tbl[0].x_pos + (x_vel >> 4);
				obj->y_pos = g_vars.objects_tbl[0].y_pos + (y_vel >> 4);
				g_vars.objects_tbl[0].spr_num = 0xFFFF;
				return;
			}
		}
		if (g_vars.player_jumping_counter != 0) {
			g_vars.objects_tbl[0].spr_num = 0xFFFF;
			return;
		}
	}
	const uint16_t spr_num = g_vars.objects_tbl[1].spr_num;
	p = club_anim_tbl[g_vars.player_club_type].anim;
	while (READ_LE_UINT16(p) != 0x55AA) {
		if (READ_LE_UINT16(p) == (spr_num & 0x1FFF)) {
			int16_t num = READ_LE_UINT16(p + 2);
			int16_t x = READ_LE_UINT16(p + 4);
			if (spr_num & 0x8000) {
				x = -x;
			}
			int16_t y = READ_LE_UINT16(p + 6);
			g_vars.objects_tbl[0].spr_num = num | (spr_num & 0x8000);
			g_vars.objects_tbl[0].x_pos = g_vars.objects_tbl[1].x_pos + (g_vars.objects_tbl[1].x_velocity >> 4) - x;
			g_vars.objects_tbl[0].y_pos = g_vars.objects_tbl[1].y_pos + (g_vars.objects_tbl[1].data.p.y_velocity >> 4) - y;
			break;
		}
		p += 8;
	}
}

static void level_update_player_anim_0(uint8_t al) {
	if (g_vars.player_anim_0x40_flag != 0) {
		level_update_player_anim_3_6_7(g_vars.objects_tbl[1].data.p.current_anim_num);
		return;
	}
	g_vars.player_runup_counter = 0;
	level_update_screen_x_velocity();
	level_update_player_x_velocity();
	if (g_vars.level_force_x_scroll_flag == 0 && g_vars.objects_tbl[1].data.p.y_velocity != 0) {
		if (g_vars.player_anim2_counter > 4) {
			level_update_screen_x_velocity();
		}
		return;
	}
	/* From here down this follows the original at 5D1E..5DFD branch for branch. */
	const int x_vel = abs(g_vars.objects_tbl[1].x_velocity);
	if (x_vel >= 8) {
		/* sliding to a stop: facing the way he moves, either way (5D2C compares the two sign bits) */
		const bool same_direction = ((g_vars.objects_tbl[1].spr_num & 0x8000) != 0) == (g_vars.objects_tbl[1].x_velocity < 0);
		if (same_direction) {
			const uint8_t *anim = level_update_player_anim1_num(18, 36);
			level_update_object_anim(anim);
			if ((g_vars.level_draw_counter & 3) == 0) {
				level_init_object_hit_from_player_pos();
			}
			g_vars.objects_tbl[1].data.p.current_anim_num = 0;
			return;
		}
	} else if (x_vel == 0) {
		const bool both = (g_vars.input.key_right & g_vars.input.key_left) != 0;
		bool pushing = both;   /* left and right held together; the DOS game's second fire key is not on the pad */
		if (!pushing && g_vars.player_moving_counter >= 30) {
			/* player stopped moving, show exhausted animation */
			g_vars.player_moving_counter -= 3;
			const uint8_t *anim = level_update_player_anim1_num(16, 32);
			level_update_object_anim(anim);
			g_vars.objects_tbl[1].data.p.current_anim_num = 0;
			return;
		}
		if (pushing && g_vars.level_force_x_scroll_flag == 0) {
			const uint8_t *anim = level_update_player_anim1_num(19, 38);
			level_update_object_anim(anim);
			if ((g_res.level.scrolling_mask & 2) == 0 && g_vars.tilemap_noscroll_flag == 0) {
				const int dx = (g_vars.objects_tbl[1].x_pos >> 4) - g_vars.tilemap.x;
				if ((g_vars.objects_tbl[1].spr_num & 0x8000) == 0) {
					if ((uint16_t)dx > 2) {
						level_adjust_hscroll_right();
					}
				} else {
					if ((uint16_t)dx < 17) {
						level_adjust_hscroll_left();
					}
				}
			}
			g_vars.objects_tbl[1].data.p.current_anim_num = 0;
			return;
		}
		/* show idle animation */
		static const uint16_t data[] = { 16, 96, 128, 176, 256, 512 };
		const uint16_t timer = timer_get_counter() & 511;
		int offset = 0;
		while (1) {
			if (timer < data[offset]) {
				break;
			}
			++offset;
			if (timer < data[offset]) {
				const uint8_t *anim = level_update_player_anim1_num(17, 34);
				level_update_object_anim(anim);
				g_vars.objects_tbl[1].data.p.current_anim_num = 0;
				return;
			}
			++offset;
		}
	}
	const uint8_t *p = object_anim_tbl[al];
	g_vars.objects_tbl[1].data.p.anim = p;
	g_vars.objects_tbl[1].spr_num = READ_LE_UINT16(p) | ((g_vars.objects_tbl[1].data.p.hdir < 0) ? 0x8000 : 0);
	g_vars.objects_tbl[1].data.p.special_anim_num = 0;
	g_vars.objects_tbl[1].data.p.current_anim_num = 0;
}

static void level_update_player_anim_1(uint8_t al) {
	if (g_vars.player_anim_0x40_flag != 0) {
		level_update_player_anim_3_6_7(g_vars.objects_tbl[1].data.p.current_anim_num);
		return;
	}
	const int x_vel = abs(g_vars.objects_tbl[1].x_velocity);
	if (x_vel >= 64 && g_vars.player_flying_flag) {
		if (g_vars.player_runup_counter < UCHAR_MAX) {
			++g_vars.player_runup_counter;
		}
		if (g_vars.player_runup_counter == 23) {
			level_init_object_hit_from_player_pos();
		}
	}
	if (g_vars.player_moving_counter < UCHAR_MAX) {
		++g_vars.player_moving_counter;
	}
	level_update_player_hdir_x_velocity(80);
	level_update_screen_x_velocity();
	const uint8_t *p = level_update_player_anim2_num(al, al * 2);
	level_update_object_anim(p);
}

static void level_update_player_anim_2_helper(uint8_t al) {
	g_vars.level_force_x_scroll_flag = 0;
	const uint8_t value = g_vars.player_anim2_counter;
	++g_vars.player_anim2_counter;
	if (value < 9) {
		static const int8_t y_tbl[] = { -65, -51, -35, -20, -10, -5, -2, -1, 0 };
		int16_t ax = y_tbl[value];
		if (g_vars.player_flying_flag) {
			ax >>= 1;
		}
		g_vars.objects_tbl[1].data.p.y_velocity += ax;
	} else {
		level_update_player_y_velocity(192);
	}
	/* The original compares unsigned here (5F83, jc), so any leftward speed counts as "at
	 * least 48" and takes the friction branch. Jumping left and right differ because of it. */
	if ((uint16_t)g_vars.objects_tbl[1].x_velocity >= 48) {
		level_update_player_x_velocity();
	} else {
		level_update_player_hdir_x_velocity(48);
	}
	const uint8_t *p = level_update_player_anim2_num(2, 4);
	level_update_object_anim(p);
	level_update_screen_x_velocity();
	level_update_screen_x_velocity();
}

static void level_update_player_anim_2(uint8_t al) {
	if (g_vars.player_anim_0x40_flag != 0) {
		level_update_player_anim_3_6_7(g_vars.objects_tbl[1].data.p.current_anim_num);
	} else if (g_vars.player_nojump_counter != 0) {
		level_update_player_anim_0(al);
	} else {
		level_update_player_anim_2_helper(al);
	}
}

static void level_update_player_club_power() {
	if (g_vars.player_club_powerup_duration <= 48) {
		g_vars.player_club_powerup_duration += 2;
	}
}

static void level_update_player_anim_4(uint8_t al) {
	if (g_vars.player_anim_0x40_flag != 0) {
		level_update_player_anim_3_6_7(g_vars.objects_tbl[1].data.p.current_anim_num);
		return;
	}
	g_vars.player_moving_counter = 0;
	g_vars.player_action_counter = 4;
	level_update_player_club_power();
	const int x_vel = abs(g_vars.objects_tbl[1].x_velocity);
	if (x_vel > 32) {
		level_update_player_anim_0(al);
	} else {
		/* 5E89 leaves the speed in the register 637B then reads as the animation number, so
		 * the number stored is the speed's low byte and the crouch restarts whenever the
		 * speed changes. The frames shown depend on it. */
		const uint8_t num = (uint8_t)x_vel;
		level_update_player_hdir_x_velocity(32);
		if (g_vars.objects_tbl[1].data.p.current_anim_num != num) {
			g_vars.objects_tbl[1].data.p.current_anim_num = num;
			g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[al];
		}
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
	}
}

static void level_update_player_anim_5(uint8_t al) {
	if (g_vars.player_anim_0x40_flag != 0) {
		level_update_player_anim_3_6_7(g_vars.objects_tbl[1].data.p.current_anim_num);
		return;
	}
	g_vars.player_runup_counter = 0;
	g_vars.player_action_counter = 4;
	/* the club charges once a step (5EC3); upstream called it twice */
	const uint8_t *p = level_update_player_anim2_num(al, al * 2);
	level_update_object_anim(p);
	level_update_player_x_velocity();
	level_update_player_club_power();
}

static void level_update_player_anim_8(uint8_t al) {
	level_update_screen_x_velocity();
	level_update_player_x_velocity();
	/* 633A returns the new speed in ax and 5CE4 goes on to use al as the animation number:
	 * a player hit while standing still keeps the animation he had, see 4 above. */
	const uint8_t num = (uint8_t)g_vars.objects_tbl[1].x_velocity;
	if (g_vars.objects_tbl[1].data.p.current_anim_num != num) {
		g_vars.objects_tbl[1].data.p.current_anim_num = num;
		g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[al];
	}
	level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
}

static void level_update_player_anim_34(uint8_t al) {
	if (g_vars.player_runup_counter < 24) {
		level_update_player_anim_2_helper(al);
	} else {
		g_vars.player_gravity_flag = 1;
		g_vars.player_flying_counter = 24;
		g_vars.objects_tbl[1].y_pos -= 3;
		g_vars.player_runup_counter = 0;
		level_update_screen_x_velocity();
		level_update_screen_x_velocity();
	}
}

static void level_update_player_decor() {
	const int y_pos = (g_vars.objects_tbl[1].y_pos >> 4) - 1;
	const int spr_num = g_vars.objects_tbl[1].spr_num & 0x1FFF;
	int spr_h = spr_size_tbl[spr_num * 2 + 1];
	int dx = 9;
	if (g_vars.objects_tbl[1].x_velocity < 0) {
		dx = -9;
	} else if (g_vars.objects_tbl[1].x_velocity == 0) {
		dx = 0;
	}
	const int x_pos = g_vars.objects_tbl[1].x_pos >> 4;
	const int player_ypos_diff = abs((g_vars.objects_tbl[1].y_pos >> 4) - g_vars.tilemap.y);
	if (player_ypos_diff > (TILEMAP_SCREEN_H / 16)) {
		level_update_tile_type_2(0);
	} else {
		const int player_xpos_diff = abs((g_vars.objects_tbl[1].x_pos >> 4) - g_vars.tilemap.x);
		if (player_xpos_diff > (TILEMAP_SCREEN_W / 16)) {
			level_update_tile_type_2(0);
		} else if ((g_res.level.scrolling_mask & 4) != 0 && g_vars.objects_tbl[1].y_pos < (g_vars.tilemap.y << 4)) {
			level_update_tile_type_2(0);
		} else if (g_vars.objects_tbl[1].y_pos >= 0 && g_vars.objects_tbl[1].y_pos > ((g_vars.tilemap.h + 1) << 4)) {
			level_update_tile_type_2(0);
		}
	}
	/* The original builds the map offset by adding the column to a word holding the row in its
	 * high byte (5AB4, 5ADB, 5B78). A column of -1, at the level's left edge, therefore borrows
	 * from the row and lands on column 255 of the row above; OR-ing the two does not. */
	const uint16_t row_word = (uint16_t)(((y_pos & 0xFF) << 8) | ((y_pos >> 8) & 0xFF));
	g_vars.player_tile_flags = 0;
	level_update_tile0((uint16_t)(row_word + x_pos));
	if (tile0_height_override >= 0) {
		spr_h = tile0_height_override;
	}
	if (g_vars.player_tile_flags == 1) {
		if (g_vars.level_force_x_scroll_flag != 0) {
			level_player_reset();
			g_vars.player_jumping_counter = 0;
		} else {
			level_update_player_jump();
			if (g_vars.objects_tbl[1].data.p.y_velocity > 0) {
				++g_vars.player_jumping_counter;
			}
		}
	} else {
		g_vars.player_jumping_counter = 0;
	}
	if (g_vars.objects_tbl[1].y_pos <= 0) {
		return;
	}
	int pos = (uint16_t)(row_word + ((dx + g_vars.objects_tbl[1].x_pos) >> 4));
	level_update_tile1(pos);
	while (1) {
		pos -= 0x100;
		if (pos < 0) {
			break;
		}
		spr_h -= 16;
		if (spr_h <= 0) {
			break;
		}
		level_update_tile2(pos);
	}
}

static void level_update_player_flying() {
	if (!g_vars.player_flying_flag) {
		return;
	}
	if (g_vars.player_gravity_flag != 0) {
		const int x_vel = abs(g_vars.objects_tbl[1].x_velocity);
		int num = 48;
		if (x_vel <= 64) {
			++num;
			if (x_vel <= 32) {
				++num;
			}
		}
		if (g_vars.player_flying_anim_index < 3) {
			num = 51 - g_vars.player_flying_anim_index;
		}
		g_vars.objects_tbl[1].spr_num = (g_vars.objects_tbl[1].spr_num & 0x8000) | num;
	}
	const uint8_t *p = &player_flying_anim_data[14];
	if ((g_vars.input.key_up | g_vars.input.key_down) == 0 && g_vars.player_flying_anim_index != 3) {
		if (g_vars.player_flying_anim_index < 3) {
			++g_vars.player_flying_anim_index;
		} else {
			--g_vars.player_flying_anim_index;
		}
	}
	const uint16_t player_spr_num = g_vars.objects_tbl[1].spr_num;
	for (uint16_t num; (num = READ_LE_UINT16(p)) != 0; p += 6) {
		if (num != (player_spr_num & 0x1FFF)) {
			continue;
		}
		int x_delta = (int8_t)p[4];
		int spr_num = READ_LE_UINT16(p + 2);
		if (spr_num >= 121) {
			 spr_num = READ_LE_UINT16(player_flying_anim_data + g_vars.player_flying_anim_index * 2);
		}
		if (player_spr_num & 0x8000) {
			spr_num |= 0x8000;
			x_delta = -x_delta;
		}
		if (g_vars.player_runup_counter > 24 && (spr_num & 0x1FFF) < 121) {
			++spr_num;
		}
		g_vars.objects_tbl[0].spr_num = spr_num;
		g_vars.objects_tbl[0].x_pos = g_vars.objects_tbl[1].x_pos + x_delta;
		g_vars.objects_tbl[0].y_pos = g_vars.objects_tbl[1].y_pos + (int8_t)p[5];
		break;
	}
}

static void level_update_player() {
	g_vars.objects_tbl[0].spr_num = 0xFFFF;
	input_check_ctrl_alt_w();
	if (_demo_inputs) {
		if (g_vars.input.demo_offset < g_res.keyblen) {
			if (g_vars.input.demo_offset == 0) {
				if (g_res.keyb[1] == 0xFF) {
					g_vars.input.demo_offset += 2;
				}
			}
			if (g_vars.input.demo_counter == 0) {
				const uint16_t num = READ_LE_UINT16(g_res.keyb + g_vars.input.demo_offset);
				g_vars.input.demo_offset += 2;
				g_vars.input.demo_mask = num & 255;
				g_vars.input.demo_counter = num >> 8;
			} else {
				--g_vars.input.demo_counter;
			}
			g_vars.input.key_left = (g_vars.input.demo_mask & 1) != 0;
			g_vars.input.key_right = (g_vars.input.demo_mask & 2) != 0;
			g_vars.input.key_up = (g_vars.input.demo_mask & 4) != 0;
			g_vars.input.key_down = (g_vars.input.demo_mask & 8) != 0;
			g_vars.input.key_space = (g_vars.input.demo_mask & 0x10) != 0;
		} else {
			g_vars.player_death_flag = 1;
		}
	}
	g_vars.input.key_vdir = g_vars.input.key_up | g_vars.input.key_down;
	g_vars.input.key_hdir = g_vars.input.key_left | g_vars.input.key_right;
	if (g_vars.input.key_right != 0) {
		if (g_vars.input.key_left == 0) {
			if (g_vars.objects_tbl[1].data.p.hdir != 1) {
				g_vars.objects_tbl[1].data.p.hdir = 1;
				g_vars.player_update_counter = 0;
			}
		}
	} else {
		if (g_vars.input.key_left != 0) {
			if (g_vars.objects_tbl[1].data.p.hdir != -1) {
				g_vars.objects_tbl[1].data.p.hdir = -1;
				g_vars.player_update_counter = 0;
			}
		}
	}
	uint16_t mask = 0;
	mask |= g_vars.input.key_right & 1;
	mask <<= 1;
	mask |= g_vars.input.key_left & 1;
	mask <<= 1;
	mask |= (g_options.jump_button ? g_vars.input.key_jump : g_vars.input.key_up) & 1;
	mask <<= 1;
	mask |= g_vars.input.key_down & 1;
	mask <<= 1;
	mask |= g_vars.input.key_space & 1;
	if (g_vars.player_club_anim_duration != 0) {
		mask = 0;
	}
	uint8_t dl = g_vars.objects_tbl[1].hit_counter;
	g_vars.objects_tbl[0].hit_counter = dl;
	uint8_t al = player_anim_lut[mask];
	if (dl >= 22) {
		al = 8;
	}
	if (g_vars.objects_tbl[1].data.p.current_anim_num != al) {
		g_vars.player_update_counter = 0;
		g_vars.objects_tbl[1].data.p.special_anim_num = 0;
	}
	if (g_vars.player_update_counter < USHRT_MAX) {
		++g_vars.player_update_counter;
	}
	if (g_vars.player_flying_flag) {
		al += 0x20;
		if ((g_vars.player_gravity_flag &= 1) != 0) {
			if (g_vars.input.key_up) {
				if (g_vars.player_flying_anim_index == 6) {
					if (g_vars.objects_tbl[1].data.p.y_velocity > 16) {
						g_vars.player_gravity_flag |= 2;
					}
				} else {
					++g_vars.player_flying_anim_index;
				}
				if (g_vars.player_flying_counter != 0) {
					--g_vars.player_flying_counter;
					if (g_vars.player_flying_anim_index >= 4) {
						g_vars.objects_tbl[1].data.p.y_velocity = -64;
					}
					goto update_pos;
				}
			}
			if (g_vars.input.key_down) {
				if (g_vars.player_flying_counter != 0) {
					--g_vars.player_flying_counter;
				}
				goto update_pos;
			} else {
				if (g_vars.player_flying_anim_index != 0) {
					--g_vars.player_flying_anim_index;
				}
				g_vars.player_gravity_flag |= 2;
				if (g_vars.player_flying_anim_index <= 1) {
					const int x = abs(g_vars.objects_tbl[1].x_velocity >> 4);
					if (g_vars.player_flying_counter < x * 5) {
						g_vars.player_flying_counter += x;
					}
				}
				goto update_pos;
			}
		} else {
			if (g_vars.objects_tbl[1].data.p.y_velocity > 160) {
				g_vars.player_gravity_flag = 1;
			}
		}
	}
	switch (al) {
	case 0:
		level_update_player_anim_0(al);
		break;
	case 1:
		level_update_player_anim_1(al);
		break;
	case 2:
		level_update_player_anim_2(al);
		break;
	case 3:
	case 6:
	case 7:
		level_update_player_anim_3_6_7(al);
		break;
	case 4:
		level_update_player_anim_4(al);
		break;
	case 5:
		level_update_player_anim_5(al);
		break;
	case 8:
		level_update_player_anim_8(al);
		break;
	case 32:
	case 35:
	case 36:
	case 37:
	case 38:
	case 39:
		level_update_player_anim_5(al);
		break;
	case 33:
		level_update_player_anim_1(al);
		break;
	case 34:
		level_update_player_anim_34(al);
		break;
	default:
		print_warning("Unhandled anim_lut %d mask %d", al, mask);
		break;
	}
update_pos:
	{
		const int x_pos = (g_vars.objects_tbl[1].x_velocity >> 4) + g_vars.objects_tbl[1].x_pos;
		const int end_x = (g_res.level.tilemap_w + 20) << 4;
		if (end_x > x_pos && x_pos >= 8 && x_pos < 511 * 8) {
			g_vars.objects_tbl[1].x_pos = x_pos;
		}
	}
	g_vars.objects_tbl[1].y_pos += g_vars.objects_tbl[1].data.p.y_velocity >> 4;
	level_update_player_decor();
	level_update_player_flying();
	if (g_vars.player_club_powerup_duration > 0) {
		--g_vars.player_club_powerup_duration;
	}
	if (g_vars.player_club_anim_duration > 0) {
		--g_vars.player_club_anim_duration;
	}
	if (g_vars.shake_screen_counter > 0) {
		--g_vars.shake_screen_counter;
	}
	if (g_vars.restart_level_flag > 0) {
		--g_vars.restart_level_flag;
	}
	if (g_vars.player_action_counter > 0) {
		--g_vars.player_action_counter;
	}
	if (g_vars.player_bonus_letters_blinking_counter > 0) {
		--g_vars.player_bonus_letters_blinking_counter;
	}
	if (g_vars.player_hit_monster_counter > 0) {
		--g_vars.player_hit_monster_counter;
	}
}

static void level_add_object23_bones() {
	g_vars.current_bonus.x_pos = g_vars.objects_tbl[1].x_pos;
	g_vars.current_bonus.y_pos = g_vars.objects_tbl[1].y_pos - 48;
	const int count = g_vars.player_energy * 6 + g_vars.bonus_energy_counter;
	if (count != 0) {
		g_vars.player_energy = 0;
		g_vars.bonus_energy_counter = 0;
		g_vars.current_bonus.spr_num = 0x2046; /* bones */
		level_add_object23_bonus(48, -128, count);
	}
}

static void level_clear_item(struct object_t *obj) {
	struct level_item_t *item = obj->data.t.ref;
	if (item) {
		assert(item >= &g_res.level.items_tbl[0] && item < &g_res.level.items_tbl[MAX_LEVEL_ITEMS]);
		item->spr_num = 0xFFFF;
	}
}

static void level_update_player_collision() {
	struct object_t *obj_player = &g_vars.objects_tbl[1];
	/* monsters */
	if (g_vars.objects_tbl[1].hit_counter == 0) {
		for (int i = 0; i < MONSTERS_COUNT; ++i) {
			struct object_t *obj = &g_vars.objects_tbl[11 + i];
			if (obj->spr_num == 0xFFFF || (obj->spr_num & 0x2000) == 0) {
				continue;
			}
			struct level_monster_t *m = obj->data.m.ref;
			if (m->flags & 0x10) {
				continue;
			}
			if (obj->data.m.state == 0xFF) {
				continue;
			}
			if (g_options.cheats & CHEATS_NO_HIT) {
				continue;
			}
			if (!level_objects_collide(obj_player, obj)) {
				continue;
			}
			if (g_vars.player_hit_monster_counter != 0) {
				level_monster_die(obj, m, &g_vars.objects_tbl[1]);
				continue;
			}
			if (!g_vars.player_jump_monster_flag || g_vars.objects_tbl[1].data.p.y_velocity < 0) {
				play_sound(9);
				m->flags &= ~1;
				g_vars.objects_tbl[1].hit_counter = 44;
				g_vars.player_anim_0x40_flag = 0;
				g_vars.objects_tbl[1].data.p.y_velocity = -128;
				g_vars.objects_tbl[1].x_velocity = -(g_vars.objects_tbl[1].x_velocity << 2);
				g_vars.player_gravity_flag = 0;
				if (g_vars.player_flying_flag) {
					g_vars.player_flying_flag = false;
				} else {
					if ((g_options.cheats & CHEATS_UNLIMITED_ENERGY) == 0) {
						--g_vars.player_energy;
						if (g_vars.player_energy < 0) {
							level_player_die();
						}
					}
				}
				return;
			}
			if (!g_vars.player_gravity_flag) {
				/* jumping on a monster */
				play_sound(3);
				int num = obj->data.m.hit_jump_counter >> 2;
				if (num != 11) {
					obj->data.m.hit_jump_counter += 4;
					++num;
					if ((num & 1) == 0) {
						static const uint16_t data[] = { 0xFF46, 0xE0, 0xE1, 0x12D, 0x12E, 0x12F };
						level_add_object75_score(obj_player, (int16_t)data[num >> 1]);
					}
				}
				g_vars.objects_tbl[1].data.p.y_velocity = (g_options.jump_button ? g_vars.input.key_jump : g_vars.input.key_up) ? -224 : -64;
				g_vars.player_jumping_counter = 0;
				g_vars.objects_tbl[1].y_pos -= g_vars.monster.collide_y_dist;
			} else if (g_vars.objects_tbl[1].data.p.y_velocity <= 32) {
				g_vars.objects_tbl[1].data.p.y_velocity = -96;
				g_vars.player_jumping_counter = 0;
				g_vars.objects_tbl[1].y_pos -= g_vars.monster.collide_y_dist;
			} else {
				int num = (obj->data.m.hit_jump_counter) & 3;
				level_add_object75_score(obj_player, 82 + (num << 1));
				obj->spr_num |= 0x4000;
				if (num == 2) {
					obj->data.m.state = 0xFF;
					level_monster_update_anim(obj);
					m->flags &= ~8;
					obj->data.m.y_velocity = -200;
					int delta = abs(g_vars.objects_tbl[1].data.p.y_velocity);
					if (obj->x_pos <= g_vars.objects_tbl[1].x_pos) {
						delta = -delta;
					}
					obj->data.m.x_velocity = delta * 3;
				} else {
					++obj->data.m.hit_jump_counter;
					g_vars.objects_tbl[1].data.p.y_velocity = -96;
					g_vars.player_jumping_counter = 0;
					g_vars.objects_tbl[1].y_pos -= g_vars.monster.collide_y_dist;
				}
			}
			return;
		}
	}
	/* bonuses */
	for (int i = 0; i < 52; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[23 + i];
		if (obj->spr_num == 0xFFFF || (obj->spr_num & 0x2000) == 0) {
			continue;
		}
		if (obj->data.t.counter > 188) {
			continue;
		}
		if (!level_objects_collide(obj, obj_player)) {
			continue;
		}
		const int spr = obj->spr_num & 0x1FFF;
		if (spr == 229 || spr == 300 || spr == 306 || spr == 308 || spr == 310) {
			continue;   /* shots and falling things are never picked up (843B) */
		}
		g_vars.current_bonus.spr_num = obj->spr_num;
		const int num = spr - 53;
		obj->spr_num = 0xFFFF;
		if (spr == 458 || spr == 459) { /* boss projectiles: the sprite itself is 0x1CA (8463), upstream compared it after subtracting 53 and they never hit */
			if (g_options.cheats & CHEATS_UNLIMITED_ENERGY) {
				continue;
			}
			if (g_vars.player_energy < 1) {
				level_player_die();
			} else {
				play_sound(1);
				g_vars.objects_tbl[1].hit_counter = 44;
				g_vars.objects_tbl[1].data.p.special_anim_num = 0;
				g_vars.objects_tbl[1].data.p.current_anim_num = 8;
				--g_vars.player_energy;
				const uint8_t energy = g_vars.player_energy;
				g_vars.player_energy = 1;
				level_add_object23_bones();
				g_vars.player_energy = energy;
			}
		} else if (num == 226) { /* end of level semaphore */
			if (g_vars.level_num == 2) {
				g_vars.level_num = 12;
			} else if (g_vars.level_num == 13) {
				g_vars.level_num = 2;
			} else if (g_vars.level_num == 6) {
				g_vars.level_num = 14;
			} else if (g_vars.level_num == 15) {
				g_vars.level_num = 6;
			}
			g_vars.level_completed_flag = 1;
			return;
		} else if (num == 258) {
			g_vars.level_completed_flag = 0xFF; /* game completed */
			return;
		} else if (num == 228) { /* checkpoint */
			g_vars.tilemap_start_x_pos = g_vars.objects_tbl[1].x_pos;
			g_vars.tilemap_start_y_pos = g_vars.objects_tbl[1].y_pos;
			for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
				struct level_item_t *item = &g_res.level.items_tbl[i];
				if (item->spr_num == 280) {
					++item->spr_num;
				}
			}
			struct level_item_t *item = obj->data.t.ref;
			if (item) {
				assert(item >= &g_res.level.items_tbl[0] && item < &g_res.level.items_tbl[MAX_LEVEL_ITEMS]);
				item->spr_num -= 1;
			}
			return;   /* 8853 */
		} else if (num == 174) {
			play_sound(4);
			if (g_vars.player_lifes < 99) {   /* 65DD */
				++g_vars.player_lifes;
			}
			level_add_object75_score(&g_vars.objects_tbl[1], 227);
			level_clear_item(obj);
		} else if (num == 13) {
			play_sound(8);
			g_vars.player_club_type = 0;
			level_clear_item(obj);
		} else if (num == 182) {
			play_sound(8);
			g_vars.player_club_type = 1;
			level_clear_item(obj);
		} else if (num == 44) {
			play_sound(8);
			g_vars.player_club_type = 2;
			level_clear_item(obj);
		} else if (num == 224) {
			play_sound(8);
			g_vars.player_club_type = 3;
			level_clear_item(obj);
		} else if (num <= 20) {
			play_sound(8);
			level_clear_item(obj);
			++g_vars.bonus_energy_counter;
			if (g_vars.bonus_energy_counter >= 6) {
				if (g_vars.player_energy != 3) {
					++g_vars.player_energy;
					g_vars.bonus_energy_counter = 0;
					level_add_object75_score(obj, 226);
				}
			}
		} else if (num <= 44) {
			play_sound(8);
			const int index = num - 39;
			if (index >= 0 && index <= 4) {
				g_vars.player_bonus_letters_mask |= (1 << index);
				level_clear_item(obj);
			}
		} else if (num <= 50) {
			play_sound(8);
			g_vars.player_utensils_mask |= 1 << (num - 45);
			if (num == 46) { /* lighter */
				for (int j = 0; j < MAX_LEVEL_ITEMS; ++j) {
					struct level_item_t *item = &g_res.level.items_tbl[j];
					if (item->spr_num == 278) { /* end of level semaphore */
						++item->spr_num;
					}
				}
			}
			level_clear_item(obj);
		} else if (num <= 64) { /* food */
			play_sound(4);
			if (obj->data.t.y_velocity >= 128) {
				obj->data.t.y_velocity = -obj->data.t.y_velocity;
				int x = 32;
				if ((random_get_number() & 1) != 0) {
					x = -x;
					g_vars.shake_screen_counter = 7;
				}
				obj->x_velocity = x;
				obj->spr_num = g_vars.current_bonus.spr_num;
			} else {
				const int index = num - 57;
				++g_vars.level_items_count_tbl[index];
				++g_vars.level_items_total_count;
				level_add_object75_score(obj, score_spr_lut[index] + 74);
				if (obj->data.t.ref) {
					/* Picking one up counts towards what was COLLECTED. The
					 * engine incremented the level's total here instead, which
					 * left the tally reading 0% however much you gathered. */
					++g_vars.level_current_bonuses_count;
				}
			}
		} else if (num <= 74) {
			play_sound(8);
			if (!g_vars.player_flying_flag) {
				g_vars.player_flying_flag = true;
				g_vars.objects_tbl[1].data.p.current_anim_num = 0xFF;
				level_clear_item(obj);
			}
		} else if (num <= 166) {
			play_sound(8);
			if (num == 145) { /* tap: the flies scatter for 7 steps (8891), they are not removed */
				for (int i = 0; i < 20; ++i) {
					g_vars.fly_tbl[i].unk7 = 7;
				}
			}
			const int index = num - 57;
			++g_vars.level_items_count_tbl[index];
			++g_vars.level_items_total_count;
			level_add_object75_score(obj, score_spr_lut[index] + 74);
		} else if (num == 167 || num == 168) {
			play_sound(1);
			g_vars.objects_tbl[1].hit_counter = 44;
			g_vars.objects_tbl[1].data.p.special_anim_num = 0;
			g_vars.objects_tbl[1].data.p.current_anim_num = 8;
			level_add_object23_bones();
			g_vars.shake_screen_counter = 7;
			level_clear_item(obj);
			level_add_object75_score(obj, 228);
		} else if (num == 173) {
			if (g_vars.player_energy >= 3) {
				return;   /* 8533: gone all the same, and nothing after it is looked at this step */
			}
			++g_vars.player_energy;
			play_sound(4);
			level_clear_item(obj);
		} else if (num == 169) {
			play_sound(0);
			for (int i = 0; i < MONSTERS_COUNT; ++i) {
				struct object_t *mobj = &g_vars.objects_tbl[11 + i];
				if (mobj->spr_num == 0xFFFF) {
					continue;
				}
				struct level_monster_t *m = mobj->data.m.ref;
				if (m->flags & 0x10) {
					continue;
				}
				if ((mobj->spr_num & 0x2000) == 0) {
					continue;
				}
				level_monster_die(mobj, m, obj);   /* the item is the attacker here (870B) */
			}
			g_vars.shake_screen_counter = 9;
			level_clear_item(obj);
			level_add_object75_score(obj, 230);
		} else if (num == 170) { /* bomb */
			play_sound(0);
			for (int i = 0; i < MONSTERS_COUNT; ++i) {
				struct object_t *obj = &g_vars.objects_tbl[11 + i];
				if (obj->spr_num == 0xFFFF) {
					continue;
				}
				struct level_monster_t *m = obj->data.m.ref;
				if (m->flags & 0x10) {
					continue;
				}
				if ((obj->spr_num & 0x2000) == 0) {
					continue;
				}
				g_vars.current_bonus.x_pos = obj->x_pos;
				g_vars.current_bonus.y_pos = obj->y_pos;
				obj->data.m.state = 0xFF;
				obj->spr_num = 0xFFFF;
				level_add_bonuses_4x();
			}
			level_clear_item(obj);
			level_add_object75_score(obj, 231);   /* 8790 */
		} else if (num == 181) { /* light off */
			if (g_vars.light.state != 1) {
				play_sound(1);
				g_vars.light.palette_flag2 = 0;
				g_vars.light.palette_flag1 = 1;
				g_vars.light.palette_counter = 0;
				g_vars.light.state = 1;
			}
			level_clear_item(obj);
		} else if (num == 180) { /* light on */
			if (g_vars.light.state != 0) {
				g_vars.light.palette_flag1 = 0;
				g_vars.light.palette_flag2 = 1;
				g_vars.light.palette_counter = 0;
				g_vars.light.state = 0;
			}
			level_clear_item(obj);
		}
	}
}

static void level_update_objects_items() {
	struct object_t *obj = &g_vars.objects_tbl[55];
	int count = 20;
	for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
		struct level_item_t *level_item = &g_res.level.items_tbl[i];
		if (level_item->spr_num == 0xFFFF) {
			continue;
		}
		const int16_t x = (level_item->x_pos >> 4) - g_vars.tilemap.x;
		if (x < 0 || x > MAX(22, TILEMAP_SCREEN_W / 16 + 1)) {
			continue;
		}
		const int16_t y = (level_item->y_pos >> 4) - g_vars.tilemap.y;
		if (y < 0 || y > MAX(43, TILEMAP_SCREEN_H / 16 + 1)) {
			continue;
		}
		obj->x_pos = level_item->x_pos;
		int16_t dy_pos = 0;
		if ((g_vars.level_draw_counter & 1) == 0) {   /* on even steps (8985) */
			dy_pos = level_item->y_delta + 1;
			level_item->y_delta = dy_pos;
			if (dy_pos >= 4) {
				dy_pos = 1 - dy_pos;
				level_item->y_delta = dy_pos;
			}
		}
		level_item->y_pos += dy_pos;
		obj->y_pos = level_item->y_pos;
		obj->spr_num = level_item->spr_num;
		obj->data.t.ref = level_item;
		++obj;
		if (--count == 0) {
			return;
		}
	}
	do {
		obj->spr_num = 0xFFFF;
		++obj;
	} while (--count != 0);
}

static void level_draw_panel();
static void level_draw_objects();
static void level_draw_front_tiles();
static void level_draw_flies();
static void level_draw_snow();

static void level_update_gates() {
	if (g_vars.player_action_counter == 0) {
		return;
	}
	if (g_vars.player_flying_flag) {
		return;
	}
	uint16_t pos = level_get_player_tile_pos();
	for (int i = 0; i < MAX_LEVEL_GATES; ++i) {
		struct level_gate_t *gate = &g_res.level.gates_tbl[i];
		if (gate->enter_pos == pos) {   /* 532C: the crouch that armed the counter is enough, the key is not asked again */
			g_vars.objects_tbl[1].x_velocity = 0;
			g_vars.objects_tbl[1].data.p.y_velocity = 0;
			video_transition_close();
			g_vars.tilemap.scroll_dy = 0;
			const uint8_t tmp = g_res.level.tilemap_w;
			g_res.level.tilemap_w = 256 - 20;
			const uint16_t dst_pos = gate->dst_pos;
			g_vars.objects_tbl[1].x_pos = (dst_pos & 255) << 4;
			g_vars.objects_tbl[1].y_pos = (dst_pos >>  8) << 4;
			/* These loops walk the camera to the gate's target. Scrolling
			 * stops at a limit that depends on the screen height, so on a
			 * screen taller than the original's the camera can run out of
			 * room before reaching a target meant for a 176-row view, and the
			 * loop spins forever — the hang when leaving the cave. Stop as
			 * soon as a step changes nothing. */
			const uint8_t tilemap_y = gate->tilemap_pos >> 8;
			while (g_vars.tilemap.y != tilemap_y) {
				const uint8_t before = g_vars.tilemap.y;
				if (g_vars.tilemap.y > tilemap_y) {
					level_adjust_vscroll_up(16);
				} else {
					level_adjust_vscroll_down(16);
				}
				if (g_vars.tilemap.y == before) {
					break;
				}
			}
			const uint8_t tilemap_x = gate->tilemap_pos & 255;
			while (g_vars.tilemap.x != tilemap_x) {
				const uint8_t before = g_vars.tilemap.x;
				if (g_vars.tilemap.x > tilemap_x) {
					level_adjust_hscroll_left();
				} else {
					level_adjust_hscroll_right();
				}
				if (g_vars.tilemap.x == before) {
					break;
				}
			}
			g_res.level.tilemap_w = tmp;
			g_vars.tilemap_noscroll_flag = gate->scroll_flag;
			g_vars.player_action_counter = 0;
			if (g_vars.level_num == 5) {
				/* exit to boss (tree) */
				g_res.level.scrolling_mask &= 1;
				g_vars.boss_level5.unk1 = 0;
				g_vars.boss_level5.energy = 10;
				g_vars.boss_level5.state = 0;
				g_vars.boss_level5.spr103_pos = 0;
				g_vars.boss_level5.spr106_pos = 1;
				g_vars.boss_level5.unk6 = 0;
				g_vars.boss_level5.tick_counter = 110;
				g_vars.boss_level5.idle_counter = 8;
				memset(&g_vars.objects_tbl[91], 0xFF, sizeof(struct object_t) * 6);
			}
			/* 53E7: the original draws the room it arrives in once, in full, before it opens
			 * the view. That draw counts a step, moves the flies and the snow and decides
			 * which objects are on screen, so leaving it out put everything one step out. */
			level_draw_tilemap();
			level_draw_panel();
			level_update_objects_decors();
			level_update_objects_items();
			level_update_objects_monsters();
			level_draw_objects();
			level_draw_front_tiles();
			level_draw_flies();
			level_draw_snow();
			video_transition_open();
			g_sys.render_clear_sprites();   /* this step's own draw follows */
			break;
		}
	}
}

static void level_update_columns() {
	const uint16_t player_pos = level_get_player_tile_pos();
	for (int i = 0; i < MAX_LEVEL_COLUMNS; ++i) {
		struct level_column_t *column = &g_res.level.columns_tbl[i];
		uint16_t pos = column->trigger_pos;
		if (pos == 0xFFFF) {
			continue;
		}
		if (pos != 0xFFFE) {
			/* 541C..5423, unsigned: the player has to be on the trigger or up to eight tiles
			 * past it. Signed, as upstream had it, every column ahead of the player was already
			 * rising when the level began. */
			const uint16_t x = (uint16_t)(player_pos - pos);
			if (x <= 8) {
				column->trigger_pos = 0xFFFE;
				g_vars.shake_screen_counter = 7;
			}
			continue;
		}
		g_vars.shake_screen_counter = 7;
		if ((g_vars.level_draw_counter & 3) != 0) {
			continue;
		}
		/* scroll the column up */
		pos = column->tilemap_pos - 0x100;
		for (int y = 0; y < column->h; ++y) {
			for (int x = 0; x < column->w; ++x) {
				g_res.leveldat[pos + x] = g_res.leveldat[pos + 0x100 + x];
				level_tile_replaced(pos + x);   /* 5463 */
			}
			pos += 0x100;
		}
		column->tilemap_pos -= 0x100;
		const uint16_t offset = column->tiles_offset_buf;
		for (int x = 0; x < column->w; ++x) {
			g_res.leveldat[pos + x] = g_vars.columns_tiles_buf[offset + x];
			level_tile_replaced(pos + x);
		}
		column->tiles_offset_buf -= column->w;
		--column->y_target;
		if (column->y_target == 0) {
			column->trigger_pos = 0xFFFF;
		}
	}
}

static void level_draw_front_tile(uint8_t tile_num, int x, int y) {
	const int num = g_res.level.front_tiles_lut[tile_num];
	assert(num < (g_res.frontlen / 128));
	g_sys.render_add_sprite(RENDER_SPR_FG, num, x * 16 - g_vars.tilemap.scroll_dx, y * 16 - g_vars.tilemap.scroll_dy, 0);
}

static void level_draw_front_tiles() {
	if ((g_vars.tile_attr2_flags & 0x40) == 0) { /* no front tiles */
		return;
	}
	uint16_t offset = (g_vars.tilemap.y << 8) | g_vars.tilemap.x;
	for (int y = 0; y < ((TILEMAP_SCREEN_H + 15) / 16) + 1; ++y) {
		for (int x = 0; x < ((TILEMAP_SCREEN_W + 15) / 16) + 1; ++x) {
			const uint8_t tile_num = level_get_tile(offset + x);
			if (g_res.level.tile_attributes2[tile_num] & 0x40) {
				level_draw_front_tile(tile_num, x, y);
			}
		}
		offset += 256;
	}
}

static void level_clear_items_spr_num_tbl() {
	memset(g_vars.level_items_count_tbl, 0, sizeof(g_vars.level_items_count_tbl));
	g_vars.level_items_total_count = 0;
}

static bool level_update_objects_anim() {
	if (g_vars.level_completed_flag != 0 || g_vars.restart_level_flag == 1 || g_vars.player_death_flag != 0) {
		/* the animations below keep their state on the C stack, a state cannot be saved in them */
		savestate_set_context(SAVESTATE_MODAL);
	}
	if (g_vars.level_completed_flag == 1) {
		if (g_vars.level_num < 10) {
			level_completed_bonuses_animation();
		}
		++g_vars.level_num;
		level_reset();
		return false;
	} else if (g_vars.level_completed_flag & 0x80) {
		if (g_vars.level_num < 10) {
			g_vars.level_num = next_level_tbl[g_vars.level_num];
		} else {
			int num = 0;
			while (next_level_tbl[num] != g_vars.level_num) {
				++num;
			}
			g_vars.level_num = num;
			if (num < 10) {
				level_completed_bonuses_animation();
			} else {
				++g_vars.level_num;
			}
		}
		level_reset();
		return false;
	} else if (g_vars.restart_level_flag == 1) {
		level_player_death_animation();
		if (g_vars.player_death_flag == 0) {
			uint16_t spr_num_tbl[MAX_LEVEL_ITEMS];
			for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
				spr_num_tbl[i] = g_res.level.items_tbl[i].spr_num;
			}
			for (int i = 0; i < MAX_LEVEL_BONUSES; ++i) {
				g_vars.level_bonuses_count_tbl[i] = (g_res.level.bonuses_tbl[i].pos != 0xFFFF) ? 1 : 0;
			}
			level_reset();
			g_vars.objects_tbl[1].x_pos = g_vars.tilemap_start_x_pos;
			g_vars.objects_tbl[1].y_pos = g_vars.tilemap_start_y_pos;
			level_init_tilemap();
			for (int i = 0; i < MAX_LEVEL_ITEMS; ++i) {
				const uint16_t spr_num = spr_num_tbl[i];
				/* 4FC9: the test is on the item as the level file has it, low byte only. Those
				 * kinds come back after a death; the rest stay as the player left them. */
				const uint8_t num = (g_res.level.items_tbl[i].spr_num - 53) & 0xFF;
				if (num == 13 || num == 44 || num == 65 || num == 169 || num == 170 || num == 182 || num == 224) {
					continue;
				}
				g_res.level.items_tbl[i].spr_num = spr_num;
			}
			for (int i = 0; i < MAX_LEVEL_BONUSES; ++i) {
				if (g_vars.level_bonuses_count_tbl[i] == 0) {
					g_res.level.bonuses_tbl[i].pos = 0xFFFF;
				}
			}
			level_clear_items_spr_num_tbl();
			return true;
		}
	} else if (g_vars.player_death_flag == 1) {
		level_player_death_animation();
	} else if (g_vars.player_death_flag == 0xFF) {
		do_theend_screen();
		g_vars.game_over_flag = true;
		return false;
	} else {
		return true;
	}
	input_check_ctrl_alt_e();
	play_music(17);
	if (!g_res.dos_demo) {
		do_gameover_screen();
	}
	g_vars.objects_tbl[1].spr_num = 13;
	g_vars.level_num = 0;
	g_vars.score = 0;
	g_vars.score_extra_life = 0;
	level_clear_items_spr_num_tbl();
	/* The game is over. Without saying so, the level loop compares the level
	 * it just played against the reset one, sees a difference and starts
	 * playing again — keeping the club, the lives and the bonus letters the
	 * lost game had earned. */
	g_vars.game_over_flag = true;
	return false;
}

static void level_clear_panel() {
	g_vars.panel.score = 0xFFFFFFFF;
	g_vars.panel.lifes = 0xFF;
	g_vars.panel.energy = 0xFF;
	g_vars.panel.bonus_letters_mask = 0xFF;
	const uint8_t *src = g_res.allfonts + 41 * 48;
	video_draw_panel(src);
}

static void level_draw_panel() {
	const uint8_t *src = g_res.allfonts + 41 * 48;
	video_draw_panel(src);
	if (g_vars.player_lifes != g_vars.panel.lifes || _redraw_panel) {
		g_vars.panel.lifes = g_vars.player_lifes;
		video_draw_panel_number(0x1CED, MIN(g_vars.panel.lifes, 9));
	}
	if (g_vars.score != g_vars.panel.score || _redraw_panel) {
		g_vars.panel.score = g_vars.score;
		const int score_digits = _score_8_digits ? 8 : 7;
		const int offset = _score_8_digits ? 0x1CF0 : 0x1CF1;
		int score = g_vars.score * 10;
		for (int i = 0; i < score_digits; ++i) {
			const int digit = score % 10;
			score /= 10;
			video_draw_panel_number(offset + (score_digits - 1 - i) * 16 / 8, digit);
		}
	}
	if (g_vars.player_energy != g_vars.panel.energy || _redraw_panel) {
		g_vars.panel.energy = g_vars.player_energy;
		for (int i = 0; i < g_vars.player_energy; ++i) {
			video_draw_panel_number(0x1D01 + i * 16 / 8, 10);
		}
		if (g_vars.player_energy > 3) {
			video_draw_panel_number(0x1D01 + 3 * 16 / 8, 11);
		}
	}
	uint8_t mask;
	if (g_vars.player_bonus_letters_blinking_counter != 0) {
		g_vars.panel.bonus_letters_mask = 0xFF;
		mask = 0x1F;
		if ((g_vars.level_draw_counter & 1) == 0) {
			mask = 0;
		}
	} else {
		mask = g_vars.player_bonus_letters_mask;
		if (g_vars.player_bonus_letters_mask != g_vars.panel.bonus_letters_mask) {
			g_vars.panel.bonus_letters_mask = g_vars.player_bonus_letters_mask;
		}
	}
	static const uint16_t panel_bonus_letters_pos_tbl[] = { 0x1C91, 0x1BF2, 0x1CE3, 0x1C6C, 0x1C1D };
	for (int i = 0; i < 5; ++i) {
		if ((mask & (1 << i)) != 0) {
			video_draw_panel_number(panel_bonus_letters_pos_tbl[i], 12 + i);
		}
	}
}

static void level_update_panel() {
	const int count = (g_vars.score / 25000) - g_vars.score_extra_life;
	if (count != 0) {
		g_vars.score_extra_life += count;
		g_vars.player_lifes += count;
		level_add_object75_score(&g_vars.objects_tbl[1], 227);
	}
	level_draw_panel();
}

static void level_update_light_palette() {
	if ((g_vars.light.palette_flag1 | g_vars.light.palette_flag2) != 0) {
		++g_vars.light.palette_counter;
		uint8_t palette[16 * 3];
		const uint8_t *src_pal = palettes_tbl[g_vars.level_num];
		const uint8_t *dst_pal = light_palette_data;
		bool changed = false;
		if (g_vars.light.palette_flag2 != 0) {
			SWAP(src_pal, dst_pal);
		}
		for (int i = 0; i < 16 * 3; ++i) {
			int diff = src_pal[i] - dst_pal[i];
			int step = g_vars.light.palette_counter;
			if (diff < 0) {
				diff = -diff;
				step = -step;
			}
			if (diff <= g_vars.light.palette_counter) {
				palette[i] = dst_pal[i];
			} else {
				palette[i] = src_pal[i] - step;
				changed = true;
			}
		}
		if (!changed) {
			g_vars.light.palette_flag1 = 0;
			g_vars.light.palette_flag2 = 0;
		}
		g_sys.set_screen_palette(palette, 0, 16, 6);
	}
}

/* Select pauses a level. The DOS game has no pause; a handheld needs one. The step loop simply
 * stops here, so nothing in the game's state knows it happened. A save request is still served
 * (the level is at its safe point), a load ends the pause and takes the normal path. */
/* the platform shows the frozen frame its own way and keeps the sound quiet meanwhile */
extern void plat_pause_show(void);
extern void plat_pause_hide(void);

static void level_pause_check() {
	static bool select_was_down;
	const bool down = g_sys.input.digit2;
	const bool pressed = down && !select_was_down;
	select_was_down = down;
	if (!pressed) {
		return;
	}
	plat_pause_show();
	bool released = false;
	while (!g_sys.input.quit) {
		g_sys.sleep(20);
		g_sys.process_events();
		const int req = plat_savestate_poll();
		if (req == 2) {
			break;
		}
		if (req == 1) {
			savestate_service_level();
		}
		if (!g_sys.input.digit2) {
			released = true;
		} else if (released) {
			break;
		}
	}
	select_was_down = g_sys.input.digit2;
	plat_pause_hide();
	g_vars.timestamp = g_sys.get_timestamp();
}

static void level_wait() {
	update_input();
	/* The original waits for three ticks of its 72.8 Hz timer (1193182 / 0x4000) between
	 * steps: 41.194 ms, 24.3 steps a second. Measured on the original; upstream had 30. */
	static uint32_t frac;
	frac += 194;
	const int period = 41 + frac / 1000;
	frac %= 1000;
	const uint32_t target = g_vars.timestamp + period;
	const int diff = (int)(target - g_sys.get_timestamp());
	if (diff > 0) {
		g_sys.sleep(diff);
		g_vars.timestamp = target;
	} else {
		/* late, as a slow PC would be: carry on from now rather than catching up */
		g_vars.timestamp = g_sys.get_timestamp();
	}
}

#ifdef P2_TRACE
extern void trace_step(void);   /* tests: one record per game step (verify/blues_trace.c) */
#endif

static void level_sync() {
#ifdef P2_TRACE
	trace_step();
#endif
	g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
	g_sys.update_screen();
	/* Here, while the frame's sprites are still queued: the pause picture is this frame again.
	 * It reads the buttons as the previous step saw them, one step late. */
	level_pause_check();
	g_sys.render_clear_sprites();
	level_wait();
}

/* Mirrors the original's loop at 269A. Bit 0x2000 of spr_num means "was on screen this step" and
 * the collision code reads it, so it has to be exact: cleared for every live object first, set
 * again when the sprite passes the original's clipping, and set even on the steps a blinking
 * sprite is not painted. The vertical position includes the sprite's own y offset, which
 * upstream left out: 22 sprites sat a few pixels off. */
static void level_draw_objects() {
	++g_vars.level_draw_counter;
	for (int i = OBJECTS_COUNT - 1; i >= 0; --i) {
		struct object_t *obj = &g_vars.objects_tbl[i];
		if (obj->spr_num == 0xFFFF) {
			continue;
		}
		obj->spr_num &= ~0x2000;
		if (obj->hit_counter != 0) {
			--obj->hit_counter;
		}
		const bool blink = obj->hit_counter != 0 && (g_vars.level_draw_counter & 3) != 0;
		const int spr_num = obj->spr_num & 0x1FFF;
		const bool spr_hflip = (obj->spr_num & 0x8000) != 0;
		const int spr_w = spr_size_tbl[2 * spr_num];
		const int spr_h = spr_size_tbl[2 * spr_num + 1];
		int x_offs = spr_offs_tbl[2 * spr_num];
		if (spr_hflip) {
			x_offs = (uint8_t)(spr_w - x_offs);
		}
		int spr_x_pos = obj->x_pos - (int8_t)x_offs;
		/* spr_offs_tbl holds the anchor's distance from the sprite's top (height minus the
		 * original's signed y offset), so this is the bottom edge the original computes */
		int spr_y_pos = obj->y_pos - spr_offs_tbl[2 * spr_num + 1] + spr_h;
		if (spr_num != 309) { /* 309 is placed in screen coordinates */
			spr_x_pos -= (g_vars.tilemap.x << 4) + g_vars.tilemap.scroll_dx;
			if (spr_x_pos >= TILEMAP_SCREEN_W || spr_x_pos + spr_w < 0) {
				continue;
			}
			spr_y_pos -= (g_vars.tilemap.y << 4) + (uint8_t)g_vars.tilemap.scroll_dy;   /* 2770: an unsigned byte, so a camera left at -4 hides everything */
			if (spr_y_pos + g_vars.shake_screen_voffset <= 0) {
				continue;
			}
		}
		spr_y_pos -= spr_h;
		if (spr_y_pos + g_vars.shake_screen_voffset >= TILEMAP_SCREEN_H) {
			continue;
		}
		obj->spr_num |= 0x2000;
		obj->spr_num &= ~0x4000;
		if (!blink) {
			video_draw_sprite(spr_num, spr_x_pos, spr_y_pos, spr_hflip);
		}
	}
}

static void level_draw_orbs() {
	for (int i = 0; i < 20; ++i) {
		struct orb_t *p = &g_vars.orb_tbl[i];
		if (p->x_pos == 0xFFFF) {
			continue;
		}

		const int rx = ((int8_t)cos_tbl[p->index_tbl]) >> 2;
		p->x_pos += (rx * p->radius) >> 4;

		const int ry = ((int8_t)sin_tbl[p->index_tbl]) >> 2;
		p->y_pos += (ry * p->radius) >> 4;

		const int y_pos = p->y_pos - g_vars.tilemap.scroll_dy - (g_vars.tilemap.y << 4);
		if (y_pos >= 0 && y_pos < TILEMAP_SCREEN_H) {
			const int x_pos = p->x_pos - g_vars.tilemap.scroll_dx - (g_vars.tilemap.x << 4);
			if (x_pos >= 0 && x_pos < TILEMAP_SCREEN_W) {
				video_put_pixel(x_pos, y_pos, 15);
			}
		}
		p->x_pos = 0xFFFF;
	}
}

/* 54BB. A fly keeps its heading for 3 to 10 steps and only then draws new numbers; upstream
 * drew them every step for every fly, which pulled the game's random sequence away from the
 * original's as soon as a level had flies in it. */
static void level_draw_flies() {
	for (int i = 0; i < 20; ++i) {
		struct fly_t *p = &g_vars.fly_tbl[i];
		if (p->x_pos == _undefined) {
			continue;
		}
		--p->unk6;
		if (p->unk6 & 0x80) {
			p->unk6 = (random_get_number2() & 7) + 3;
			int8_t x_vel = random_get_number() & 15;
			if (g_vars.objects_tbl[1].x_pos < ((int16_t)p->x_pos >> 3)) {
				x_vel = -x_vel;
			}
			if (p->unk7 & 7) {
				x_vel = -x_vel;
			}
			int8_t y_vel = random_get_number() & 15;
			if (g_vars.objects_tbl[1].y_pos < ((int16_t)p->y_pos >> 3) + 32) {
				y_vel = -y_vel;
			}
			if (p->unk7 & 7) {
				y_vel = -y_vel;
			}
			int8_t dx = random_get_number2() & 31;
			if (x_vel < 0) {
				dx = -dx;
			}
			p->x_delta = dx;
			int dy = 2;
			if (x_vel != 0) {
				dy = ((abs(y_vel) << 3) / abs(x_vel)) & 0xFF;
			}
			if (dy >= 32) {
				dy = 32;
			}
			if (y_vel < 0) {
				dy = -dy;
			}
			p->y_delta = dy;
			if ((g_vars.level_draw_counter & 15) == 0 && (p->unk7 & 7) != 0) {
				--p->unk7;
			}
		}
		const int x = (int16_t)p->x_pos + p->x_delta;
		if (x >= -32768 && x <= 32767) {   /* 5589: a step that would overflow is not taken */
			p->x_pos = x;
		}
		p->y_pos += p->y_delta;
		const uint16_t y_pos = ((int16_t)p->y_pos >> 3) - (g_vars.tilemap.y << 4);
		if (y_pos >= 176) {
			continue;
		}
		const uint16_t x_pos = ((int16_t)p->x_pos >> 3) - (g_vars.tilemap.x << 4);
		if (x_pos >= 320) {
			continue;
		}
		video_put_pixel(x_pos, y_pos, (p->unk6 & 1) ? 15 : 14);
	}
}

static void level_draw_snow() {
	++g_vars.snow.counter;
	if ((g_vars.level_draw_counter & 3) == 0) {
		const uint16_t *p = g_vars.snow.pattern;
		if (p[0] != 0xFFFF) {
			if (p[0] < g_vars.snow.counter) {
				g_vars.snow.value += (int16_t)p[1];
				if (p[3] < g_vars.snow.counter) {
					g_vars.snow.pattern += 3;   /* 392A: on to the next entry of the pattern; upstream bumped the clock instead and the storm never changed */
				}
			}
			/* 392F: between nothing and this entry's ceiling */
			if ((int16_t)g_vars.snow.value < 0) {
				g_vars.snow.value = 0;
			}
			g_vars.snow.value = MIN(g_vars.snow.value, (int16_t)p[2]);
		}
	}
	if (g_vars.snow.value == 0) {
		return;
	}
	const int half = g_vars.snow.value >> 1;
	uint16_t *p = g_vars.snow.random_tbl;
	for (int i = 0; i < g_vars.snow.value; ++i) {
		p[i] += 79;
		uint8_t al = p[i];
		uint8_t cl = ((al << 1) | (al >> 7)) & 3;
		uint16_t pos = (p[i] - g_vars.tilemap.x) & 0x1FFF;
		if (pos >= 7000) {
			pos -= 7000;
			p[i] = pos;
		}
		const int y_pos = (pos / 40);
		const int x_pos = (pos % 40) * 8 + cl * 2;
		video_put_pixel(x_pos, y_pos, 15);
		if ((g_vars.snow.value - i) > half) {
			video_put_pixel(x_pos, y_pos + 1, 15);
		}
	}
	const uint8_t num = random_get_number();
	const uint8_t hi = random_get_number();
	const uint8_t lo = random_get_number();
	g_vars.snow.random_tbl[num] = (hi << 8) | lo;
}

static void level_update_player_bonuses() {
	if (g_vars.player_bonus_letters_mask == 0x1F) { /* found the 5 bonuses */
		g_vars.current_bonus.x_pos = g_vars.objects_tbl[1].x_pos;
		g_vars.current_bonus.y_pos = g_vars.objects_tbl[1].y_pos - 112;
		g_vars.current_bonus.spr_num = 110;
		level_add_object23_bonus(0, 0, 1);
		g_vars.player_bonus_letters_mask = 0;
		g_vars.player_bonus_letters_blinking_counter = 44; /* blink the letters in the panel */
	} else if ((g_vars.player_utensils_mask & 0x38) == 0x38) {
		g_vars.player_utensils_mask &= ~0x38;
		g_vars.player_hit_monster_counter = 660;
	}
}

static void level_shake_screen() {
	if (g_vars.shake_screen_counter < 1) {
		return;
	} else if (g_vars.shake_screen_counter == 1) {
		g_vars.shake_screen_voffset = 0;
	} else if ((g_vars.level_draw_counter & 1) == 0) {
		g_vars.shake_screen_voffset = 0;
	} else {
		if (g_vars.objects_tbl[1].data.p.current_anim_num != 5 && g_vars.objects_tbl[1].data.p.current_anim_num != 32) {
			g_vars.objects_tbl[1].y_pos -= 3;   /* 4C44; upstream had 12, a visible hop on every shake */
		}
		++g_vars.shake_screen_counter;
		g_vars.shake_screen_voffset = g_vars.shake_screen_counter;
	}
	g_sys.shake_screen(0, g_vars.shake_screen_voffset);
}

static void level_player_death_animation() {
	play_sound(7);
	g_vars.objects_tbl[1].hit_counter = 0;
	g_vars.objects_tbl[1].spr_num = 33;
	g_vars.objects_tbl[1].data.p.y_velocity = 15;
	g_vars.objects_tbl[1].x_velocity = (g_vars.objects_tbl[1].x_pos < ((g_vars.tilemap.x + 10) << 4)) ? 5 : -5;
	for (int i = 0; i < 60; ++i) {
		g_vars.objects_tbl[0].spr_num = 0xFFFF;
		level_update_objects_hit_animation();
		level_update_objects_monsters();
		level_update_objects_club_projectiles();
		level_update_objects_bonuses();
		level_update_objects_bonus_scores();
		level_update_tilemap();
		level_draw_panel();
		level_draw_orbs();
		level_draw_objects();
		level_draw_front_tiles();
		level_draw_flies();
		level_draw_snow();
		level_sync();
		g_vars.objects_tbl[1].x_pos += g_vars.objects_tbl[1].x_velocity;
		const int y_velocity = MAX(g_vars.objects_tbl[1].data.p.y_velocity - 1, -16);
		g_vars.objects_tbl[1].y_pos -= y_velocity;
		g_vars.objects_tbl[1].data.p.y_velocity = y_velocity;
	}
	video_transition_close();
}

static void level_completed_bonuses_animation_draw_score() {
	const int score_digits = _score_8_digits ? 8 : 7;
	video_draw_string2(0x230, "SCORE");
	int score = g_vars.score * 10;
	for (int i = 0; i < score_digits; ++i) {
		const int digit = score % 10;
		score /= 10;
		video_draw_number(0x23C + (score_digits - 1 - i) * 16 / 8, digit);
	}
	if (g_res.dos_demo) {
		return;
	}
	video_draw_string2(0x410, "LEVEL COMPLETED");
	/* The original: percent = (collected & 0xff) * 100 / total, and zero when
	 * there is nothing to collect. The mask is its own quirk, kept so a level
	 * with more than 255 pickups reads the same as it does there. */
	int percentage = 0;
	const int total = g_vars.level_complete_secrets_count + g_vars.level_complete_bonuses_count;
	if (total != 0) {
		const int current = g_vars.level_current_secrets_count + g_vars.level_current_bonuses_count;
		percentage = ((current & 0xFF) * 100) / total;
	}
	for (int i = 0; i < 3; ++i) {
		const int digit = percentage % 10;
		percentage /= 10;
		video_draw_number(0x430 + (2 - i) * 16 / 8, digit);
		if (percentage == 0) {
			break;
		}
	}
	video_draw_character_spr(0x436, 0x1A);
}

static void level_completed_bonuses_animation_fixup_object4_spr_num() {
	if (g_vars.level_draw_counter & 3) {
		return;
	}
	int spr_num = (g_vars.objects_tbl[4].spr_num & 0x1FFF) + 1;
	if (spr_num >= 110) {
		spr_num = 104;
	}
	g_vars.objects_tbl[4].spr_num = spr_num;
}

/* 44FD + 44C1: show the page and wait for one vertical retrace of the 70 Hz screen. The tally
 * of collected items at the end of a level is paced by this and not by the game's step
 * timer, so it runs three times faster than play; upstream ran it at the step rate. */
static void level_sync_retrace() {
	g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
	g_sys.update_screen();
	g_sys.render_clear_sprites();
	update_input();
	static uint32_t frac;
	frac += 286;
	const int period = 14 + frac / 1000;
	frac %= 1000;
	const uint32_t target = g_vars.timestamp + period;
	const int diff = (int)(target - g_sys.get_timestamp());
	if (diff > 0) {
		g_sys.sleep(diff);
		g_vars.timestamp = target;
	} else {
		g_vars.timestamp = g_sys.get_timestamp();
	}
}

static int level_completed_bonuses_animation_helper() {
	int bp;
	do {
		bp = 0;   /* 4E47: the count is of the last pass only */
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
		video_clear();
		level_completed_bonuses_animation_fixup_object4_spr_num();
		level_completed_bonuses_animation_draw_score();
		level_draw_objects();
		level_sync_retrace();
		for (int i = 0; i < 20; ++i) {
			struct object_t *obj = &g_vars.objects_tbl[55 + i];
			if (obj->spr_num == 0xFFFF) {
				continue;
			}
			int y_velocity = obj->data.t.y_velocity;
			if (y_velocity < 128) {
				y_velocity += 8;
				obj->data.t.y_velocity = y_velocity;
			}
			obj->y_pos += y_velocity >> 4;
			++bp;
			if (obj->y_pos >= 145) {
				const int spr_num = obj->spr_num & 0x1FFF;
				g_vars.score += score_tbl[score_spr_lut[spr_num - 110]];
				obj->spr_num = 0xFFFF;
				play_sound(8);
			}
		}
	} while ((g_vars.level_draw_counter & 7) != 0);
	return bp;
}

static void level_completed_bonuses_animation() {
	video_set_sprite_pos_flags(1); /* center */
	if (g_vars.light.state != 0) {
		g_vars.light.palette_flag1 = 0;
		g_vars.light.palette_flag2 = 1;
		g_vars.light.palette_counter = 0;
	}
	/* 316C: everything but the player leaves the stage. Upstream kept the level's items and
	 * monsters, and those in view were drawn over the tally. */
	for (int i = 2; i < OBJECTS_COUNT; ++i) {
		g_vars.objects_tbl[i].spr_num = 0xFFFF;
	}
	play_music(15);
	g_vars.objects_tbl[1].y_pos -= g_vars.tilemap.y << 4;
	g_vars.objects_tbl[1].x_pos -= g_vars.tilemap.x << 4;
	g_vars.tilemap.y = 0;
	g_vars.tilemap.x = 0;
	g_vars.objects_tbl[1].data.p.hdir = 0;
	g_vars.objects_tbl[1].x_velocity = 0;
	level_completed_bonuses_animation_draw_score();
	g_vars.player_flying_flag = false;
	g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[1];
	while (1) {
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);

		bool flag = false;

		int x_pos = 60;
		int x_offs = 2;
		const int dx = g_vars.objects_tbl[1].x_pos - x_pos;
		if (dx < 0) {
			x_offs = -x_offs;
		}
		if ((uint16_t)dx >= 2) {   /* 4D3D is an unsigned compare: from the left he walks too, upstream jumped him there */
			x_pos = g_vars.objects_tbl[1].x_pos - x_offs;
			flag = true;
		}
		g_vars.objects_tbl[1].x_pos = x_pos;

		int y_pos = 175;
		int y_offs = 2;
		const int dy = g_vars.objects_tbl[1].y_pos - y_pos;
		if (dy < 0) {
			y_offs = -y_offs;
		}
		if ((uint16_t)dy >= 2) {
			y_pos = g_vars.objects_tbl[1].y_pos - y_offs;
			flag = true;
		}
		g_vars.objects_tbl[1].y_pos = y_pos;

		video_clear();
		level_completed_bonuses_animation_draw_score();
		level_draw_objects();
		level_sync();
		if (g_sys.input.quit) {
			return;
		}
		if (!flag) {
			break;
		}
	}
	g_vars.objects_tbl[2].x_pos = 360;
	g_vars.objects_tbl[2].y_pos = 175;
	g_vars.objects_tbl[2].spr_num = 100;
	g_vars.objects_tbl[3].x_pos = 360;
	g_vars.objects_tbl[3].y_pos = 148;
	g_vars.objects_tbl[3].spr_num = 98;
	g_vars.objects_tbl[4].x_pos = 360;
	g_vars.objects_tbl[4].y_pos = 155;
	g_vars.objects_tbl[4].spr_num = 104;
	do {
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
		video_clear();
		level_completed_bonuses_animation_fixup_object4_spr_num();
		level_completed_bonuses_animation_draw_score();
		level_draw_objects();
		level_sync();
		if (g_sys.input.quit) {
			return;
		}
		g_vars.objects_tbl[2].x_pos -= 3;
		g_vars.objects_tbl[3].x_pos -= 3;
		g_vars.objects_tbl[4].x_pos -= 3;
	} while (g_vars.objects_tbl[2].x_pos > 155);
	if (g_vars.level_items_total_count != 0) {
		g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[18];
		g_vars.objects_tbl[1].x_velocity = 64;
		g_vars.objects_tbl[1].x_friction = 2;
		while (1) {
			level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
			video_clear();
			level_completed_bonuses_animation_fixup_object4_spr_num();
			level_completed_bonuses_animation_draw_score();
			level_draw_objects();
			level_sync();
			if (g_sys.input.quit) {
				return;
			}
			level_update_player_x_velocity();
			const int x_velocity = g_vars.objects_tbl[1].x_velocity >> 4;
			g_vars.objects_tbl[1].x_pos += x_velocity;
			if (x_velocity == 0) {
				break;
			}
		}
		g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[17];
		uint16_t di = 0;
		uint16_t bp = level_completed_bonuses_animation_helper();
		uint8_t al = 0;
		while (!g_sys.input.quit) {
			if (di >= 113) {
				di = 0;
			}
			if (g_vars.level_items_count_tbl[di] != 0) {
				for (int i = 0; i < 20; ++i) {
					struct object_t *obj = &g_vars.objects_tbl[55 + i];
					if (obj->spr_num == 0xFFFF) {
						obj->spr_num = 110 + di;
						obj->x_pos = 155;
						obj->y_pos = 0;
						obj->data.t.y_velocity = 0;
						--g_vars.level_items_count_tbl[di];
						++di;
						break;
					}
				}
				bp = level_completed_bonuses_animation_helper();
				al = 0;
				continue;
			}
			++al;
			if (al < 113) {
				++di;
			} else {
				if (bp == 0) {
					break;
				}
				bp = level_completed_bonuses_animation_helper();
				al = 0;
			}
		}
	}
	g_sys.sleep(28);   /* 4EFC: two retraces */
	g_vars.timestamp = g_sys.get_timestamp();
	g_vars.objects_tbl[1].data.p.anim = object_anim_tbl[1];
	do {
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
		video_clear();
		level_completed_bonuses_animation_fixup_object4_spr_num();
		level_completed_bonuses_animation_draw_score();
		level_draw_objects();
		level_sync();
		if (g_sys.input.quit) {
			return;
		}
		g_vars.objects_tbl[2].x_pos -= 2;
		g_vars.objects_tbl[3].x_pos -= 2;
		g_vars.objects_tbl[4].x_pos -= 2;
		if (g_vars.objects_tbl[4].x_pos < 0) {
			g_vars.objects_tbl[1].x_pos += 3;
		} else {
			g_vars.objects_tbl[1].x_pos += 2;
		}
	} while (g_vars.objects_tbl[2].x_pos > -52);
	video_set_sprite_pos_flags(0);
}

static void update_object_demo_animation(struct object_t *obj) {
	const uint8_t *p = obj->data.m.anim;
	int16_t num = READ_LE_UINT16(p);
	if (num < 0) {
		p += num;
		num = READ_LE_UINT16(p);
	}
	int spr_num = (num & 0x1FFF) + g_res.spr_monsters_offset;
	if (obj->data.m.x_velocity < 0) {
		spr_num |= 0x8000;
	}
	obj->spr_num = spr_num;
	obj->data.m.anim = p + 2;
}

void do_demo_animation() {
	memset(&g_vars.objects_tbl[0], 0, sizeof(struct object_t) * OBJECTS_COUNT);
	for (int i = 0; i < OBJECTS_COUNT; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[i];
		obj->spr_num = 0xFFFF;
	}
	video_load_sprites();
	g_vars.tilemap.x = g_vars.tilemap.scroll_dx = 0;
	g_vars.tilemap.y = g_vars.tilemap.scroll_dy = 0;
	g_vars.objects_tbl[1].x_pos = 0;
	g_vars.objects_tbl[1].y_pos = 169;
	g_vars.objects_tbl[1].data.p.hdir = 0;
	g_vars.objects_tbl[1].x_velocity = 0;
	g_vars.objects_tbl[1].data.p.anim = demo_anim_data;
	g_vars.objects_tbl[2].x_pos = 48;
	g_vars.objects_tbl[2].y_pos = 169;
	g_vars.objects_tbl[2].data.m.x_velocity = 0;
	g_vars.objects_tbl[2].data.m.y_velocity = 0;
	g_vars.objects_tbl[2].data.m.anim = &monster_anim_tbl[0x2EA];
	g_vars.player_flying_flag = false;
	int counter = 0;
	do {
		++counter;
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
		update_object_demo_animation(&g_vars.objects_tbl[2]);
		level_draw_objects();
		level_sync();
		if (g_sys.input.quit) {
			return;
		}
		int dx = 5;
		g_vars.objects_tbl[1].x_pos += dx;
		if ((counter & 3) == 0) {
			--dx;
		}
		g_vars.objects_tbl[2].x_pos += dx;
	} while ((g_vars.objects_tbl[1].spr_num & 0x2000) != 0);
	g_vars.objects_tbl[1].data.p.hdir = -1;
	g_vars.objects_tbl[2].data.m.x_velocity = -1;
	g_vars.objects_tbl[2].data.m.y_velocity = 0;
	for (int i = 1; i < 3; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[2 + i];
		*obj = g_vars.objects_tbl[2];
	}
	for (int i = 0; i < 3; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[2 + i];
		obj->x_pos = g_vars.objects_tbl[1].x_pos + i * 30;
		obj->y_pos = g_vars.objects_tbl[1].y_pos - i * 3;
	}
	do {
		level_update_object_anim(g_vars.objects_tbl[1].data.p.anim);
		for (int i = 0; i < 3; ++i) {
			struct object_t *obj = &g_vars.objects_tbl[2 + i];
			obj->x_pos -= 5;
			update_object_demo_animation(obj);
			if (obj->y_pos > 169) {
				obj->data.m.y_velocity = -obj->data.m.y_velocity;
			}
			obj->data.m.y_velocity += 8;
			obj->y_pos += (obj->data.m.y_velocity >> 4);
		}
		level_draw_objects();
		level_sync();
		if (g_sys.input.quit) {
			return;
		}
		g_vars.objects_tbl[1].x_pos -= 7;
	} while (g_vars.objects_tbl[1].x_pos >= 0);
}

static const int GAMEOVER_Y_OFFSET = 185;

static void do_gameover_animation_helper() {
	if ((g_vars.level_draw_counter & 3) == 0) {
		int spr_num = (g_vars.objects_tbl[21].spr_num & 0x1FFF) + 1;
		if (spr_num >= 110) {
			spr_num = 104;
		}
		g_vars.objects_tbl[21].spr_num = spr_num;
	}
	for (int i = 0; i < 8; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[1 + i];
		int y_vel = obj->data.m.y_velocity + 1;
		if (y_vel >= 8) {
			y_vel = 1 - y_vel;
		}
		obj->data.m.y_velocity = y_vel;
		obj->y_pos += y_vel;
	}
	for (int i = 0; i < 3; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[31 + i];
		obj[-20].spr_num = 0xFFFF;
		const int rx = (((int8_t)cos_tbl[obj->x_friction]) * 65) >> 6;
		obj->x_pos = rx + 150;
		const int ry = (((int8_t)sin_tbl[obj->x_friction]) * 10) >> 6;
		obj->y_pos = ry + 309 - GAMEOVER_Y_OFFSET;
		obj->data.m.x_velocity = ry;
		obj->x_friction += 2;
		update_object_demo_animation(obj);
	}
	for (int i = 0; i < 2; ++i) {
		struct object_t *si = &g_vars.objects_tbl[31 + i];
		struct object_t *di = si + 1;
		if (di->y_pos >= si->x_pos) {
			SWAP(*si, *di);
		}
	}
	for (int i = 0; i < 2; ++i) {
		struct object_t *di = &g_vars.objects_tbl[11 + i];
		struct object_t *si = &g_vars.objects_tbl[31 + i];
		if (si->y_pos >= 309 - GAMEOVER_Y_OFFSET) {
			*di = *si;
			si->spr_num = 0xFFFF;
		}
	}
}

void do_gameover_animation() {
	memset(&g_vars.objects_tbl[0], 0, sizeof(struct object_t) * OBJECTS_COUNT);
	for (int i = 0; i < OBJECTS_COUNT; ++i) {
		g_vars.objects_tbl[i].spr_num = 0xFFFF;
	}
	video_load_sprites();
	video_set_sprite_pos_flags(1); /* center */
	g_vars.tilemap.x = g_vars.tilemap.scroll_dx = 0;
	g_vars.tilemap.y = g_vars.tilemap.scroll_dy = 0;
	static const char *gameover = "GAMEOVER";
	int x_pos = 44;
	for (int i = 0; i < 8; ++i) {
		struct object_t *obj = &g_vars.objects_tbl[1 + i];
		obj->spr_num = 0xB0 + gameover[i];
		obj->x_pos = x_pos;
		obj->y_pos = 224 - GAMEOVER_Y_OFFSET;
		obj->data.m.y_velocity = random_get_number() & 7;
		if (obj->data.m.y_velocity == 0) {
			obj->data.m.y_velocity = 1;
		}
		x_pos += 24;
		if (i == 3) {
			x_pos += 48;
		}
	}
	g_vars.objects_tbl[19].x_pos = 150;
	g_vars.objects_tbl[19].y_pos = 309 - GAMEOVER_Y_OFFSET;
	g_vars.objects_tbl[19].spr_num = 0x64;
	g_vars.objects_tbl[20].x_pos = 151;
	g_vars.objects_tbl[20].y_pos = 264 - GAMEOVER_Y_OFFSET;
	g_vars.objects_tbl[20].spr_num = 0x1C4;
	g_vars.objects_tbl[21].x_pos = 150;
	g_vars.objects_tbl[21].y_pos = 289 - GAMEOVER_Y_OFFSET;
	g_vars.objects_tbl[21].spr_num = 0x68;
	g_vars.objects_tbl[22].x_pos = 150;
	g_vars.objects_tbl[22].y_pos = 281 - GAMEOVER_Y_OFFSET;
	g_vars.objects_tbl[22].spr_num = 0x62;
	g_vars.objects_tbl[31].x_friction = 0;
	g_vars.objects_tbl[31].data.m.anim = gameover_anim1_data;
	g_vars.objects_tbl[32].x_friction = 85;
	g_vars.objects_tbl[32].data.m.anim = gameover_anim3_data;
	g_vars.objects_tbl[33].x_friction = 170;
	g_vars.objects_tbl[33].data.m.anim = gameover_anim3_data;
	int timer_counter = 0;
	do {
		do_gameover_animation_helper();
		level_draw_objects();
		level_update_panel();
		g_sys.update_screen();
		g_sys.render_clear_sprites();
		level_wait();
		if (g_sys.input.quit) {
			return;
		}
	} while (timer_counter < 630 && !g_sys.input.space);
	video_set_sprite_pos_flags(0);
}

/* Diagnostic: with the debug strip built in, every step of a level's start-up shows itself. */
#if defined(OF_P2_DEBUG_HUD) && OF_P2_DEBUG_HUD
extern void of_debug_stage(int n);
#define STAGE(n) of_debug_stage(n)
#else
#define STAGE(n)
#endif

/* what a saved state does not carry and a restored level needs again: the screen, the panel,
 * the clocks and the sound */
void level_after_load(uint32_t elapsed, int music_num) {
	set_level_palette();
	if (g_vars.light.state == 1 && g_vars.light.palette_flag1 == 0 && g_vars.light.palette_flag2 == 0) {
		/* the lights went off a while ago: the fade is over and the dark palette stays */
		g_sys.set_screen_palette(light_palette_data, 0, 16, 6);
	}
	level_clear_panel();
	level_draw_panel();
	g_vars.tilemap.prev_x = _undefined;   /* draw the whole tilemap, not just what a scroll uncovers */
	g_vars.tilemap.prev_y = _undefined;
	g_vars.tilemap.redraw_flag2 = 1;
	g_vars.timestamp = g_sys.get_timestamp();
	g_vars.starttime = g_vars.timestamp - elapsed;
	/* A sound effect from before is not part of the state; cut it. A size of zero ends the channel
	 * on the next sample. Music is the same track or restarts from its beginning. */
	static const uint8_t silence[1] = { 0 };
	g_mix.play_sound(silence, 0, 8000, 0);
	if (music_num >= 0) {
		play_music(music_num);
	}
}

void level_statics_get(struct savestate_statics_t *s) {
	s->animated_tiles_flag = animated_tiles_flag;
	s->tile0_height_override = tile0_height_override;
	s->bonus_draw_counter = bonus_draw_counter;
}

void level_statics_set(const struct savestate_statics_t *s) {
	animated_tiles_flag = (uint8_t)s->animated_tiles_flag;
	tile0_height_override = s->tile0_height_override;
	bonus_draw_counter = (uint16_t)s->bonus_draw_counter;
}

void do_level() {
	/* a restored state starts the level like any other and then puts itself over the result */
	const bool resume = savestate_resuming();
	savestate_set_context(SAVESTATE_LEVEL);
	static const uint8_t music_tbl[] = { 9, 9, 0, 0, 0, 13, 4, 4, 10, 13, 16, 16, 16, 9, 14, 4 };
	STAGE(1);
	play_music(music_tbl[g_vars.level_num]);
	STAGE(2);
	load_level_data(g_vars.level_num);
	STAGE(3);
	set_level_palette();
	video_load_sprites();
	STAGE(4);
	video_load_front_tiles();
	STAGE(5);
	video_clear();
	level_reset();
	STAGE(6);
	level_reset_objects();
	STAGE(7);
	level_init_tilemap();
	STAGE(8);
	level_clear_panel();
	level_draw_panel();
	STAGE(9);
	if (!resume) {
		level_sync();   /* a restored level shows its first frame once the state is in */
	}
	STAGE(10);
	g_vars.monster.type10_dist = 0;
	g_vars.monster.type0_hdir = 0;
	random_reset();
	if (resume) {
		savestate_finish_resume();
	}
	while (!g_sys.input.quit) {
		if (savestate_service_level()) {
			break;
		}
		level_update_objects_hit_animation();
		level_update_objects_axe();
		level_update_objects_monsters();
		level_update_objects_club_projectiles();
		level_update_objects_bonuses();
		level_update_objects_bonus_scores();
		level_update_objects_decors();
		level_update_player();
		level_update_player_collision();
		level_update_objects_items();
		level_update_gates();
		level_update_columns();
		g_vars.tilemap_adjust_player_pos_flag = false;
		level_update_scrolling();
		level_update_tilemap();
		level_draw_panel();
		level_draw_orbs();
		level_draw_objects();
		level_draw_front_tiles();
		level_draw_flies();
		level_draw_snow();
		if (!level_update_objects_anim()) {
			break;
		}
		level_update_panel();
		level_sync();
		level_update_light_palette();
		level_update_player_bonuses();
		level_shake_screen();
	}
	savestate_set_context(SAVESTATE_OUTSIDE);
}

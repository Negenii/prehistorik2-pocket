
#include <math.h>
#include <time.h>
#include "game.h"
#include "resource.h"
#include "savestate.h"
#include "sys.h"
#include "util.h"

struct vars_t g_vars;

/* The DAC entry count the next fade ramps; the fade length follows it, as it
 * does on the original. Defined in the platform backend. */
extern int g_fade_entries;

void update_input() {
	g_sys.process_events();
	savestate_service_outside();   /* does nothing inside a level's normal steps, and with no request */

	g_vars.input.key_left  = (g_sys.input.direction & INPUT_DIRECTION_LEFT) != 0  ? 0xFF : 0;
	g_vars.input.key_right = (g_sys.input.direction & INPUT_DIRECTION_RIGHT) != 0 ? 0xFF : 0;
	g_vars.input.key_up    = (g_sys.input.direction & INPUT_DIRECTION_UP) != 0    ? 0xFF : 0;
	g_vars.input.key_down  = (g_sys.input.direction & INPUT_DIRECTION_DOWN) != 0  ? 0xFF : 0;
	g_vars.input.key_space = g_sys.input.space ? 0xFF : 0;
	g_vars.input.key_jump  = g_sys.input.jump  ? 0xFF : 0;
}

static void wait_input(int timeout) {
	const uint32_t end = g_sys.get_timestamp() + timeout * 10;
	while (g_sys.get_timestamp() < end) {
		g_sys.process_events();
		savestate_service_outside();
		if (g_sys.input.quit || g_sys.input.space) {
			break;
		}
		g_sys.sleep(20);
	}
}

/* The DOS original holds every intro screen until the player presses a key.
 * This engine advances them on a short timer instead, which on a handheld
 * means the text is gone before it can be read. Wait for a real press: a
 * release first, so a button still held from the previous screen does not
 * skip this one, and a cap so an unattended device still reaches the menu.
 *
 * Deliberate divergence from upstream, confirmed against the DOS version.
 */
static void wait_press(void) {
	const uint32_t end = g_sys.get_timestamp() + 20 * 1000;
	bool pressed = false;
	while (g_sys.get_timestamp() < end && !g_sys.input.quit) {
		g_sys.process_events();
		savestate_service_outside();
		const bool down = g_sys.input.space || g_sys.input.jump;
		if (down) {
			pressed = true;                /* wait for the press... */
		} else if (pressed) {
			break;                         /* ...then for the release */
		}
		g_sys.sleep(20);
	}
	/* Leave the button clear. The screens after this one only run while fire
	 * is up, so a press that is still held here skips them. */
	g_sys.input.space = 0;
	g_sys.input.jump = 0;
}

static void do_programmed_in_1992_screen() {
	time_t now;
	time(&now);
	struct tm *t = localtime(&now);
	if (t->tm_year + 1900 < 1996) { /* || t->tm_year + 1900 >= 2067 */
		return;
	}
	video_clear();
	g_sys.set_screen_palette(credits_palette_data, 0, 16, 6);
	int offset = 0x960;
	video_draw_string(offset, 5, "YEAAA > > >");
	char str[64];
	snprintf(str, sizeof(str), "MY GAME IS STILL WORKING IN %04d <<", 1900 + t->tm_year);
	offset += 0x1E0;
	video_draw_string(offset, 0, str);
	offset = 0x1680;
	video_draw_string(offset, 1, "PROGRAMMED IN 1992 ON AT >286 12MHZ>");
	offset += 0x1E0;
	video_draw_string(offset, 3, "> > > ENJOY OLDIES<<");
	g_sys.copy_bitmap(g_res.vga, 320, 200);
	g_sys.update_screen();
	wait_press();
	video_clear();
}

static void do_credits() {
	g_sys.set_screen_palette(credits_palette_data, 0, 16, 6);
	int offset = 0x140;
	video_draw_string(offset, 1, "CODER> DESIGNER AND ARTIST DIRECTOR>");
	offset += 0x230;
	video_draw_string(offset, 14, "ERIC ZMIRO");
	offset += 0x460;
	video_draw_string(offset, 4, ">MAIN GRAPHICS AND BACKGROUND>");
	offset += 0x230;
	video_draw_string(offset, 11, "FRANCIS FOURNIER");
	offset += 0x460;
	video_draw_string(offset, 9, ">MONSTERS AND HEROS>");
	offset += 0x230;
	video_draw_string(offset, 11, "LYES  BELAIDOUNI");
	offset = 0x1770;
	video_draw_string(offset, 15, "THANKS TO");
	offset = 0x1A40;
	video_draw_string(offset, 2, "CRISTELLE> GIL ESPECHE AND CORINNE>");
	offset += 0x1E0;
	video_draw_string(offset, 0, "SEBASTIEN BECHET AND OLIVIER AKA DELTA>");
	g_sys.copy_bitmap(g_res.vga, 320, 200);
	g_sys.update_screen();
}

static void update_screen_img(const uint8_t *src, int present) {
	g_sys.copy_bitmap(src, 320, 200);
	if (present) {
		g_sys.update_screen();
	}
}

static void do_titus_screen() {
	uint8_t *data = load_file("TITUS.SQZ");
	if (data) {
		g_fade_entries = 0x10;            /* [asm 912b] the logo ramps 16 */
		g_sys.set_screen_palette(data, 0, 256, 6);
		update_screen_img(data + 768, 0);
		g_sys.fade_in_palette();
		wait_input(100);                  /* [asm 9146] hold 70 retraces = 1 s */
		g_sys.fade_out_palette();
		free(data);
	}
}

static bool fade_palettes(const uint8_t *target, uint8_t *current) {
	bool flag = false;
	for (int i = 0; i < 768; ++i) {
		int al = current[i];
		const int diff = target[i] - al;
		if (diff != 0) {
			if (abs(diff) < 2) {
				flag = true;
				current[i] = target[i];
			} else {
				if (target[i] < al) {
					current[i] = al - 2;
				} else {
					current[i] = al + 2;
				}
			}
		}
	}
	return flag;
}

static void do_present_screen() {
	uint8_t *data = load_file("PRESENT.SQZ");
	if (data) {
		g_fade_entries = 0xFF;            /* [asm 919F] the title ramps 255 */
		if (g_uncompressed_size == 65536 + 768) { /* demo version */
			g_sys.set_screen_palette(data, 0, 256, 6);
			update_screen_img(data + 768, 0);
			g_sys.fade_in_palette();
		} else {
			memmove(data + 768, data + 0x1030 * 16, 93 * 320);
			g_sys.set_screen_palette(data, 0, 256, 6);
			update_screen_img(data + 768, 0);
			g_sys.fade_in_palette();
			uint8_t palette[256 * 3];
			memcpy(palette, data, 256 * 3);
			while (fade_palettes(present_palette_data, palette) && !g_sys.input.quit) {
				g_sys.set_screen_palette(palette, 0, 256, 6);
				update_screen_img(data + 768, 1);
				wait_input(10);  /* the frame delay of the palette morph */
			}
		}
		g_fade_entries = 0x100;           /* [asm 9286] and fades out over 256 */
		g_sys.fade_out_palette();
		g_fade_entries = 0x10;
		free(data);
	}
}

static const uint8_t joystick_palette_data[] = {
	0x08,0x14,0x22,0x10,0x00,0x00,0x18,0x00,0x00,0x20,0x00,0x08,0x06,0x0F,0x1A,0x28,
	0x10,0x08,0x28,0x18,0x08,0x30,0x20,0x08,0x30,0x28,0x08,0x38,0x30,0x10,0x38,0x30,
	0x18,0x38,0x30,0x20,0x38,0x30,0x28,0x38,0x30,0x30,0x38,0x38,0x38,0x00,0x00,0x00
};

static void do_demo_screen() {
	uint8_t *data = load_file("JOYSTICK.SQZ");
	if (data) {
		video_copy_img(data);
		g_sys.set_screen_palette(joystick_palette_data, 0, 16, 6);
		update_screen_img(g_res.background, 0);
		g_sys.fade_in_palette();
		free(data);
		wait_input(1000);
	}
}

static void do_castle_screen() {
	uint8_t *data = load_file("CASTLE.SQZ");
	if (data) {
		g_sys.set_screen_palette(data, 0, 256, 6);
		update_screen_img(data + 768, 0);
		g_sys.fade_in_palette();
		free(data);
		wait_input(1000);
	}
}

void do_gameover_animation();

void do_gameover_screen() {
	uint8_t *data = load_file("GAMEOVER.SQZ");
	if (data) {
		video_copy_img(data);
		g_sys.set_screen_palette(gameover_palette_data, 0, 16, 6);
		update_screen_img(g_res.background, 0);
		do_gameover_animation();
		g_sys.fade_out_palette();
		free(data);
	}
}

void do_demo_animation();

static void do_menu2() {
	uint8_t *data = load_file("MENU2.SQZ");
	if (data) {
		video_copy_img(data);
		video_copy_background();
		g_sys.set_screen_palette(data + 32000, 0, 16, 6);
		g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		g_sys.fade_in_palette();
		do_demo_animation();
		g_sys.fade_out_palette();
		free(data);
	}
}


/* ---- the difficulty screen (missing from this engine) -------------------
 *
 * The DOS original shows MODE / BEGINNER over the caveman pattern from
 * MOTIF.SQZ before the level starts, and the whole screen drifts: the camera
 * pans left four pixels per frame while the row is nudged by a sine table,
 * carrying the caption along with the background. The engine never
 * implemented this screen, so it is written here from the original's
 * observed behaviour.
 *
 * The sine is the original's own: 256 entries of trunc(64 * sin(2*pi*i/256)),
 * and the row moves by entry >> 4 each frame, which is -4..+4.
 */

bool g_mode_expert;   /* the player's choice; BEGINNER by default */

/* The front-end screens step once per VGA retrace on the original, 70 Hz.
 * Counting elapsed time rather than frames keeps their speed right even when
 * the hardware draws fewer frames than that. */
#define FRONTEND_HZ 70

static int frontend_frames(uint32_t start) {
	return (int)(((g_sys.get_timestamp() - start) * FRONTEND_HZ) / 1000);
}

static int8_t mode_sine(int phase) {
	static int8_t tbl[256];
	static bool ready;
	if (!ready) {
		for (int i = 0; i < 256; ++i) {
			const double v = 64.0 * sin(2.0 * 3.14159265358979 * i / 256.0);
			tbl[i] = (int8_t)(int)v;       /* truncated, as the original's is */
		}
		ready = true;
	}
	return tbl[phase & 0xFF];
}

/* The caption font is not the small one the credits use. It is a second font
 * inside ALLFONTS.SQZ at 0x1FE0: glyphs 16 px wide and 12 rows tall, stored as
 * two bit planes, which is why its letters only ever take colours 4, 8 and 12.
 * Per glyph the file holds 32 words: two of header, twelve rows of plane one,
 * a gap, then twelve rows of plane two.
 */
#define MENU_FONT_OFF   0x1FE0
#define MENU_GLYPH_SIZE 64

static int menu_glyph_index(uint8_t ch) {
	if (ch == 0x20) {
		return -1;                         /* glyph 0x2B, blank; it lies past the end of the file as unpacked */
	}
	if (ch >= '0' && ch <= '9') {
		return ch - '0';
	}
	if (ch >= 'A') {
		return ch - 0x37;
	}
	return -1;
}

static void menu_draw_glyph(int gi, int x, int y) {
	const uint8_t *g = g_res.allfonts + MENU_FONT_OFF + gi * MENU_GLYPH_SIZE;
	for (int r = 0; r < 12; ++r) {
		const uint8_t *p0 = g + (2 + r) * 2;
		const uint8_t *p1 = g + (18 + r) * 2;
		uint8_t *dst = g_res.vga + (y + r) * GAME_SCREEN_W + x;
		for (int i = 0; i < 16; ++i) {
			const int byte = i >> 3, bit = 7 - (i & 7);
			const int v = (((p0[byte] >> bit) & 1) << 2) |
			              (((p1[byte] >> bit) & 1) << 3);
			if (v && x + i < GAME_SCREEN_W) {
				dst[i] = (uint8_t)v;       /* 0 is transparent */
			}
		}
	}
}

static void menu_draw_text(const char *s, int x, int y, int step) {
	for (; *s; ++s, x += step) {
		const int gi = menu_glyph_index((uint8_t)*s);
		if (gi >= 0) {
			menu_draw_glyph(gi, x, y);
		}
	}
}

/* Positions and spacing as the original lays them out: MODE every 32 pixels
 * from x=96, the difficulty every 24 from x=64. Those are coordinates on the
 * game's own 320x200; a taller or wider screen shifts them by half the
 * difference, which is what the engine does with its sprites. */
static int frontend_x(int x) {
	return x + (GAME_SCREEN_W > 320 ? (GAME_SCREEN_W - 320) / 2 : 0);
}

static int frontend_y(int y) {
	return y + (GAME_SCREEN_H > 200 ? (GAME_SCREEN_H - 200) / 2 : 0);
}

static void mode_draw_text(void) {
	menu_draw_text("MODE", frontend_x(96), frontend_y(80), 32);
	menu_draw_text(g_mode_expert ? " EXPERT " : "BEGINNER",
	               frontend_x(64), frontend_y(114), 24);
}

static const uint8_t mode_palette[16 * 3] = {
	/* The original's own table, read out of the game's data segment: the
	 * pattern's blues, then yellow and orange for the caption, then black. */
	 8, 16, 28,    0,  4,  4,   12, 20, 32,   16, 24, 32,
	56, 48,  8,   56, 48,  8,   56, 48,  8,   56, 48,  8,
	52, 32, 20,   52, 32, 20,   52, 32, 20,   52, 32, 20,
	 0,  0,  0,    0,  0,  0,    0,  0,  0,    0,  0,  0
};	

static const uint8_t *mode_screen_palette(void) {
	return mode_palette;
}

/* Both MOTIF screens pan the same page the same way; only their text and
 * their keys differ. */
/* The pattern is a 320x200 image whatever height the screen runs at, so it
 * tiles rather than stretches; the original wraps it the same way. */
#define MOTIF_W 320
#define MOTIF_H 200

static uint8_t *motif_page_load(void) {
	uint8_t *data = load_file("MOTIF.SQZ");
	if (!data) {
		return 0;
	}
	uint8_t *page = (uint8_t *)malloc(MOTIF_W * MOTIF_H);
	if (page) {
		video_copy_img(data);
		for (int y = 0; y < MOTIF_H; ++y) {
			memcpy(page + y * MOTIF_W, g_res.background + y * GAME_SCREEN_W, MOTIF_W);
		}
	}
	free(data);
	return page;
}

static void motif_page_draw(const uint8_t *page, int x, int row) {
	const int ox = ((x % MOTIF_W) + MOTIF_W) % MOTIF_W;
	const int oy = ((row % MOTIF_H) + MOTIF_H) % MOTIF_H;
	for (int y = 0; y < GAME_SCREEN_H; ++y) {
		const uint8_t *src = page + ((y + oy) % MOTIF_H) * MOTIF_W;
		uint8_t *dst = g_res.vga + y * GAME_SCREEN_W;
		const int first = MOTIF_W - ox;
		memcpy(dst, src + ox, first);
		memcpy(dst + first, src, ox);
		for (int i = MOTIF_W; i < GAME_SCREEN_W; ++i) {
			dst[i] = dst[i - MOTIF_W];
		}
	}
}

/* ---- the level-code screen ---------------------------------------------
 *
 * The menu's second option. The original reads four hex characters from the
 * keyboard; a Pocket has none, so the pad picks them: up and down change the
 * character under the cursor, left and right move it, A checks the code and B
 * goes back. Everything else is the original's: the same panning pattern, the
 * same palette, CODE.TRK playing underneath, and the same code arithmetic, so
 * the codes are the ones players already know.
 *
 * code(index) = rol16((index ^ 0x55A3) * seed, 3), seed 0x20 because the
 * original derives it from the BIOS and falls back to 0x20 when there is none
 * to read, which is our case exactly. Index 0 is level one for a beginner,
 * index 10 is level one for an expert.
 */
#define CODE_SEED 0x20
#define CODE_ROT  3
#define CODE_XOR  0x55A3
#define CODE_LEVELS_PER_MODE 10
#define CODE_MAX_INDEX 0x12

static uint16_t password_for_index(int index) {
	const uint16_t v = (uint16_t)(((index ^ CODE_XOR) & 0xFFFF) * CODE_SEED);
	return (uint16_t)((v << CODE_ROT) | (v >> (16 - CODE_ROT)));
}

static bool password_check(uint16_t entered, int *level, bool *expert) {
	for (int index = 0; index <= CODE_MAX_INDEX; ++index) {
		if (password_for_index(index) == entered) {
			*expert = index >= CODE_LEVELS_PER_MODE;
			*level = *expert ? index - CODE_LEVELS_PER_MODE : index;
			return true;
		}
	}
	return false;
}

static bool do_password_screen() {
	static const char hex[] = "0123456789ABCDEF";
	uint8_t *page = motif_page_load();
	if (!page) {
		return false;
	}
	g_fade_entries = 0x10;
	g_sys.set_screen_palette(mode_screen_palette(), 0, 16, 6);
	play_music(1);                          /* CODE.TRK */

	int digits[4] = { 0, 0, 0, 0 };
	int cursor = 0;
	int x = 0, row = 0, phase = 0, stepped = 0;
	bool accepted = false, prev_key = true;
	const uint32_t start = g_sys.get_timestamp();
	bool first = true;

	while (!g_sys.input.quit) {
		const int target = frontend_frames(start);
		while (stepped < target) {
			x = (x - 4) & 0xFFFF;
			phase = (phase + 1) & 0xFF;
			row += mode_sine(phase) >> 4;
			++stepped;
		}
		motif_page_draw(page, x, row);
		menu_draw_text("ENTER CODE", frontend_x(40), frontend_y(72), 24);
		char buf[5];
		for (int i = 0; i < 4; ++i) {
			buf[i] = hex[digits[i]];
		}
		buf[4] = 0;
		menu_draw_text(buf, frontend_x(104), frontend_y(122), 32);
		/* Mark the character the pad is on. */
		menu_draw_text("_", frontend_x(104 + cursor * 32), frontend_y(136), 32);
		g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		g_sys.update_screen();
		if (first) {
			g_sys.fade_in_palette();
			first = false;
		}

		update_input();
		const bool up = g_vars.input.key_up != 0, down = g_vars.input.key_down != 0;
		const bool left = g_vars.input.key_left != 0, right = g_vars.input.key_right != 0;
		const bool fire = g_sys.input.space != 0, back = g_sys.input.jump != 0;
		const bool any = up || down || left || right || fire || back;
		if (!any) {
			prev_key = false;
		} else if (!prev_key) {
			prev_key = true;
			if (up) {
				digits[cursor] = (digits[cursor] + 1) & 15;
			} else if (down) {
				digits[cursor] = (digits[cursor] - 1) & 15;
			} else if (right) {
				cursor = (cursor + 1) & 3;
			} else if (left) {
				cursor = (cursor - 1) & 3;
			} else if (back) {
				break;
			} else if (fire) {
				uint16_t entered = 0;
				for (int i = 0; i < 4; ++i) {
					entered = (uint16_t)((entered << 4) | digits[i]);
				}
				int level; bool expert;
				if (password_check(entered, &level, &expert)) {
					g_vars.level_num = (uint8_t)level;
					g_mode_expert = expert;
					accepted = true;
					break;
				}
				/* A wrong code: the original pauses before letting you retry. */
				g_sys.sleep(1200);
			}
		}
		g_sys.sleep(5);
	}
	g_sys.fade_out_palette();
	free(page);
	return accepted;
}

static void do_mode_screen() {
	uint8_t *data = load_file("MOTIF.SQZ");
	if (!data) {
		return;
	}
uint8_t *page = (uint8_t *)malloc(GAME_SCREEN_W * GAME_SCREEN_H);
	if (!page) {
		free(data);
		return;
	}

	video_copy_img(data);                     /* pattern -> g_res.background */
	memcpy(page, g_res.background, GAME_SCREEN_W * GAME_SCREEN_H);
	g_sys.set_screen_palette(mode_screen_palette(), 0, 16, 6);

	int x = 0, row = 0, phase = 0, stepped = 0;
	bool released = false;
	const uint32_t start = g_sys.get_timestamp();
	while (frontend_frames(start) < 60 * FRONTEND_HZ && !g_sys.input.quit) {
		/* [the original's camera] four fine units left per frame, the row
		 * nudged by the sine, both wrapping. */
		const int target = frontend_frames(start);
		while (stepped < target) {
			x = (x - 4) & 0xFFFF;
			phase = (phase + 1) & 0xFF;
			row += mode_sine(phase) >> 4;
			++stepped;
		}

		motif_page_draw(page, x, row);
		mode_draw_text();
		g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		g_sys.update_screen();

		update_input();
		/* An arrow toggles the choice, fire commits it. */
		if (g_vars.input.key_up || g_vars.input.key_down ||
		    g_vars.input.key_left || g_vars.input.key_right) {
			if (!released) {
				g_mode_expert = !g_mode_expert;
				released = true;
			}
		} else if (g_sys.input.space || g_sys.input.jump) {
			if (released) {
				break;
			}
		} else {
			released = true;
		}
		g_sys.sleep(5);
	}
	g_sys.fade_out_palette();
	free(page);
	free(data);
}


/* ---- the world map (also missing from this engine) ----------------------
 *
 * MAP.SQZ is a 640x200 four-plane image, twice the screen's width. The
 * original reveals it a column at a time as the view pans right, one pixel
 * per frame from 8 to the far edge, with its own palette and its own tune;
 * fire skips ahead. The engine loads the file and never draws it.
 */
/* The map carries a marker for the level about to start: the player's own
 * figure, sprite 25, stamped into the map at a per-level spot. The positions
 * are the original's table; the game stores them as a byte column and a row
 * biased by 32, which is the ((y - 0x20) * 80 + x / 8) offset it computes. */
#define CARTE_MARKER_SPRITE 25

static void carte_stamp_marker(uint8_t *map, int map_w, int level) {
	static const struct { int16_t x, y; } spot[10] = {
		{   5,  85 }, {  81,  95 }, { 120, 127 }, { 152, 147 }, { 233, 138 },
		{ 329, 113 }, { 425, 106 }, { 532, 178 }, { 606, 108 }, { 606,  80 }
	};
	if (level < 0 || level >= 10 || !g_res.sprites) {
		return;
	}
	int offset = 0;
	for (int i = 0; i < CARTE_MARKER_SPRITE; ++i) {
		offset += spr_size_tbl[i * 2 + 1] * (spr_size_tbl[i * 2] / 8) * 4;
	}
	const int w = spr_size_tbl[CARTE_MARKER_SPRITE * 2];
	const int h = spr_size_tbl[CARTE_MARKER_SPRITE * 2 + 1];
	const int plane = w * h / 8;
	const int mx = spot[level].x & ~7;
	const int my = spot[level].y - 0x20;
	const uint8_t *src = g_res.sprites + offset;
	int p = 0;
	for (int y = 0; y < h; ++y) {
		for (int xb = 0; xb < w / 8; ++xb) {
			for (int i = 0; i < 8; ++i) {
				const uint8_t mask = 1 << (7 - i);
				uint8_t color = 0;
				for (int b = 0; b < 4; ++b) {
					if (src[b * plane + p] & mask) {
						color |= 1 << b;
					}
				}
				const int dx = mx + xb * 8 + i, dy = my + y;
				if (color != 0 && dx >= 0 && dx < map_w && dy >= 0 && dy < GAME_SCREEN_H) {
					map[dy * map_w + dx] = color;   /* 0 is the sprite's key */
				}
			}
			++p;
		}
	}
}

static void do_carte_screen() {
	static const uint8_t carte_palette[16 * 3] = {
		/* Read out of the game's data segment, like the difficulty screen's. */
		 0,  0,  0,   56, 40, 32,   40, 24, 16,   32, 16,  8,
		16, 40, 56,   40,  0,  8,    0,  0,  0,   56, 48,  8,
		 0, 20,  0,    0, 32,  0,    8, 48,  8,   52, 32, 20,
		20, 24, 28,   28, 32, 36,   40, 40, 44,   56, 56, 56
	};
	static const int MAP_W = 640, MAP_H = 200;

	uint8_t *data = load_file("MAP.SQZ");
	if (!data) {
		return;
	}
	uint8_t *map = (uint8_t *)malloc(MAP_W * MAP_H);
	if (!map) {
		free(data);
		return;
	}
	/* Four planes, one after another, exactly as the engine's own decoder
	 * reads the 320-wide images — only wider. */
	const int plane = MAP_W * MAP_H / 8;
	for (int y = 0; y < MAP_H; ++y) {
		for (int xb = 0; xb < MAP_W / 8; ++xb) {
			const int p = y * (MAP_W / 8) + xb;
			for (int i = 0; i < 8; ++i) {
				const uint8_t mask = 1 << (7 - i);
				uint8_t color = 0;
				for (int b = 0; b < 4; ++b) {
					if (data[b * plane + p] & mask) {
						color |= 1 << b;
					}
				}
				map[y * MAP_W + xb * 8 + i] = color;
			}
		}
	}
	free(data);
	carte_stamp_marker(map, MAP_W, g_vars.level_num);

	g_fade_entries = 0x10;
	g_sys.set_screen_palette(carte_palette, 0, 16, 6);
	play_music(2);                       /* CARTE.TRK */

	bool released = false;
	const uint32_t start = g_sys.get_timestamp();
	int scroll = 8;
	while (scroll <= MAP_W - 1 && !g_sys.input.quit) {
		/* One column per retrace on the original: the whole reveal takes
		 * about nine seconds, not the half-minute a 23 Hz step would give. */
		const int target = 8 + frontend_frames(start);
		scroll = (target > MAP_W - 1) ? MAP_W - 1 : target;
		/* The view trails the reveal: columns that have not been uncovered
		 * yet stay black, so the map slides in from the right. */
		const int left = scroll - GAME_SCREEN_W;
		const int top = (GAME_SCREEN_H - MAP_H) / 2;   /* centred if the screen is taller */
		memset(g_res.vga, 0, GAME_SCREEN_W * GAME_SCREEN_H);
		for (int y = 0; y < MAP_H; ++y) {
			uint8_t *dst = g_res.vga + (y + top) * GAME_SCREEN_W;
			for (int x = 0; x < GAME_SCREEN_W; ++x) {
				const int sx = left + x;
				dst[x] = (sx < 0) ? 0 : map[y * MAP_W + sx];
			}
		}
		g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		g_sys.update_screen();

		update_input();
		if (!(g_sys.input.space || g_sys.input.jump)) {
			released = true;
		} else if (released) {
			break;
		}
		g_sys.sleep(5);
	}
	g_sys.fade_out_palette();
	free(map);
}

static void do_photos_screen();

static bool do_menu() {
	uint8_t *data = load_file("MENU.SQZ");
	if (data) {
		play_music(3);                    /* [asm 015a] the menu shares the title song */
		g_fade_entries = 0xA0;            /* [asm 8e45] the menu ramps 160 */
		g_sys.set_screen_palette(data, 0, 256, 6);
		update_screen_img(data + 768, 0);
		g_sys.fade_in_palette();
		free(data);
		const uint32_t start = g_sys.get_timestamp();
		while (!g_sys.input.quit) {
			update_input();
			if (g_sys.input.digit3) {     /* both shoulders: the creators' photo */
				g_sys.fade_out_palette();
				do_photos_screen();
				return do_menu();
			}
			if (g_sys.input.digit1 || g_sys.input.space) {
				g_sys.input.space = 0;
				g_sys.fade_out_palette();
				g_fade_entries = 0x10;
				break;
			}
			if (g_sys.input.digit2) {     /* the level-code screen */
				g_sys.input.digit2 = 0;
				g_sys.fade_out_palette();
				if (do_password_screen()) {
					return false;
				}
				return do_menu();
			}
			g_sys.sleep(30);
			if (!g_res.dos_demo && g_sys.get_timestamp() - start >= 15 * 1000) {
				g_sys.fade_out_palette();
				return true;
			}
		}
	}
	return false;
}

/* ---- the creators' photo ------------------------------------------------
 *
 * Shown after the ending, gated on the year being 1994 or later, which it
 * always is now. The original switches the card to 640x480 and draws a
 * grayscale montage: LEVELH.SQZ carries bit planes 0 and 1, LEVELI.SQZ planes
 * 2 and 3, 80 bytes a row over 415 rows, with the palette a plain 16-step grey
 * ramp. Our screen is 320x200, so the picture is halved; averaging the colour
 * indices is sound here because the ramp is linear, an index is a brightness.
 */
extern int of_video_mode_set(int w, int h);
extern uint8_t *of_screen_pixels(void);
extern int of_screen_pitch(void);

static void do_photos_screen() {
	enum { PHOTO_W = 640, PHOTO_H = 415, PHOTO_ROW = 80, PHOTO_PLANE = 0x81B0 };
	uint8_t *hi = load_file("LEVELH.SQZ");
	if (!hi) {
		return;
	}
	uint8_t *lo = load_file("LEVELI.SQZ");
	if (!lo) {
		free(hi);
		return;
	}
	const uint8_t *plane[4] = { hi, hi + PHOTO_PLANE, lo, lo + PHOTO_PLANE };

	uint8_t grey[16 * 3];
	for (int i = 0; i < 16; ++i) {
		grey[i * 3] = grey[i * 3 + 1] = grey[i * 3 + 2] = (uint8_t)(i * 4);
	}
	g_fade_entries = 0x10;
	g_sys.set_screen_palette(grey, 0, 16, 6);

	if (of_video_mode_set(PHOTO_W, 480)) {
		/* Full size: the picture is 415 rows of a 480-row mode, centred. */
		uint8_t *dst = of_screen_pixels();
		const int pitch = of_screen_pitch();
		const int top = (480 - PHOTO_H) / 2;
		for (int y = 0; y < PHOTO_H; ++y) {
			uint8_t *row = dst + (y + top) * pitch;
			for (int x = 0; x < PHOTO_W; ++x) {
				const int byte = y * PHOTO_ROW + (x >> 3);
				const int bit = 7 - (x & 7);
				int color = 0;
				for (int b = 0; b < 4; ++b) {
					if ((plane[b][byte] >> bit) & 1) {
						color |= 1 << b;
					}
				}
				row[x] = (uint8_t)color;
			}
		}
		free(hi);
		free(lo);
		g_sys.update_screen();
		g_sys.fade_in_palette();
		wait_press();
		g_sys.fade_out_palette();
		of_video_mode_set(GAME_SCREEN_W, GAME_SCREEN_H);
		return;
	}

	/* 415 rows halve to 207, a touch taller than the screen: drop the extra
	 * from the top and bottom rather than squash the picture. */
	const int skip = ((PHOTO_H / 2) - GAME_SCREEN_H) / 2;
	for (int y = 0; y < GAME_SCREEN_H; ++y) {
		uint8_t *dst = g_res.vga + y * GAME_SCREEN_W;
		for (int x = 0; x < GAME_SCREEN_W; ++x) {
			int sum = 0;
			for (int dy = 0; dy < 2; ++dy) {
				const int sy = (y + skip) * 2 + dy;
				if (sy >= PHOTO_H) {
					continue;
				}
				for (int dx = 0; dx < 2; ++dx) {
					const int sx = x * 2 + dx;
					const int byte = sy * PHOTO_ROW + (sx >> 3);
					const int bit = 7 - (sx & 7);
					int color = 0;
					for (int b = 0; b < 4; ++b) {
						if ((plane[b][byte] >> bit) & 1) {
							color |= 1 << b;
						}
					}
					sum += color;
				}
			}
			dst[x] = (uint8_t)(sum / 4);
		}
	}
	free(hi);
	free(lo);

	g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
	g_sys.update_screen();
	g_sys.fade_in_palette();
	wait_press();
	g_sys.fade_out_palette();
}

void input_check_ctrl_alt_e() {
	if (0) {
		do_photos_screen();
	}
}

void input_check_ctrl_alt_w() {
	if (0) {
		do_credits();
		wait_input(60);
	}
}

void do_theend_screen() {
	uint8_t *data = load_file("THEEND.SQZ");
	if (data) {
		g_sys.set_screen_palette(data, 0, 256, 6);
		update_screen_img(data + 768, 0);
		g_sys.fade_in_palette();
		free(data);
		wait_input(1000);
	}
	time_t now;
	time(&now);
	struct tm *t = localtime(&now);
	if (t->tm_year + 1900 < 1994) {
		return;
	}
	do_photos_screen();
}

uint32_t timer_get_counter() {
#ifdef P2_TRACE
	extern uint32_t trace_timer(void);   /* tests: the clock comes from the reference run */
	return trace_timer();
#endif
	const uint32_t current = g_sys.get_timestamp();
	/* The counter the game reads here is the 18.2 Hz one (every fourth tick of its 72.8 Hz
	 * timer), so the idle animation comes round four times less often than upstream had it. */
	return (uint32_t)(((uint64_t)(current - g_vars.starttime) * 1193182 / 0x10000) / 1000);
}

void random_reset() {
	g_vars.random.a = 5;
	g_vars.random.b = 34;
	g_vars.random.c = 134;
	g_vars.random.d = 58765;
}

uint8_t random_get_number() {
	g_vars.random.d += g_vars.random.a;
	g_vars.random.a += 3 + (g_vars.random.d >> 8);

	g_vars.random.b += g_vars.random.c;
	g_vars.random.b *= 2;
	g_vars.random.b += g_vars.random.a;

	g_vars.random.c ^= g_vars.random.a;
	g_vars.random.c ^= g_vars.random.b;

	return g_vars.random.b;
}

static uint16_t ror16(uint16_t x, int c) {
	return (x >> c) | (x << (16 - c));
}

uint16_t random_get_number2() {
	const uint16_t x = g_vars.random.e + 0x9248;
	g_vars.random.e = ror16(x, 3);
	return g_vars.random.e;
}

static uint16_t rol16(uint16_t x, int c) {
	return (x << c) | (x >> (16 - c));
}

/* original code returns a machine specific value, based on BIOS and CPU */
uint16_t random_get_number3(uint16_t x) {
	/* The digits lying about a level spell its code, so this has to be the same arithmetic the
	 * code screen checks against. Upstream used DOSBox's BIOS checksum here, which made the
	 * level show a code the screen then refused. */
	x ^= 0x55a3;
	x *= CODE_SEED;
	return rol16(x, 3);
}

static void game_run() {
	video_init();
	video_convert_tiles(g_res.uniondat, g_res.unionlen);
	g_vars.level_num = g_options.start_level;
	/* A saved state can arrive at any moment, from any screen's wait loop (update_input), and the
	 * wait loop long-jumps back here. The screens, the menus and the map are skipped then and the
	 * state's level is started directly, see savestate.c. Whatever the screen we left had on the
	 * heap is lost. */
	volatile int resume = 0;
	if (setjmp(savestate_jmp) != 0) {
		resume = 1;
	}
	savestate_jmp_armed = 1;
	if (!resume) {
		/* Waking from sleep, the state is already waiting when the game starts: take it now,
		 * before the first screen is shown. This jumps back to the setjmp above. */
		savestate_service_outside();
		do_programmed_in_1992_screen();
		if (!g_sys.input.space && !g_sys.input.quit) {
			do_titus_screen();
			play_music(3);
			do_present_screen();
		}
	}
	g_sys.render_set_sprites_clipping_rect(0, 0, TILEMAP_SCREEN_W, TILEMAP_SCREEN_H);
	g_vars.random.e = 0x1234;
	random_reset();   /* the original's generator starts from these values, they are its static data */
	g_vars.starttime = g_sys.get_timestamp();
	while (!g_sys.input.quit) {
		if (!resume) {
			g_vars.player_lifes = 2;
			g_vars.player_bonus_letters_mask = 0;
			g_vars.player_club_power = 20;
			g_vars.player_club_type = 0;
			g_vars.game_over_flag = false;
			if (g_res.dos_demo) {
				do_demo_screen();
			}
			while (do_menu()) {
				do_menu2();
			}
			if (!g_sys.input.quit) {
				do_mode_screen();
			}
			if (g_sys.input.quit) {
				break;
			}
		}
		uint8_t level_num;
		do {
			if (resume) {
				/* Back from an animation or a screen: the sprite offset of the game over screen
				 * must not carry into the level. */
				video_set_sprite_pos_flags(0);
				g_sys.render_clear_sprites();
				/* Black until the restored level draws itself: the screen we left would
				 * otherwise sit there in the level's palette while it loads. */
				video_clear();
				g_sys.copy_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
				g_sys.update_screen();
				savestate_begin_resume();
			}
			level_num = g_vars.level_num;
			if (!resume) {
				/* The penguin levels are expert-only: a beginner who reaches them
				 * gets the castle screen and goes back to the menu. The engine had
				 * this disabled because it had no difficulty flag; now it does. */
				if (g_vars.level_num >= 8 && g_vars.level_num < 10 && !g_mode_expert) {
					do_castle_screen();
					break;
				}
				/* The map is shown before every level, not only the first. */
				do_carte_screen();
			}
			resume = 0;
			do_level();
			print_debug(DBG_GAME, "previous level %d current %d", level_num, g_vars.level_num);
			if (savestate_load_pending()) {
				/* a state for another level came in while this one was running */
				resume = 1;
				break;
			}
		} while (!g_res.dos_demo && !g_vars.game_over_flag &&
		         g_vars.level_num != level_num);
	}
}

EXPORT_SYMBOL struct game_t game_p2 = {
	"Prehistorik 2",
	res_init,
	res_fini,
	sound_init,
	sound_fini,
	game_run
};

/*
 * of_sys.c — openfpgaOS backend for the blues engine (Prehistorik 2).
 *
 * The engine talks to its platform through one table of function pointers
 * (struct sys_t in sys.h). Upstream ships an SDL2 backend and a PSP one;
 * this is the third. Nothing here goes through SDL: the openfpgaOS
 * framebuffer is already 8-bit paletted, which is exactly what a 1993 VGA
 * game wants, so the background is a straight copy and sprites are blitted
 * with a colour key.
 */

#include "sys.h"
#include "util.h"
#include "plat_savestate.h"

#include "of_audio.h"
#include "of_caps.h"
#include "of_input.h"
#include "of_timer.h"
#include "of_video.h"

static void audio_pump(void);

/* Set while the game is paused: nothing is mixed, the output ring runs dry and the music
 * picks up where it stopped. */
static int _audio_paused;


/* The engine asks for a screen size at startup and never changes it. */
static int _screen_w;
static int _screen_h;

/* Shadow of the palette the engine set, so fades can be computed without
 * asking the hardware to read anything back. */
static uint8_t _palette[256 * 3];
static int _fade_step; /* 0 = black, 256 = the palette as set */

/* Sprite sheets. The engine hands over pixels it may overwrite straight
 * after, so the bitmap and the rectangle list are both copied. */
struct sheet_t {
	uint8_t *pixels;
	int w, h;
	struct sys_rect_t *rects;
	int count;
	uint8_t color_key;
};

struct queued_sprite_t {
	uint8_t sheet;
	uint16_t frame;
	int16_t x, y;
	uint8_t xflip;
};

#define MAX_QUEUED_SPRITES 512

static struct sheet_t _sheets[RENDER_SPR_COUNT];
static struct queued_sprite_t _queue[MAX_QUEUED_SPRITES];
static int _queue_count;
static struct sys_rect_t _clip;

/* One bulk upload rather than 256 single-entry calls. Each of those is a
 * syscall, so a palette change cost 256 of them and a fade cost 4352; the
 * screen also showed the palette half-applied while they trickled in. */
static uint32_t _pal32[256];

static void apply_palette(void) {
	for (int i = 0; i < 256; ++i) {
		const uint8_t *c = _palette + i * 3;
		const uint32_t r = (c[0] * _fade_step) >> 8;
		const uint32_t g = (c[1] * _fade_step) >> 8;
		const uint32_t b = (c[2] * _fade_step) >> 8;
		_pal32[i] = (r << 16) | (g << 8) | b;
	}
	of_video_palette_bulk(_pal32, 256);
}

static void blit_sprite(uint8_t *fb, int stride, const struct queued_sprite_t *s) {
	const struct sheet_t *sh = &_sheets[s->sheet];
	if (!sh->pixels || s->frame >= (unsigned)sh->count) {
		return;
	}
	const struct sys_rect_t *r = &sh->rects[s->frame];

	/* Clip against both the engine's clipping rect and the screen. */
	int clip_x0 = MAX(_clip.x, 0);
	int clip_y0 = MAX(_clip.y, 0);
	int clip_x1 = MIN(_clip.x + _clip.w, _screen_w);
	int clip_y1 = MIN(_clip.y + _clip.h, _screen_h);

	for (int j = 0; j < r->h; ++j) {
		const int dy = s->y + j;
		if (dy < clip_y0 || dy >= clip_y1) {
			continue;
		}
		const uint8_t *src = sh->pixels + (r->y + j) * sh->w + r->x;
		uint8_t *dst = fb + dy * stride;
		for (int i = 0; i < r->w; ++i) {
			const int dx = s->x + i;
			if (dx < clip_x0 || dx >= clip_x1) {
				continue;
			}
			const uint8_t color = src[s->xflip ? (r->w - 1 - i) : i];
			if (color != sh->color_key) {
				dst[dx] = color;
			}
		}
	}
}

static void sys_init(void) {
	of_video_init();
	_fade_step = 256;
	_clip.x = _clip.y = 0;
	_clip.w = _clip.h = 0x7FFF;
}

static void sys_fini(void) {
	for (int i = 0; i < RENDER_SPR_COUNT; ++i) {
		free(_sheets[i].pixels);
		free(_sheets[i].rects);
		memset(&_sheets[i], 0, sizeof(_sheets[i]));
	}
}

static void sys_set_screen_size(int w, int h, const char *caption, int scale,
                                const char *filter, bool fullscreen) {
	of_video_mode_t mode;
	mode.width = (uint16_t)w;
	mode.height = (uint16_t)h;
	mode.stride = (uint16_t)w;
	mode.color_mode = OF_VIDEO_MODE_8BIT;
	mode.reserved = 0;
	of_video_set_mode(&mode);

	of_video_get_mode(&mode);
	_screen_w = mode.width;
	_screen_h = mode.height;
	_clip.w = _screen_w;
	_clip.h = _screen_h;
	of_video_clear(0);
}

/* How many DAC entries the screen's fade walks. The original picks this per
 * screen, not from the palette it happens to have loaded: the Titus logo ramps
 * 16 entries, the big title 255, the menu 160. Screens that never say keep the
 * short ramp. */
int g_fade_entries = 0x10;

static int fade_groups(void) {
	const int g = (g_fade_entries + 31) / 32;
	return g < 1 ? 1 : g;
}

static void sys_set_screen_palette(const uint8_t *colors, int offset, int count, int depth) {
	const int shift = 8 - depth;
	for (int i = 0; i < count; ++i) {
		uint8_t *dst = _palette + (offset + i) * 3;
		for (int c = 0; c < 3; ++c) {
			int v = colors[i * 3 + c] << shift;
			/* Replicate the high bits into the low ones so that a full
			 * 6-bit value reaches 255 rather than 252. */
			v |= v >> depth;
			dst[c] = (uint8_t)(v > 255 ? 255 : v);
		}
	}
	apply_palette();
}

static void sys_set_palette_color(int i, const uint8_t *colors) {
	uint8_t *dst = _palette + i * 3;
	dst[0] = colors[0];
	dst[1] = colors[1];
	dst[2] = colors[2];
	apply_palette();
}

/* Upstream fades by drawing a black overlay for 16 frames with a 30 ms wait
 * between them. An 8-bit backend does it in the palette instead, but the
 * timing has to match or the intro screens blink past. */
/* The original's front end fades on the vertical retrace, about 14 ms a step,
 * and its length depends on how many palette entries the screen uses: the
 * routine walks all of them, stepping each by two, and puts a frame on screen
 * every thirty-two entries. A sixteen-colour screen therefore fades in over 31
 * frames, while a full 256-colour title takes eight times as many. Without
 * that scaling the big title screens flash past. */
#define FADE_STEPS_IN  31
#define FADE_STEPS_OUT 16
#define FADE_DELAY_MS  14

static void sys_sleep(int duration);
static void present(void);

static void fade_palette(int from, int to, int steps) {
	for (int i = 0; i <= steps; ++i) {
		_fade_step = from + (to - from) * i / steps;
		apply_palette();
		present();
		sys_sleep(FADE_DELAY_MS);
	}
	_fade_step = to;
	apply_palette();
}

/* Upstream's fade is a black overlay that exists only while the fade runs:
 * the very next frame it presents is at full brightness again. Doing fades in
 * the palette instead means restoring that brightness by hand, otherwise a
 * screen that fades out and never fades back in stays black forever. The
 * levels do exactly that. */
static int _restore_brightness;

static void sys_fade_in_palette(void) {
	_restore_brightness = 0;
	fade_palette(0, 256, FADE_STEPS_IN * fade_groups());
}

static void sys_fade_out_palette(void) {
	fade_palette(256, 0, FADE_STEPS_OUT * fade_groups());
	_restore_brightness = 1;
}

static uint32_t _last_nonzero;  /* non-black pixels in the last copy_bitmap */

/* Large enough for the 640x480 mode the creators' photo switches to; the game
 * itself never needs more than 320x288. */
#define MAX_SCREEN_PIXELS (640 * 480)
static uint8_t _screen[MAX_SCREEN_PIXELS];

static void sys_copy_bitmap(const uint8_t *p, int w, int h) {
	const int rows = MIN(h, _screen_h);
	const int cols = MIN(w, _screen_w);
	/* The game's fixed artwork is 320x200 whatever height the screen runs at.
	 * Centre it rather than pinning it to the top, or a taller screen leaves
	 * all of its empty space in one band at the bottom. */
	const int top = (_screen_h - rows) / 2;
	const int left = (_screen_w - cols) / 2;
	if (top != 0 || left != 0) {
		memset(_screen, 0, (size_t)_screen_w * _screen_h);
	}
	uint32_t nonzero = 0;
	for (int y = 0; y < rows; ++y) {
		const uint8_t *src = p + y * w;
		for (int x = 0; x < cols; ++x) {
			if (src[x]) {
				++nonzero;
			}
		}
		memcpy(_screen + (y + top) * _screen_w + left, src, cols);
	}
	_last_nonzero = nonzero;
}

/* Diagnostic strip along the top of the screen. Off by default; build with
 * -DOF_P2_DEBUG_HUD=1 to get it back. It answers, in order: are frames still
 * being drawn, what is the pad doing, is the palette bright, does the palette
 * reach the hardware at all, how many non-black pixels the engine last drew,
 * and whether the clock runs at real speed. Every one of those questions came
 * up during bring-up, so the code stays. */
#ifndef OF_P2_DEBUG_HUD
#define OF_P2_DEBUG_HUD 0
#endif

#if OF_P2_DEBUG_HUD
static uint32_t _frame_counter;
static int _debug_stage;

/* Steals palette entries 254 and 255. The game uses a full 256-colour
 * palette, so this costs two colours until the strip comes out again. */
static void draw_debug_hud(uint8_t *fb) {
	const uint8_t black = 254, white = 255;
	of_video_palette(black, 0x000000);
	of_video_palette(white, 0xFFFFFF);

	struct { int on; } blocks[6];
	blocks[0].on = (_frame_counter >> 3) & 1;              /* blinks while drawing */
	blocks[1].on = (g_sys.input.direction & INPUT_DIRECTION_LEFT) != 0;
	blocks[2].on = (g_sys.input.direction & INPUT_DIRECTION_RIGHT) != 0;
	blocks[3].on = g_sys.input.space;
	blocks[4].on = g_sys.input.jump;
	blocks[5].on = _fade_step >= 128;                       /* palette brightness */

	for (int b = 0; b < 6; ++b) {
		for (int y = 0; y < 6; ++y) {
			uint8_t *row = fb + y * _screen_w + b * 10;
			memset(row, blocks[b].on ? white : black, 8);
		}
	}

	/* Row two: every palette index, one pixel each. Colours here mean the
	 * palette reached the hardware; a black band means it did not. */
	for (int y = 8; y < 14; ++y) {
		uint8_t *row = fb + y * _screen_w;
		for (int i = 0; i < 256 && i < _screen_w; ++i) {
			row[i] = (uint8_t)i;
		}
	}

	/* Row four: seconds since boot, in binary, low bit on the left. The left
	 * block flips once per real second if the clock is honest. */
	{
		const uint32_t secs = of_time_ms() / 1000;
		for (int b = 0; b < 8; ++b) {
			const int on = (secs >> b) & 1;
			for (int y = 24; y < 30; ++y) {
				uint8_t *row = fb + y * _screen_w + b * 10;
				memset(row, on ? white : black, 8);
			}
		}
	}

	/* Row three: how many non-black pixels the engine last handed over, in
	 * binary, low bit on the left. All dark means the engine drew nothing. */
	for (int b = 0; b < 16; ++b) {
		const int on = (_last_nonzero >> b) & 1;
		for (int y = 16; y < 22; ++y) {
			uint8_t *row = fb + y * _screen_w + b * 10;
			memset(row, on ? white : black, 8);
		}
	}
	/* Row five: how far the level's start-up got, one block a stage. */
	for (int b = 0; b < _debug_stage; ++b) {
		for (int y = 34; y < 46; ++y) {
			memset(fb + y * _screen_w + b * 14, white, 12);
		}
	}
	++_frame_counter;
}
#endif

static void present(void) {
	uint8_t *fb = of_video_surface();
	if (fb) {
		memcpy(fb, _screen, (size_t)_screen_w * _screen_h);
		for (int i = 0; i < _queue_count; ++i) {
			blit_sprite(fb, _screen_w, &_queue[i]);
		}
#if OF_P2_DEBUG_HUD
		draw_debug_hud(fb);
#endif
	}
	of_video_flush();
	of_video_flip();
	audio_pump();
}

/* The pause picture: the frame that was just shown, at half brightness, with a boxed PAUSE in
 * the middle. The two top palette entries are borrowed for the box while it is up; the game's
 * own palette is untouched and comes back with plat_pause_hide. */
static const uint8_t _pause_font[5][7] = {
	{ 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 },   /* P */
	{ 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },   /* A */
	{ 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },   /* U */
	{ 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },   /* S */
	{ 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },   /* E */
};

void plat_pause_show(void) {
	enum { INK = 255, PAPER = 254, BOX_W = 84, BOX_H = 30, SCALE = 2 };
	_audio_paused = 1;
	/* The frame the level just queued has to reach the screen first: a second flip issued
	 * before that one lands does not replace it. */
	of_video_wait_flip();
	uint8_t *fb = of_video_surface();
	if (fb) {
		memcpy(fb, _screen, (size_t)_screen_w * _screen_h);
		for (int i = 0; i < _queue_count; ++i) {
			blit_sprite(fb, _screen_w, &_queue[i]);
		}
		const int bx = (_screen_w - BOX_W) / 2;
		const int by = (_screen_h - BOX_H) / 2;
		for (int y = 0; y < BOX_H; ++y) {
			const bool edge_y = (y == 0 || y == BOX_H - 1);
			uint8_t *row = fb + (by + y) * _screen_w + bx;
			memset(row, edge_y ? INK : PAPER, BOX_W);
			row[0] = INK;
			row[BOX_W - 1] = INK;
		}
		const int tx = bx + (BOX_W - (5 * 6 - 1) * SCALE) / 2;
		const int ty = by + (BOX_H - 7 * SCALE) / 2;
		for (int c = 0; c < 5; ++c) {
			for (int y = 0; y < 7 * SCALE; ++y) {
				const uint8_t bits = _pause_font[c][y / SCALE];
				uint8_t *row = fb + (ty + y) * _screen_w + tx + c * 6 * SCALE;
				for (int x = 0; x < 5 * SCALE; ++x) {
					if (bits & (0x10 >> (x / SCALE))) {
						row[x] = INK;
					}
				}
			}
		}
	}
	for (int i = 0; i < 256; ++i) {
		const uint8_t *c = _palette + i * 3;
		_pal32[i] = ((uint32_t)(c[0] >> 1) << 16) | ((uint32_t)(c[1] >> 1) << 8) | (uint32_t)(c[2] >> 1);
	}
	_pal32[INK] = 0xFFFFFF;
	_pal32[PAPER] = 0x000000;
	of_video_palette_bulk(_pal32, 256);
	of_video_flush();
	of_video_flip();
	of_video_wait_flip();
}

void plat_pause_hide(void) {
	_audio_paused = 0;
	apply_palette();
}

#if OF_P2_DEBUG_HUD
/* Puts a frame on screen at full brightness with the stage counter on it, so a start-up that
 * stops somewhere says where. */
void of_debug_stage(int n) {
	const int fade = _fade_step;
	_debug_stage = n;
	_fade_step = 256;
	apply_palette();
	present();
	_fade_step = fade;
}
#endif

/* A screen that wants a different resolution than the game's own can ask for
 * one, draw straight into the composed picture, and put it back afterwards.
 * The creators' photo is 640 wide in the original, and the Pocket's panel has
 * pixels to spare, so halving it would throw away detail for nothing. */
int of_video_mode_set(int w, int h) {
	of_video_mode_t mode;
	mode.width = (uint16_t)w;
	mode.height = (uint16_t)h;
	mode.stride = (uint16_t)w;
	mode.color_mode = OF_VIDEO_MODE_8BIT;
	mode.reserved = 0;
	if (w * h > MAX_SCREEN_PIXELS || of_video_set_mode(&mode) != 0) {
		return 0;
	}
	of_video_get_mode(&mode);
	_screen_w = mode.width;
	_screen_h = mode.height;
	/* The sprite clipping rectangle belongs to the engine, which sets it once
	 * when a game starts and never again. Resetting it here left sprites
	 * unclipped after a mode switch, so monsters walked over the panel. */
	memset(_screen, 0, (size_t)_screen_w * _screen_h);
	of_video_clear(0);
	return 1;
}

uint8_t *of_screen_pixels(void) {
	return _screen;
}

int of_screen_pitch(void) {
	return _screen_w;
}

static void sys_update_screen(void) {
	if (_restore_brightness) {
		_restore_brightness = 0;
		_fade_step = 256;
		apply_palette();
	}
	present();
}

static void sys_shake_screen(int dx, int dy) {
	/* TODO: offset the copy in sys_copy_bitmap. Ignored for now, the game
	 * is playable without it. */
	(void)dx;
	(void)dy;
}

static void sys_transition_screen(enum sys_transition_e type, bool open) {
	/* Blues Brothers only; Prehistorik 2 never calls this. */
	(void)type;
	(void)open;
}

static void sys_process_events(void) {
	of_input_poll();

	uint8_t direction = 0;
	if (of_btn(OF_BTN_LEFT))  direction |= INPUT_DIRECTION_LEFT;
	if (of_btn(OF_BTN_RIGHT)) direction |= INPUT_DIRECTION_RIGHT;
	if (of_btn(OF_BTN_UP))    direction |= INPUT_DIRECTION_UP;
	if (of_btn(OF_BTN_DOWN))  direction |= INPUT_DIRECTION_DOWN;
	g_sys.input.direction = direction;

	g_sys.input.space = of_btn(OF_BTN_A) != 0;  /* club / confirm */
	g_sys.input.jump  = of_btn(OF_BTN_B) != 0;
	/* The menu's two numbered options get the two menu buttons, which nothing
	 * else uses: Start begins a game, Select opens the level-code screen. */
	g_sys.input.digit1 = of_btn(OF_BTN_START) != 0;
	g_sys.input.digit2 = of_btn(OF_BTN_SELECT) != 0;
	/* Both shoulders together stand in for the original's Ctrl+Alt+E. Neither
	 * shoulder does anything on its own, so the combination is unambiguous. */
	g_sys.input.digit3 = (of_btn(OF_BTN_L1) && of_btn(OF_BTN_R1)) ? 1 : 0;
	/* No quit button: the core runs until the Pocket menu takes over. */
}

static void sys_sleep(int duration) {
	const unsigned int end = of_time_ms() + (unsigned int)duration;
	while ((int)(end - of_time_ms()) > 0) {
		audio_pump();
	}
}

static uint32_t sys_get_timestamp(void) {
	return of_time_ms();
}

/* ---- audio -------------------------------------------------------------
 *
 * The engine mixes into 16-bit mono at 22050 Hz and expects to be called from
 * an audio thread. There is no thread here, so the callback is pumped from
 * the frame loop and from every sleep, the way the SDK's own SDL shim does
 * it. of_audio_stream_open tells the OS mixer what rate those samples are at,
 * and it resamples to the hardware's 48 kHz.
 *
 * The ring holds 131072 stereo pairs, which at this rate is six seconds. Left
 * to fill, a sound effect would arrive six seconds after the club hit that
 * caused it, so the queue is capped at a fifth of a second.
 */

#define AUDIO_TARGET_QUEUED 2048   /* pairs: ~93 ms at 22050 Hz */
#define AUDIO_CHUNK 512            /* pairs per pump iteration */

static sys_audio_cb _audio_cb;
static void *_audio_param;
static int _audio_locked;
static int _audio_capacity;

static void audio_pump(void) {
	static int16_t mono[AUDIO_CHUNK];
	static int16_t stereo[AUDIO_CHUNK * 2];

	if (!_audio_cb || _audio_locked || _audio_paused) {
		return;
	}
	for (int iter = 0; iter < 8; ++iter) {
		const int free_pairs = of_audio_free();
		const int queued = _audio_capacity - free_pairs;
		if (free_pairs <= 0 || queued >= AUDIO_TARGET_QUEUED) {
			break;
		}
		int n = AUDIO_TARGET_QUEUED - queued;
		if (n > AUDIO_CHUNK) {
			n = AUDIO_CHUNK;
		}
		if (n > free_pairs) {
			n = free_pairs;
		}
		_audio_cb(_audio_param, (uint8_t *)mono, n * (int)sizeof(int16_t));
		for (int i = 0; i < n; ++i) {
			stereo[i * 2] = stereo[i * 2 + 1] = mono[i];
		}
		of_audio_write(stereo, n);
		if (n < AUDIO_CHUNK) {
			break;
		}
	}
}

static void sys_start_audio(sys_audio_cb callback, void *param) {
	of_audio_init();
	/* Measured rather than assumed: the ring depth differs per target, and
	 * right after init the whole of it is free. */
	_audio_capacity = of_audio_free();
	if (_audio_capacity <= 0) {
		_audio_capacity = AUDIO_TARGET_QUEUED;
	}
	of_audio_stream_open(SYS_AUDIO_FREQ);
	_audio_cb = callback;
	_audio_param = param;
}

static void sys_stop_audio(void) {
	_audio_cb = 0;
	_audio_param = 0;
}

static void sys_lock_audio(void) {
	_audio_locked = 1;
}

static void sys_unlock_audio(void) {
	_audio_locked = 0;
}

static void sys_render_load_sprites(int spr_type, int count, const struct sys_rect_t *r,
                                    const uint8_t *data, int w, int h,
                                    uint8_t color_key, bool update_pal) {
	struct sheet_t *sh = &_sheets[spr_type];
	free(sh->pixels);
	free(sh->rects);

	sh->pixels = (uint8_t *)malloc((size_t)w * h);
	sh->rects = (struct sys_rect_t *)malloc(count * sizeof(struct sys_rect_t));
	if (!sh->pixels || !sh->rects) {
		free(sh->pixels);
		free(sh->rects);
		memset(sh, 0, sizeof(*sh));
		return;
	}
	memcpy(sh->pixels, data, (size_t)w * h);
	memcpy(sh->rects, r, count * sizeof(struct sys_rect_t));
	sh->w = w;
	sh->h = h;
	sh->count = count;
	sh->color_key = color_key;
	(void)update_pal;
}

static void sys_render_unload_sprites(int spr_type) {
	struct sheet_t *sh = &_sheets[spr_type];
	free(sh->pixels);
	free(sh->rects);
	memset(sh, 0, sizeof(*sh));
}

static void sys_render_add_sprite(int spr_type, int frame, int x, int y, int xflip) {
	if (_queue_count >= MAX_QUEUED_SPRITES) {
		return;
	}
	struct queued_sprite_t *s = &_queue[_queue_count++];
	s->sheet = (uint8_t)spr_type;
	s->frame = (uint16_t)frame;
	s->x = (int16_t)x;
	s->y = (int16_t)y;
	s->xflip = (uint8_t)(xflip != 0);
}

static void sys_render_clear_sprites(void) {
	_queue_count = 0;
}

static void sys_render_set_sprites_clipping_rect(int x, int y, int w, int h) {
	_clip.x = x;
	_clip.y = y;
	_clip.w = w;
	_clip.h = h;
}

static void sys_print_log(FILE *fp, const char *s) {
	fprintf(fp, "%s\n", s);
}

/* ---- save states ----
 *
 * The console asks for a state or hands one over; the engine answers from its own loops
 * (p2/savestate.c). The SDK header is not in every SDK this builds against. Without it nothing is
 * ever requested and the engine runs as before. */
void plat_savestate_const_span(uintptr_t *lo, uintptr_t *hi) {
	extern char _start[];        /* the first byte of the program */
	extern char __bss_start[];   /* the end of its code and constants */
	*lo = (uintptr_t)_start;
	*hi = (uintptr_t)__bss_start;
}

#if defined(__has_include) && __has_include("of_savestate.h")
#include "of_savestate.h"

int plat_savestate_poll(void) {
	return of_savestate_poll();
}

int plat_savestate_put(const uint8_t *buf, uint32_t len) {
	return of_savestate_put(buf, len);
}

int plat_savestate_get(uint8_t *buf, uint32_t cap) {
	return of_savestate_get(buf, cap);
}

void plat_savestate_done(int ok) {
	of_savestate_done(ok);
}

void plat_savestate_init(uint32_t max_size) {
	of_savestate_enable(max_size);
}
#else
int plat_savestate_poll(void) {
	return 0;
}

int plat_savestate_put(const uint8_t *buf, uint32_t len) {
	(void)buf;
	(void)len;
	return -1;
}

int plat_savestate_get(uint8_t *buf, uint32_t cap) {
	(void)buf;
	(void)cap;
	return -1;
}

void plat_savestate_done(int ok) {
	(void)ok;
}

void plat_savestate_init(uint32_t max_size) {
	(void)max_size;
}
#endif

struct sys_t g_sys = {
	.init = sys_init,
	.fini = sys_fini,
	.set_screen_size = sys_set_screen_size,
	.set_screen_palette = sys_set_screen_palette,
	.set_palette_amiga = 0,
	.set_copper_bars = 0,
	.set_palette_color = sys_set_palette_color,
	.fade_in_palette = sys_fade_in_palette,
	.fade_out_palette = sys_fade_out_palette,
	.copy_bitmap = sys_copy_bitmap,
	.update_screen = sys_update_screen,
	.shake_screen = sys_shake_screen,
	.transition_screen = sys_transition_screen,
	.process_events = sys_process_events,
	.sleep = sys_sleep,
	.get_timestamp = sys_get_timestamp,
	.start_audio = sys_start_audio,
	.stop_audio = sys_stop_audio,
	.lock_audio = sys_lock_audio,
	.unlock_audio = sys_unlock_audio,
	.render_load_sprites = sys_render_load_sprites,
	.render_unload_sprites = sys_render_unload_sprites,
	.render_add_sprite = sys_render_add_sprite,
	.render_clear_sprites = sys_render_clear_sprites,
	.render_set_sprites_clipping_rect = sys_render_set_sprites_clipping_rect,
	.print_log = sys_print_log,
};

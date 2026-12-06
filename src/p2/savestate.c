/*
 * savestate.c - the game state as a blob the console can keep, and the flow that takes one in.
 *
 * Every pointer the mutable state holds points into static storage (g_vars itself, g_res.level,
 * the const tables), never the heap. With the same binary the state is copied out and back as
 * plain bytes. For another build, each pointer is also written down as "this far into g_vars",
 * "this far into the level" or "this far from that table", and rewritten on load. A pointer into
 * const data carries a digest of what it pointed at: if the new build has something else there,
 * the state is refused instead of being followed through a stale pointer.
 *
 * What is saved: g_vars, g_res.level, the tilemap (the first g_vars.tilemap.size bytes of the
 * level file, the only part of it the game writes) and a few statics. What is not: the sprite
 * sheets, backgrounds and palettes (the level's setup rebuilds them), the render queue and the
 * input, and the rest of g_res, which holds heap pointers.
 *
 * Saving is only allowed at the top of a level loop iteration with no animation under way. The
 * death animation, the end-of-level tally and the game over screen keep their state on the C
 * stack, where it cannot be copied.
 */

#include <stddef.h>
#include "game.h"
#include "resource.h"
#include "savestate.h"
#include "sys.h"
#include "mixer.h"
#include "../plat_savestate.h"

extern bool g_mode_expert;   /* game.c */

/* the biggest tilemap is 0xAD00 bytes (level 15, see level_height_tbl) */
#define MAX_TILEMAP_SIZE (0xAD << 8)

_Static_assert(SAVESTATE_MAX_SIZE % 4096 == 0, "the console wants whole pages");
_Static_assert(sizeof(struct savestate_header_t) + sizeof(g_vars) + sizeof(g_res.level) +
               MAX_TILEMAP_SIZE + sizeof(struct savestate_statics_t) +
               SAVESTATE_MAX_RELOCS * sizeof(struct savestate_reloc_t) <=
               /* a 64-bit test host has wider pointers in g_vars; the half is the console's rule */
               (sizeof(void *) == 4 ? SAVESTATE_MAX_SIZE / 2 : SAVESTATE_MAX_SIZE),
               "the state must use at most half of what is promised to the console");

static uint8_t _stage[SAVESTATE_MAX_SIZE] __attribute__((aligned(4)));
static int _stage_len;
static int _stage_level;       /* the level of the blob in _stage, when _pending or _resuming */
static int _stage_expert;
static int _pending;           /* a checked state for another level waits in _stage */
static int _resuming;          /* the level being started is the one in _stage */
static int _ctx = SAVESTATE_OUTSIDE;

jmp_buf savestate_jmp;
int savestate_jmp_armed;

static uint32_t checksum(const uint8_t *p, uint32_t n) {
	uint32_t a = 1, b = 0;
	while (n != 0) {
		const uint32_t chunk = n < 5552 ? n : 5552;   /* the most that cannot overflow before the modulo */
		n -= chunk;
		for (uint32_t i = 0; i < chunk; ++i) {
			a += *p++;
			b += a;
		}
		a %= 65521;
		b %= 65521;
	}
	return (b << 16) | a;
}

static uint32_t mix_in(uint32_t h, uintptr_t v) {
	for (unsigned i = 0; i < sizeof(v); ++i) {
		h = (h ^ (uint8_t)(v >> (i * 8))) * 16777619u;
	}
	return h;
}

/* The state holds pointers to the tables and to g_vars, and to g_res.level, so it is only good
 * in the binary it was written by. Sizes catch a changed layout, addresses a relinked one. */
static uint32_t fingerprint(void) {
	uint32_t h = 2166136261u;
	h = mix_in(h, sizeof(g_vars));
	h = mix_in(h, sizeof(g_res.level));
	h = mix_in(h, (uintptr_t)&g_vars);
	h = mix_in(h, (uintptr_t)&g_res.level);
	h = mix_in(h, (uintptr_t)object_anim_tbl);
	h = mix_in(h, (uintptr_t)monster_anim_tbl);
	h = mix_in(h, (uintptr_t)club_anim_tbl);
	h = mix_in(h, (uintptr_t)snow_pattern2_data);
	h = mix_in(h, (uintptr_t)&savestate_write);
	return h;
}

/* ---- pointers across builds ---- */

/* Const tables a pointer is measured from: the nearest one is used. Order matters, it is part
 * of the format: add at the end only. */
extern const uint8_t bosses_anchor[8], monsters_anchor[8], level_anchor[8];
static const void *const _anchors[] = {
	object_anim_tbl, club_anim_tbl, player_anim_lut, player_flying_anim_data, monster_spr_tbl,
	monster_anim_tbl, boss_minotaur_seq_data, boss_gorilla_data, boss_gorilla_spr_tbl,
	snow_pattern1_data, snow_pattern2_data, spr_offs_tbl, score_tbl, cos_tbl, sin_tbl,
	bosses_anchor, monsters_anchor, level_anchor,
};
#define ANCHORS_COUNT ((int)(sizeof(_anchors) / sizeof(_anchors[0])))

/* anything the program can own: its image, its statics and the heap after them */
#define APP_SPAN 0x04000000u
static uintptr_t _const_lo, _const_hi;   /* the program's code and constants, from the platform */

static void const_span(void) {
	if (_const_hi == 0) {
		plat_savestate_const_span(&_const_lo, &_const_hi);
	}
}

static uint32_t digest_at(const void *p) {
	uint32_t h = 2166136261u;
	for (int i = 0; i < 8; ++i) {
		h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
	}
	return h;
}

/* The parts of g_vars that hold pointers. Only these are searched: the rest is tile and palette
 * bytes, where any four in a row can look like an address. g_res.level holds no pointers at all,
 * it is the level file's tables. A new pointer field in vars_t has to be added here. */
#define SPAN(f) { offsetof(struct vars_t, f), sizeof(((struct vars_t *)0)->f) }
static const struct { uint32_t ofs, size; } _pointer_spans[] = {
	SPAN(current_hit_object), SPAN(objects_tbl), SPAN(level_animated_tiles_current_tbl),
	SPAN(monster), SPAN(boss), SPAN(boss_level9), SPAN(snow),
};
#undef SPAN

/* Look at every word of a span for a pointer. Returns the number of entries added, or -1
 * when a pointer is found that cannot be described (the state then stays tied to this build). */
static int relocs_scan(const uint8_t *sec, uint32_t from, uint32_t to, uint32_t where_flag,
                       struct savestate_reloc_t *out, int cap) {
	int n = 0;
	const_span();
	from &= ~(uint32_t)(sizeof(uintptr_t) - 1);
	for (uint32_t ofs = from; ofs + sizeof(uintptr_t) <= to; ofs += sizeof(uintptr_t)) {
		uintptr_t v;
		memcpy(&v, sec + ofs, sizeof(v));
		struct savestate_reloc_t r;
		memset(&r, 0, sizeof(r));
		r.where = where_flag | ofs;
		if (v - (uintptr_t)&g_vars < sizeof(g_vars)) {
			r.kind = SAVESTATE_TO_VARS;
			r.offset = (int32_t)(v - (uintptr_t)&g_vars);
		} else if (v - (uintptr_t)&g_res.level < sizeof(g_res.level)) {
			r.kind = SAVESTATE_TO_LEVEL;
			r.offset = (int32_t)(v - (uintptr_t)&g_res.level);
		} else if (v >= _const_lo && v < _const_hi && _const_hi - v >= 8) {
			int best = 0;
			uintptr_t best_dist = (uintptr_t)-1;
			for (int i = 0; i < ANCHORS_COUNT; ++i) {
				const uintptr_t a = (uintptr_t)_anchors[i];
				const uintptr_t dist = v >= a ? v - a : a - v;
				if (dist < best_dist) {
					best_dist = dist;
					best = i;
				}
			}
			r.kind = SAVESTATE_TO_CONST;
			r.anchor = (uint16_t)best;
			r.offset = (int32_t)(v - (uintptr_t)_anchors[best]);
			r.digest = digest_at((const void *)v);
		} else if (v - _const_lo < APP_SPAN) {
#ifdef P2_SS_DEBUG
			fprintf(stderr, "unportable pointer at %s+%u\n", where_flag ? "level" : "vars", ofs);
#endif
			return -1;   /* some other static, or the heap */
		} else {
			continue;    /* not a pointer */
		}
		if (n >= cap) {
			return -1;
		}
		out[n++] = r;
	}
	return n;
}

/* The address a relocation stands for in this build, or 0 if it cannot be one. */
static uintptr_t reloc_target(const struct savestate_reloc_t *r) {
	switch (r->kind) {
	case SAVESTATE_TO_VARS:
		return (uint32_t)r->offset < sizeof(g_vars) ? (uintptr_t)&g_vars + (uint32_t)r->offset : 0;
	case SAVESTATE_TO_LEVEL:
		return (uint32_t)r->offset < sizeof(g_res.level) ? (uintptr_t)&g_res.level + (uint32_t)r->offset : 0;
	case SAVESTATE_TO_CONST: {
		if (r->anchor >= ANCHORS_COUNT) {
			return 0;
		}
		const uintptr_t v = (uintptr_t)_anchors[r->anchor] + (intptr_t)r->offset;
		if (v < _const_lo || v >= _const_hi || _const_hi - v < 8) {
			return 0;
		}
		return digest_at((const void *)v) == r->digest ? v : 0;
	}
	}
	return 0;
}

/* Check (dst == 0) or apply the relocations of a state written by another build. */
static int relocs_walk(const struct savestate_header_t *hdr, const uint8_t *relocs,
                       uint8_t *vars, uint8_t *level) {
	const_span();
	for (uint32_t i = 0; i < hdr->reloc_count; ++i) {
		struct savestate_reloc_t r;
		memcpy(&r, relocs + i * sizeof(r), sizeof(r));
		const uint32_t ofs = r.where & 0x7FFFFFFFu;
		const uint32_t size = (r.where >> 31) ? hdr->level_size : hdr->vars_size;
		const uintptr_t v = reloc_target(&r);
		if (v == 0 || ofs + sizeof(v) > size) {
#ifdef P2_SS_DEBUG
			fprintf(stderr, "reloc %u refused: %s+%u kind %u anchor %u offset %d\n", i, (r.where >> 31) ? "level" : "vars", ofs, r.kind, r.anchor, r.offset);
#endif
			return -1;
		}
		if (vars) {
			memcpy(((r.where >> 31) ? level : vars) + ofs, &v, sizeof(v));
		}
	}
	return 0;
}

int savestate_write(uint8_t *buf, int cap) {
	if (g_res.leveldat == 0 || g_vars.level_num >= 16) {
		return -1;
	}
	const uint32_t tilemap = g_vars.tilemap.size;
	if (tilemap == 0 || tilemap > MAX_TILEMAP_SIZE || (int)tilemap > g_res.levellen) {
		return -1;
	}
	const uint32_t fixed = sizeof(struct savestate_header_t) + sizeof(g_vars) + sizeof(g_res.level) +
	                       tilemap + sizeof(struct savestate_statics_t);
	if (cap < 0 || fixed + SAVESTATE_MAX_RELOCS * sizeof(struct savestate_reloc_t) > (uint32_t)cap) {
		return -1;
	}
	static struct savestate_reloc_t relocs[SAVESTATE_MAX_RELOCS];
	int reloc_count = 0;
	for (unsigned i = 0; i < sizeof(_pointer_spans) / sizeof(_pointer_spans[0]) && reloc_count >= 0; ++i) {
		const int n = relocs_scan((const uint8_t *)&g_vars, _pointer_spans[i].ofs,
		                          _pointer_spans[i].ofs + _pointer_spans[i].size, 0,
		                          relocs + reloc_count, SAVESTATE_MAX_RELOCS - reloc_count);
		reloc_count = n < 0 ? -1 : reloc_count + n;
	}
	const uint32_t portable = reloc_count >= 0 ? SAVESTATE_PORTABLE : 0;
	if (reloc_count < 0) {
		reloc_count = 0;
	}
	const uint32_t total = fixed + (uint32_t)reloc_count * sizeof(struct savestate_reloc_t);
	struct savestate_header_t hdr;
	memset(&hdr, 0, sizeof(hdr));
	hdr.magic = SAVESTATE_MAGIC;
	hdr.version = SAVESTATE_VERSION;
	hdr.total_len = total;
	hdr.fingerprint = fingerprint();
	hdr.level_num = g_vars.level_num;
	hdr.expert = g_mode_expert ? 1 : 0;
	hdr.music_num = sound_current_music();
	hdr.elapsed = g_sys.get_timestamp() - g_vars.starttime;
	hdr.vars_size = sizeof(g_vars);
	hdr.level_size = sizeof(g_res.level);
	hdr.tilemap_size = tilemap;
	hdr.statics_size = sizeof(struct savestate_statics_t);
	hdr.reloc_count = (uint32_t)reloc_count;
	hdr.flags = portable;

	uint8_t *p = buf + sizeof(hdr);
	memcpy(p, &g_vars, sizeof(g_vars)); p += sizeof(g_vars);
	memcpy(p, &g_res.level, sizeof(g_res.level)); p += sizeof(g_res.level);
	memcpy(p, g_res.leveldat, tilemap); p += tilemap;
	struct savestate_statics_t st;
	memset(&st, 0, sizeof(st));
	level_statics_get(&st);
	memcpy(p, &st, sizeof(st)); p += sizeof(st);
	memcpy(p, relocs, (size_t)reloc_count * sizeof(struct savestate_reloc_t));

	hdr.checksum = checksum(buf + sizeof(hdr), total - sizeof(hdr));
	memcpy(buf, &hdr, sizeof(hdr));
	return (int)total;
}

int savestate_check(const uint8_t *buf, int len) {
	struct savestate_header_t hdr;
	if (len < (int)sizeof(hdr)) {
		return -1;
	}
	memcpy(&hdr, buf, sizeof(hdr));
	if (hdr.magic != SAVESTATE_MAGIC || hdr.version != SAVESTATE_VERSION) {
		return -1;
	}
	if (hdr.vars_size != sizeof(g_vars) || hdr.level_size != sizeof(g_res.level) ||
	    hdr.statics_size != sizeof(struct savestate_statics_t) ||
	    hdr.tilemap_size == 0 || hdr.tilemap_size > MAX_TILEMAP_SIZE) {
		return -1;
	}
	if (hdr.reloc_count > SAVESTATE_MAX_RELOCS) {
		return -1;
	}
	const uint32_t fixed = sizeof(hdr) + hdr.vars_size + hdr.level_size + hdr.tilemap_size + hdr.statics_size;
	const uint32_t total = fixed + hdr.reloc_count * sizeof(struct savestate_reloc_t);
	if (hdr.total_len != total || (uint32_t)len < total) {
		return -1;
	}
	if (hdr.level_num >= 16) {
		return -1;
	}
	if (checksum(buf + sizeof(hdr), total - sizeof(hdr)) != hdr.checksum) {
		return -1;
	}
	/* Written by another build: every pointer in it must have a place here. */
	if (hdr.fingerprint != fingerprint()) {
		if (!(hdr.flags & SAVESTATE_PORTABLE) || relocs_walk(&hdr, buf + fixed, 0, 0) != 0) {
			return -1;
		}
	}
	/* the tilemap has to be the size the state's own variables say, or the level data loaded for
	 * it would not match */
	uint16_t size;
	memcpy(&size, buf + sizeof(hdr) + offsetof(struct vars_t, tilemap.size), sizeof(size));
	if (size != hdr.tilemap_size) {
		return -1;
	}
	return (int)hdr.level_num;
}

void savestate_apply(const uint8_t *buf) {
	struct savestate_header_t hdr;
	memcpy(&hdr, buf, sizeof(hdr));
	const uint8_t *p = buf + sizeof(hdr);
	memcpy(&g_vars, p, sizeof(g_vars)); p += sizeof(g_vars);
	memcpy(&g_res.level, p, sizeof(g_res.level)); p += sizeof(g_res.level);
	memcpy(g_res.leveldat, p, hdr.tilemap_size); p += hdr.tilemap_size;
	struct savestate_statics_t st;
	memcpy(&st, p, sizeof(st)); p += sizeof(st);
	level_statics_set(&st);
	if (hdr.fingerprint != fingerprint()) {
		relocs_walk(&hdr, p, (uint8_t *)&g_vars, (uint8_t *)&g_res.level);   /* checked by savestate_check */
	}
	g_mode_expert = hdr.expert != 0;
	level_after_load(hdr.elapsed, hdr.music_num);
}

/* ---- the game flow ---- */

void savestate_set_context(int ctx) {
	_ctx = ctx;
}

/* the player is in the middle of dying, finishing the level or losing the game */
static int level_busy(void) {
	return g_vars.level_completed_flag != 0 || g_vars.restart_level_flag != 0 || g_vars.player_death_flag != 0;
}

/* fetch the state being loaded and check it; the level number, or -1 (the request is answered) */
static int load_fetch(void) {
	const int n = plat_savestate_get(_stage, sizeof(_stage));
	const int level = (n > 0) ? savestate_check(_stage, n) : -1;
	if (level < 0) {
		plat_savestate_done(0);
		return -1;
	}
	_stage_len = n;
	_stage_level = level;
	_stage_expert = ((const struct savestate_header_t *)_stage)->expert != 0;
	return level;
}

int savestate_service_level(void) {
	_ctx = SAVESTATE_LEVEL;   /* back from any animation, this is where the next step starts */
	const int req = plat_savestate_poll();
	if (req == 1) {
		int ok = 0;
		if (!level_busy()) {
			const int n = savestate_write(_stage, sizeof(_stage));
			ok = (n > 0 && plat_savestate_put(_stage, (uint32_t)n) == 0);
		}
		plat_savestate_done(ok);
	} else if (req == 2) {
		const int level = load_fetch();
		if (level < 0) {
			return 0;
		}
		/* The same level and mode: its setup is already what the state needs. Anything else has
		 * to be loaded first, and that is game_run's job. */
		if (level == g_vars.level_num && _stage_expert == (g_mode_expert ? 1 : 0) && !level_busy()) {
			savestate_apply(_stage);
			plat_savestate_done(1);
			return 0;
		}
		_pending = 1;
		return 1;
	}
	return 0;
}

void savestate_service_outside(void) {
	if (_ctx == SAVESTATE_LEVEL) {
		return;   /* the level loop looks after itself, at its own safe point */
	}
	const int req = plat_savestate_poll();
	if (req == 1) {
		plat_savestate_done(0);
	} else if (req == 2) {
		if (!savestate_jmp_armed) {
			plat_savestate_done(0);
			return;
		}
		if (load_fetch() < 0) {
			return;
		}
		_pending = 1;
		/* The screen we leave may hold a temporary buffer from load_file, which is lost. It is
		 * a few tens of KB once per load, not worth a registry of every one. */
		longjmp(savestate_jmp, 1);
	}
}

int savestate_load_pending(void) {
	return _pending;
}

void savestate_begin_resume(void) {
	_pending = 0;
	_resuming = 1;
	_ctx = SAVESTATE_OUTSIDE;
	g_vars.level_num = _stage_level;
	g_mode_expert = _stage_expert != 0;
}

int savestate_resuming(void) {
	return _resuming;
}

void savestate_finish_resume(void) {
	_resuming = 0;
	savestate_apply(_stage);
	plat_savestate_done(1);
}

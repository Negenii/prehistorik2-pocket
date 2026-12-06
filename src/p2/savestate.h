#ifndef SAVESTATE_H__
#define SAVESTATE_H__

#include <setjmp.h>
#include "intern.h"

/* The largest blob the engine hands the console. The state is a little over 60 KB on the biggest
 * level (the 0xAD00 byte tilemap is most of it); savestate.c checks the real size at compile time. */
#define SAVESTATE_MAX_SIZE 0x20000

#define SAVESTATE_MAGIC   0x53533250u   /* 'P2SS' */
#define SAVESTATE_VERSION 2u

/* All fields are 32 bit and little endian, which is what both the console and the host are. The
 * sections follow the header in this order: g_vars, g_res.level, the tilemap, the statics. */
struct savestate_header_t {
	uint32_t magic;
	uint32_t version;
	uint32_t total_len;       /* header and sections */
	uint32_t fingerprint;     /* the binary that wrote it; another one goes by the relocations */
	uint32_t level_num;
	uint32_t expert;
	int32_t  music_num;
	uint32_t elapsed;         /* g_sys.get_timestamp() - g_vars.starttime, milliseconds */
	uint32_t vars_size;
	uint32_t level_size;
	uint32_t tilemap_size;
	uint32_t statics_size;
	uint32_t checksum;        /* Fletcher-32 over everything after the header */
	uint32_t reloc_count;     /* entries of savestate_reloc_t after the statics */
	uint32_t flags;           /* SAVESTATE_PORTABLE */
};

/* Set when every pointer in the state is described by a relocation entry, so that a build other
 * than the one that wrote it can load it. */
#define SAVESTATE_PORTABLE 1u

/* One pointer inside g_vars or g_res.level, as something that survives a rebuild. */
struct savestate_reloc_t {
	uint32_t where;           /* bit 31: 0 g_vars, 1 g_res.level; the rest: byte offset of the pointer */
	uint16_t kind;            /* SAVESTATE_TO_* */
	uint16_t anchor;          /* SAVESTATE_TO_CONST: index into the anchor list */
	int32_t  offset;          /* from the start of g_vars, of g_res.level, or from the anchor */
	uint32_t digest;          /* SAVESTATE_TO_CONST: of the bytes pointed at, checked on load */
};
enum { SAVESTATE_TO_VARS = 0, SAVESTATE_TO_LEVEL = 1, SAVESTATE_TO_CONST = 2 };
#define SAVESTATE_MAX_RELOCS 384

/* Mutable statics of level.c that a restart would otherwise leave behind. */
struct savestate_statics_t {
	uint32_t animated_tiles_flag;
	int32_t  tile0_height_override;
	uint32_t bonus_draw_counter;   /* the debounce of the bonus pickup */
};

/* the blob: -1 on failure (buffer too small, no level loaded) */
int  savestate_write(uint8_t *buf, int cap);
/* the level number if buf is a state this binary can load, else -1 */
int  savestate_check(const uint8_t *buf, int len);
/* overwrite the game state with a checked blob; the level's setup (load_level_data and the rest)
 * must have run for the blob's level */
void savestate_apply(const uint8_t *buf);

/* ---- the game flow ---- */

/* Where the engine is, as far as a request is concerned. */
enum {
	SAVESTATE_OUTSIDE = 0,   /* menus, map, anywhere but a level */
	SAVESTATE_LEVEL   = 1,   /* in a level, its loop answers requests itself */
	SAVESTATE_MODAL   = 2    /* in a level, but in an animation that keeps its state on the C stack */
};
void savestate_set_context(int ctx);

/* the top of every iteration of the level loop; nonzero: leave the loop, a state for another
 * level is waiting and game_run starts that level */
int  savestate_service_level(void);
/* called from every wait loop outside the level loop; may not return (longjmp to game_run) */
void savestate_service_outside(void);

/* game_run sets this up before its first screen and long-jumps back when a load arrives */
extern jmp_buf savestate_jmp;
extern int     savestate_jmp_armed;

/* a state for a level that is not running is waiting */
int  savestate_load_pending(void);
/* game_run: make level_num and the mode those of the waiting state; the next do_level resumes it */
void savestate_begin_resume(void);
/* do_level: this level start is a resume */
int  savestate_resuming(void);
/* do_level: the setup is done, put the state in and finish the request */
void savestate_finish_resume(void);

/* level.c */
void level_statics_get(struct savestate_statics_t *s);
void level_statics_set(const struct savestate_statics_t *s);
void level_after_load(uint32_t elapsed, int music_num);
/* sound.c */
int  sound_current_music(void);

#endif
